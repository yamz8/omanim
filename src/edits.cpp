#include "edits.h"

#include <QRegularExpression>
#include <cmath>
#include <optional>

#include "texts.h"

using Py::Node;

namespace {

constexpr double instant = 1e-6;

QString pointText(QPointF point) { return '[' + Editor::number(point.x()) + ", " + Editor::number(point.y()) + ", 0]"; }

bool places(const QString &method) {
    static const QStringList methods{"move_to", "shift", "center", "next_to", "to_edge", "to_corner", "set_x", "set_y", "align_to"};
    return methods.contains(method);
}

// The last call of this method in a chain, or null.
const Node *lastCall(const Node *chain, const QString &method) {
    const Node *found = nullptr;
    for (const Node *call : chainCalls(*chain))
        if (call->children[0].text == method)
            found = call;
    return found;
}

// 45 in `45 * DEGREES`.
std::optional<double> degrees(const Node *node) {
    if (!node || node->kind != Node::Binary || node->text != "*" || node->children[1].text != "DEGREES")
        return {};
    const Node &value = node->children[0];
    if (value.kind == Node::Number)
        return value.number;
    if (value.kind == Node::Unary && value.children[0].kind == Node::Number)
        return value.text == "-" ? -value.children[0].number : value.children[0].number;
    return {};
}

// How far from a path still counts as on it: positions are written rounded.
constexpr double onPath = 0.02;

QString fine(double value) { return QString::number(value, 'f', 4).remove(QRegularExpression("\\.?0+$")); }

// The animation that takes `name` from one proportion of a path to another.
QString along(const QString &name, const QString &path, bool loop, double from, double to) {
    from = std::round(from * 10000) / 10000;
    double way = std::round((to - from) * 10000) / 10000;
    const QString start = "MoveAlongPath(" + name + ", " + path;
    if (from == 0 && way == 1)
        return start + ')';
    // Manim stops with an error at 1.0000000000000002.
    while (!loop && from + way > 1)
        way -= 0.0001;
    while (!loop && from + way < 0)
        way += 0.0001;
    const QString size = fine(std::abs(way)), by = size == "1" ? "smooth(t)" : size + " * smooth(t)";
    const QString sum = from == 0 && way > 0 ? by : fine(from) + (way < 0 ? " - " : " + ") + by;
    return start + ", rate_func=lambda t: " + (loop ? '(' + sum + ") % 1" : sum) + ')';
}

double distance(QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }

QString entrance(const QString &kind) { return kind == "Text" || kind == "MathTypst" ? "Write" : kind == "Dot" ? "FadeIn" : "Create"; }

} // namespace

QString Edit::applied(const QString &source) const {
    QList<Piece> sorted = pieces;
    std::sort(sorted.begin(), sorted.end(), [](const Piece &a, const Piece &b) { return a.start > b.start; });
    QString text = source;
    for (const Piece &piece : std::as_const(sorted))
        text.replace(piece.start, piece.length, piece.text);
    return text;
}

QString Editor::starter() {
    return "from manim import *\n\n\nclass MyScene(Scene):\n    def construct(self):\n        self.wait(1)\n";
}

QString Editor::number(double value) {
    const double rounded = std::round(value * 100) / 100;
    // Never "-0".
    return QString::number(rounded == 0 ? 0 : rounded, 'f', 2).remove(QRegularExpression("\\.?0+$"));
}

Edit Editor::refuse(const QString &why) {
    Edit edit;
    edit.error = why;
    return edit;
}

bool Editor::correctable(const Step &step, double time) const {
    return !m_anew && step.kind == Step::Play && std::abs(step.finish() - time) <= instant;
}

const Animation *Editor::ride(const QString &name, double time, const Step **where) const {
    const Animation *found = nullptr;
    for (const Step &step : m_scene.steps) {
        if (step.begin > time + instant || (step.timed() && step.begin > time - instant))
            break;
        const auto moved = [](const Node &chain) {
            const auto calls = chainCalls(chain);
            return std::any_of(calls.begin(), calls.end(), [](const Node *call) { return places(call->children[0].text); });
        };
        if (step.name == name && (step.kind == Step::Define || (step.kind == Step::Change && moved(step.node))))
            found = nullptr;
        if (step.kind != Step::Play)
            continue;
        for (const Animation &animation : step.animations) {
            if (animation.target != name)
                continue;
            if (animation.kind == "MoveAlongPath") {
                found = &animation;
                if (where)
                    *where = &step;
            } else if (animation.kind == "animate" && moved(animation.node)) {
                found = nullptr;
            }
        }
    }
    return found;
}

QString Editor::freeName(const QString &base, const QStringList &taken) const {
    QString name = base;
    // Free in the whole file, so it never hides one of the user's own names.
    for (int i = 2; taken.contains(name) || mentions(0, int(s.size()), name); ++i)
        name = base + QString::number(i);
    return name;
}

Edit Editor::checked(const Edit &edit, const QString &why) const {
    if (!edit.error.isEmpty())
        return edit;
    const Scene after = Scene::read(edit.applied(s), m_scene.name);
    const auto lost = [](const Scene &scene) { return scene.steps.size() - scene.understoodSteps(); };
    return !after.problem.message.isEmpty() || lost(after) > lost(m_scene) ? refuse(why) : edit;
}

int Editor::lineStart(int position) const {
    while (position > 0 && s[position - 1] != '\n')
        --position;
    return position;
}

int Editor::lineEnd(int position) const {
    while (position < s.size() && s[position] != '\n')
        ++position;
    return position;
}

bool Editor::mentions(int start, int end, const QString &name) const {
    const QRegularExpression word("(?<![\\w.])" + QRegularExpression::escape(name) + "\\b");
    return word.match(s.mid(start, end - start)).hasMatch();
}

QString Editor::argumentList(const QList<const Node *> &arguments) const {
    QStringList texts;
    for (const Node *argument : arguments)
        texts << (argument->keyword.isEmpty() ? QString() : argument->keyword + '=') + s.mid(argument->start, argument->end - argument->start);
    return texts.join(", ");
}

// Every place that changes this object up to `time`, first to last.
QList<Editor::Site> Editor::sites(const QString &name, double time) const {
    QList<Site> found;
    for (const Step &step : m_scene.steps) {
        if (step.begin > time + instant || (step.timed() && step.begin > time - instant))
            break;
        if (step.name == name && step.kind == Step::Define) {
            // Defined again: what came before was another object.
            found = {{&step, &step.node}};
        } else if (step.name == name && step.kind == Step::Change) {
            found << Site{&step, &step.node};
        } else if (step.kind == Step::Play) {
            for (const Animation &animation : step.animations)
                if (animation.kind == "animate" && animation.target == name)
                    found << Site{&step, &animation.node};
        }
    }
    return found;
}

// The step a new one at `time` follows: the last already begun, and past
// everything at that moment that has to do with the object.
int Editor::insertionStep(const QString &name, double time) const {
    int after = -1;
    for (int i = 0; i < m_scene.steps.size(); ++i) {
        const Step &step = m_scene.steps[i];
        if (step.timed() ? step.begin < time - instant : step.begin <= time + instant && !name.isEmpty() && mentions(step.start, step.end, name))
            after = i;
    }
    return after;
}

Edit Editor::insertAfter(int step, const QStringList &lines) const {
    if (m_scene.bodyStart < 0)
        return refuse(Texts::tr("There is no scene in this file to add to"));
    const QString text = lines.join('\n' + m_scene.indent);
    Edit edit;
    if (step < 0)
        edit.pieces = {{m_scene.bodyStart, 0, m_scene.indent + text + '\n'}};
    else
        edit.pieces = {{lineEnd(m_scene.steps[step].end), 0, '\n' + m_scene.indent + text}};
    const Step *previous = step < 0 ? nullptr : &m_scene.steps[step];
    const Scene after = Scene::read(edit.applied(s), m_scene.name);
    const double added = after.duration - m_scene.duration;
    edit.time = (previous ? previous->finish() : 0) + added;
    return edit;
}

Edit Editor::addObject(const QString &kind, QPointF at, double time) const {
    QString base = kind.toLower();
    if (kind == "NumberPlane")
        base = "plane";
    if (kind == "MathTypst")
        base = "equation";
    const QString name = freeName(base);

    static const QHash<QString, QString> made{
        {"Axes", "x_range=[-5, 5, 1], y_range=[-3, 3, 1], x_length=10, y_length=6"},
        {"Circle", "radius=1, color=BLUE, fill_opacity=0.5"},
        {"Square", "side_length=2, color=GREEN, fill_opacity=0.5"},
        {"Rectangle", "width=3, height=1.5, color=TEAL, fill_opacity=0.5"},
        {"Triangle", "radius=1, color=YELLOW, fill_opacity=0.5"},
        {"Star", "outer_radius=1, color=GOLD, fill_opacity=0.5"},
        {"Dot", "radius=0.1, color=WHITE"},
        {"Text", "\"Text\", font_size=48, color=WHITE"},
        {"MathTypst", "\"x^2 + y^2 = r^2\", font_size=48, color=WHITE"},
    };
    QString line = name + " = " + kind + '(';
    if (kind == "Line" || kind == "Arrow")
        line += "start=" + pointText(at - QPointF(1, 0)) + ", end=" + pointText(at + QPointF(1, 0)) + ", color=WHITE)";
    else if (isGrid(kind))
        // Those fill the frame wherever the mouse is.
        line += made.value(kind) + ')';
    else
        line += made.value(kind) + ").move_to(" + pointText(at) + ')';
    Edit edit = insertAfter(insertionStep({}, time), {line, "self.play(" + entrance(kind) + '(' + name + "))"});
    edit.name = name;
    return edit;
}

Edit Editor::addGraph(const QString &axes, double time) const {
    const QString name = freeName("graph");
    // A color no other graph has yet.
    QStringList colors{"BLUE", "YELLOW", "GREEN", "RED", "PURPLE", "ORANGE", "TEAL", "PINK"};
    for (const Step &step : m_scene.steps)
        if (const Node *root = step.kind == Step::Define ? chainRoot(step.node) : nullptr; root && isPlot(*root))
            if (const Node *color = root->argument("color"); color && colors.size() > 1)
                colors.removeAll(color->text);
    const auto lines = [&](const QString &on) {
        return QStringList{name + " = " + on + ".plot(lambda x: np.sin(x), color=" + colors.first() + ')', "self.play(Create(" + name + "))"};
    };
    Edit edit;
    if (axes.isEmpty()) {
        Edit made = addObject("Axes", {}, time);
        if (!made.error.isEmpty())
            return made;
        made.pieces[0].text.insert(made.pieces[0].text.endsWith('\n') ? made.pieces[0].text.size() - 1 : made.pieces[0].text.size(),
                                   '\n' + m_scene.indent + lines(made.name).join('\n' + m_scene.indent));
        edit = made;
        edit.time += 1;
    } else {
        edit = insertAfter(insertionStep(axes, time), lines(axes));
    }
    edit.name = name;
    return edit;
}

Edit Editor::addWait(double time) const { return insertAfter(insertionStep({}, time), {"self.wait(1)"}); }

Edit Editor::bringIn(const QString &name, double time) const {
    return insertAfter(insertionStep(name, time), {"self.play(FadeIn(" + name + "))"});
}

Edit Editor::animated(const QString &name, const QString &method, const QString &value, double time) const {
    // The animation that ends at the playhead is the one being made: a second
    // drag corrects it rather than adding another.
    for (const Site &site : sites(name, time)) {
        if (!correctable(*site.step, time))
            continue;
        Edit edit;
        const Node *call = lastCall(site.chain, method);
        if (call && call->positional().size() == 1) {
            const Node *old = call->positional()[0];
            edit.pieces = {{old->start, old->end - old->start, value}};
        } else {
            edit.pieces = {{site.chain->end, 0, '.' + method + '(' + value + ')'}};
        }
        return edit;
    }
    const QString animation = name + ".animate." + method + '(' + value + ')';
    Edit edit = insertAfter(insertionStep(name, time), {"self.play(" + animation + ')'});
    edit.animation = animation;
    return edit;
}

Edit Editor::together(const QList<Edit> &edits, double time) const {
    if (edits.size() == 1)
        return edits[0];
    Edit all;
    QStringList fresh;
    for (const Edit &edit : edits) {
        if (!edit.error.isEmpty())
            return edit;
        if (edit.animation.isEmpty())
            all.pieces << edit.pieces;
        else
            fresh << edit.animation;
    }
    if (fresh.isEmpty())
        return all;
    // Some already move in the step that ends here: the others join it.
    if (!all.pieces.isEmpty())
        for (const Step &step : m_scene.steps)
            if (correctable(step, time) && !step.node.positional().isEmpty()) {
                all.pieces << Edit::Piece{step.node.positional().last()->end, 0, ", " + fresh.join(", ")};
                return all;
            }
    int after = -1;
    for (const QString &animation : std::as_const(fresh))
        after = std::max(after, insertionStep(animation.section('.', 0, 0), time));
    Edit edit = insertAfter(after, {"self.play(" + fresh.join(", ") + ')'});
    edit.pieces << all.pieces;
    return edit;
}

std::optional<QPair<QPointF, QPointF>> Editor::lineEnds(const QString &name, double time) const {
    const QList<Site> all = sites(name, time);
    const Node *root = all.isEmpty() ? nullptr : chainRoot(*all[0].chain);
    if (!root || (root->children[0].text != "Line" && root->children[0].text != "Arrow") || ride(name, time))
        return {};
    static const QStringList harmless{"set_color", "set_stroke", "set_fill", "set_opacity", "animate"};
    for (const Site &site : all)
        for (const Node *call : chainCalls(*site.chain))
            if (!harmless.contains(call->children[0].text))
                return {};
    QPointF ends[2];
    for (int which = 0; which < 2; ++which) {
        const Node *node = constructorArgument(*root, which ? "end" : "start");
        if (!node || node->kind != Node::List || node->children.size() < 2)
            return {};
        for (int i = 0; i < 2; ++i) {
            const Node &part = node->children[i];
            const bool minus = part.kind == Node::Unary && part.text == "-";
            const Node &plain = minus ? part.children[0] : part;
            if (plain.kind != Node::Number)
                return {};
            (i ? ends[which].ry() : ends[which].rx()) = minus ? -plain.number : plain.number;
        }
    }
    return QPair<QPointF, QPointF>(ends[0], ends[1]);
}

Edit Editor::setLineEnd(const QString &name, bool end, QPointF to) const { return setArgument(name, end ? "end" : "start", pointText(to)); }

Edit Editor::follow(const QString &name, const QString &path, double time) const {
    const World world = m_scene.at(time);
    const Object mover = world.objects.value(name), way = world.objects.value(path);
    if (name == path || mover.parts.isEmpty() || way.parts.isEmpty() || !isPath(way.kind) || isGrid(mover.kind) || mover.kind == "plot")
        return refuse(Texts::tr("%1 can't move along %2").arg(name, path));
    const QPainterPath &line = way.parts[0].path;
    const bool loop = isLoop(way.kind);
    double from = nearestAlong(line, mover.center());
    QStringList lines;
    if (distance(pointAlong(line, from), mover.center()) > onPath) {
        lines << "self.play(" + name + ".animate.move_to(" + path + ".get_start()))";
        from = 0;
    }
    // All the way round a loop, and to the far end of a line it stands in the
    // middle of. From its end, back.
    if (loop ? from > 0.9999 : from < 0.001)
        from = 0;
    const double to = loop ? from + 1 : from > 0.999 ? 0 : 1;
    lines << "self.play(" + along(name, path, loop, from > 0.999 ? 1 : from, to) + ", run_time=2)";
    return checked(insertAfter(std::max(insertionStep(name, time), insertionStep(path, time)), lines), Texts::tr("%1 can't move along %2").arg(name, path));
}

Edit Editor::bend(const QString &name, const QString &path, double time) const {
    for (const Step &step : m_scene.steps) {
        if (step.kind != Step::Play || std::abs(step.finish() - time) > instant)
            continue;
        for (const Animation &animation : step.animations) {
            if (animation.target != name || animation.kind != "animate")
                continue;
            const auto calls = chainCalls(animation.node);
            if (calls.size() != 1 || calls[0]->children[0].text != "move_to")
                return {};
            const World before = m_scene.at(step.begin), after = m_scene.at(time);
            const Object way = after.objects.value(path);
            // Along a straight line it goes already.
            if (!isPath(way.kind) || way.kind == "Line" || way.kind == "Arrow" || way.parts.isEmpty() || !before.objects.contains(path))
                return {};
            const QPainterPath &line = way.parts[0].path;
            const QPointF a = before.objects.value(name).center(), b = after.objects.value(name).center();
            const double from = nearestAlong(line, a);
            double to = nearestAlong(line, b);
            if (distance(pointAlong(line, from), a) > onPath || distance(pointAlong(line, to), b) > onPath || distance(a, b) < onPath)
                return {};
            const bool loop = isLoop(way.kind);
            // The short way round.
            if (loop)
                to += to - from > 0.5 ? -1 : from - to > 0.5 ? 1 : 0;
            Edit edit;
            edit.pieces = {{animation.node.start, animation.node.end - animation.node.start, along(name, path, loop, from, to)}};
            return checked(edit, {});
        }
    }
    return {};
}

Edit Editor::place(const QString &name, QPointF to, double time, bool animate) const {
    const Step *riding = nullptr;
    const Animation *ridden = ride(name, time, &riding);
    if (animate) {
        // A ride that ends here is what is being corrected. It is straight
        // until it is dropped on the path again.
        if (ridden && correctable(*riding, time)) {
            Edit edit;
            edit.pieces = {{ridden->node.start, ridden->node.end - ridden->node.start, name + ".animate.move_to(" + pointText(to) + ')'}};
            return edit;
        }
        return animated(name, "move_to", pointText(to), time);
    }
    // Where a ride left it is a place on the path.
    if (ridden) {
        const Node *path = ridden->node.positional().value(1);
        const Object way = path ? m_scene.at(time).objects.value(path->text) : Object();
        if (!isPath(way.kind) || way.parts.isEmpty())
            return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
        const QPainterPath &line = way.parts[0].path;
        const bool loop = isLoop(way.kind);
        const double end = nearestAlong(line, to);
        if (distance(pointAlong(line, end), to) > onPath)
            return refuse(Texts::tr("%1 moves along %2 here. Turn on Animate to take it further.").arg(name, path->text));
        const double from = nearestAlong(line, m_scene.at(riding->begin).objects.value(name).center());
        Edit edit;
        edit.pieces = {{ridden->node.start, ridden->node.end - ridden->node.start, along(name, path->text, loop, from, loop && end <= from ? end + 1 : end)}};
        return edit;
    }
    const QList<Site> all = sites(name, time);
    if (all.isEmpty() || !chainRoot(*all[0].chain))
        return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));

    // The last thing that placed it is what to correct.
    const Site *last = nullptr;
    const Node *call = nullptr;
    for (const Site &site : all)
        for (const Node *each : chainCalls(*site.chain))
            if (places(each->children[0].text)) {
                last = &site;
                call = each;
            }
    Edit edit;
    const Node *root = chainRoot(*all[0].chain);
    // A line is where its ends are.
    if (const auto ends = lineEnds(name, time)) {
        const QPointF by = to - m_scene.at(time).objects.value(name).center();
        const Node *a = constructorArgument(*root, "start"), *b = constructorArgument(*root, "end");
        edit.pieces = {{a->start, a->end - a->start, pointText(ends->first + by)}, {b->start, b->end - b->start, pointText(ends->second + by)}};
        return edit;
    }
    if (call && call->children[0].text == "move_to" && call->positional().size() == 1 && call->children.size() == 2) {
        const Node *old = call->positional()[0];
        edit.pieces = {{old->start, old->end - old->start, pointText(to)}};
    } else {
        edit.pieces = {{(last ? last : &all[0])->chain->end, 0, ".move_to(" + pointText(to) + ')'}};
    }
    return edit;
}

Edit Editor::resize(const QString &name, double across, double up, double time, bool animate) const {
    const double factor = std::abs(std::log(across)) > std::abs(std::log(up)) ? across : up;
    const QList<Site> all = sites(name, time);
    const Node *root = all.isEmpty() ? nullptr : chainRoot(*all[0].chain);
    if (!root)
        return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
    if (animate) {
        double whole = factor;
        for (const Site &site : all)
            if (correctable(*site.step, time))
                if (const Node *call = lastCall(site.chain, "scale"); call && call->positional().size() == 1 && call->positional()[0]->kind == Node::Number)
                    whole *= call->positional()[0]->number;
        return animated(name, "scale", number(whole), time);
    }
    static const QHash<QString, QStringList> sizes{
        {"Circle", {"radius"}},   {"Dot", {"radius"}},          {"Square", {"side_length"}}, {"Rectangle", {"width", "height"}},
        {"Triangle", {"radius"}}, {"Star", {"outer_radius"}},   {"Text", {"font_size"}},     {"MathTypst", {"font_size"}},
        {"Ellipse", {"width", "height"}},   {"Axes", {"x_length", "y_length"}},
    };
    bool turned = false;
    for (const Site &site : all)
        turned |= lastCall(site.chain, "rotate") != nullptr;
    Edit edit;
    const QStringList keys = sizes.value(root->children[0].text);
    for (const QString &key : keys) {
        const Node *node = constructorArgument(*root, key);
        if (!node || node->kind != Node::Number)
            continue;
        const double value = key == "font_size" ? std::max(1.0, std::round(node->number * factor))
            : std::max(0.02, node->number * (turned || keys.size() < 2 ? factor : key == "width" || key == "x_length" ? across : up));
        edit.pieces << Edit::Piece{node->start, node->end - node->start, number(value)};
    }
    if (!edit.pieces.isEmpty() && edit.pieces.size() == keys.size())
        return edit;
    edit.pieces.clear();
    const Node *call = lastCall(all[0].chain, "scale");
    if (call && call->positional().size() == 1 && call->positional()[0]->kind == Node::Number) {
        const Node *old = call->positional()[0];
        edit.pieces = {{old->start, old->end - old->start, number(old->number * factor)}};
    } else {
        edit.pieces = {{all[0].chain->end, 0, ".scale(" + number(factor) + ')'}};
    }
    return edit;
}

Edit Editor::turn(const QString &name, double by, double time, bool animate) const {
    const QList<Site> all = sites(name, time);
    if (all.isEmpty() || !chainRoot(*all[0].chain))
        return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
    const auto text = [](double angle) { return number(angle) + " * DEGREES"; };
    const Site *site = &all[0];
    if (animate) {
        site = nullptr;
        for (const Site &each : all)
            if (correctable(*each.step, time))
                site = &each;
    }
    const Node *call = site ? lastCall(site->chain, "rotate") : nullptr;
    const auto before = call && call->positional().size() == 1 ? degrees(call->positional()[0]) : std::nullopt;
    if (animate)
        return animated(name, "rotate", text(before.value_or(0) + by), time);
    Edit edit;
    if (before) {
        const Node *old = call->positional()[0];
        edit.pieces = {{old->start, old->end - old->start, text(*before + by)}};
    } else {
        edit.pieces = {{site->chain->end, 0, ".rotate(" + text(by) + ')'}};
    }
    return edit;
}

Edit Editor::paint(const QString &name, const QString &color, double time, bool animate) const {
    if (animate)
        return animated(name, "set_color", color, time);
    const QList<Site> all = sites(name, time);
    for (int i = int(all.size()) - 1; i >= 0; --i)
        if (const Node *call = lastCall(all[i].chain, "set_color"); call && call->positional().size() == 1) {
            const Node *old = call->positional()[0];
            Edit edit;
            edit.pieces = {{old->start, old->end - old->start, color}};
            return edit;
        }
    // Axes take no color of their own; what they are made of does.
    if (const Step *step = m_scene.definition(name); step && chainRoot(step->node) && isGrid(chainRoot(step->node)->children[0].text)) {
        Edit edit;
        edit.pieces = {{step->node.end, 0, ".set_color(" + color + ')'}};
        return edit;
    }
    return setArgument(name, "color", color);
}

Edit Editor::setArgument(const QString &name, const QString &key, const QString &value) const {
    const Step *step = m_scene.definition(name);
    const Node *root = step ? chainRoot(step->node) : nullptr;
    if (!root)
        return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
    Edit edit;
    if (const Node *old = constructorArgument(*root, key))
        edit.pieces = {{old->start, old->end - old->start, value}};
    else
        // After the last argument, before a trailing comma or line break.
        edit.pieces = {{root->children.size() > 1 ? root->children.last().end : root->end - 1, 0,
                        (root->children.size() > 1 ? ", " : "") + key + '=' + value}};
    return edit;
}

Edit Editor::removeObjects(const QStringList &names) const {
    Edit edit;
    const auto touched = [&](int start, int end) -> QString {
        for (const QString &name : names)
            if (mentions(start, end, name))
                return name;
        return {};
    };
    auto removeLines = [&](const Step &step) {
        const int from = lineStart(step.start), to = std::min(int(s.size()), lineEnd(step.end) + 1);
        edit.pieces << Edit::Piece{from, to - from, {}};
    };
    int kept = 0;
    for (const Step &step : m_scene.steps) {
        const QString name = touched(step.start, step.end);
        if (name.isEmpty()) {
            ++kept;
            continue;
        }
        if ((step.kind == Step::Define || step.kind == Step::Change) && names.contains(step.name)) {
            removeLines(step);
        } else if (step.kind == Step::Play || step.kind == Step::Add || step.kind == Step::Remove) {
            QList<const Node *> stay;
            bool any = false;
            for (int i = 1; i < step.node.children.size(); ++i) {
                const Node &argument = step.node.children[i];
                if (!touched(argument.start, argument.end).isEmpty())
                    continue;
                stay << &argument;
                any |= argument.keyword.isEmpty();
            }
            if (!any) {
                removeLines(step);
                continue;
            }
            ++kept;
            const int open = step.node.children[0].end + 1, close = step.node.end - 1;
            edit.pieces << Edit::Piece{open, close - open, argumentList(stay)};
        } else {
            return refuse(Texts::tr("%1 is still used on line %2").arg(name).arg(step.line));
        }
    }
    // Python needs something in construct().
    if (kept == 0 && !edit.pieces.isEmpty())
        edit.pieces.first().text = m_scene.indent + "pass\n";
    return edit;
}

Edit Editor::duplicate(const QStringList &names, double time, QStringList *made) const {
    const World world = m_scene.at(time);
    QHash<QString, QString> copies;
    QStringList lines, entrances;
    int after = insertionStep({}, time);
    for (const QString &name : names) {
        const QList<Site> all = sites(name, time);
        const Node *root = all.isEmpty() ? nullptr : chainRoot(*all[0].chain);
        const Object object = world.objects.value(name);
        if (!root || object.parts.isEmpty())
            return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
        QString base = name;
        while (base.size() > 1 && base.back().isDigit())
            base.chop(1);
        const QString copy = freeName(base, copies.values());
        // A graph copied along with its axes belongs to the new ones.
        const Node &callee = root->children[0];
        QString line = s.mid(root->start, root->end - root->start);
        if (isPlot(*root))
            line = copies.value(callee.children[0].text, callee.children[0].text) + s.mid(callee.children[0].end, root->end - callee.children[0].end);
        // A line is where its ends are, and keeps them to be dragged by.
        const auto ends = lineEnds(name, time);
        if (ends) {
            const Node *a = constructorArgument(*root, "start"), *b = constructorArgument(*root, "end");
            const QPointF aside(0.5, -0.5);
            Edit moved;
            moved.pieces = {{a->start - root->start, a->end - a->start, pointText(ends->first + aside)},
                            {b->start - root->start, b->end - b->start, pointText(ends->second + aside)}};
            line = moved.applied(line);
        }
        // Whatever changed it since, but where to: that is the last thing said.
        for (const Site &site : all)
            for (const Node *call : chainCalls(*site.chain))
                if (!places(call->children[0].text) && call->children[0].text != "animate")
                    line += s.mid(call->children[0].children[0].end, call->end - call->children[0].children[0].end);
        if (!isPlot(*root) && !ends)
            line += ".move_to(" + pointText(object.center() + QPointF(0.5, -0.5)) + ')';
        copies.insert(name, copy);
        *made << copy;
        lines << copy + " = " + line;
        entrances << entrance(object.kind) + '(' + copy + ')';
        after = std::max(after, insertionStep(name, time));
    }
    lines << "self.play(" + entrances.join(", ") + ')';
    return checked(insertAfter(after, lines), Texts::tr("%1 is made by code the canvas can't change").arg(names.join(", ")));
}

Edit Editor::setDuration(int index, double seconds) const {
    const Step &step = m_scene.steps[index];
    const QString value = number(std::max(0.1, seconds));
    Edit edit;
    const Node *old = step.node.argument(step.kind == Step::Wait ? "duration" : "run_time");
    if (step.kind == Step::Wait && !old)
        old = step.node.positional().value(0);
    if (old)
        edit.pieces = {{old->start, old->end - old->start, value}};
    else if (step.kind == Step::Wait)
        edit.pieces = {{step.node.end - 1, 0, value}};
    else
        edit.pieces = {{step.node.children.last().end, 0, ", run_time=" + value}};
    return edit;
}

Edit Editor::setAnimation(int index, int which, const QString &kind) const {
    const Animation &animation = m_scene.steps[index].animations[which];
    if (animation.kind == "animate" || animation.kind == "MoveAlongPath" || animation.kind.isEmpty())
        return refuse(Texts::tr("This one is a change to %1, not an effect to swap").arg(animation.target));
    const Node &callee = animation.node.children[0];
    Edit edit;
    edit.pieces = {{callee.start, callee.end - callee.start, kind}};
    return edit;
}

int Editor::timedBeside(int step, int direction) const {
    for (int i = step + direction; i >= 0 && i < m_scene.steps.size(); i += direction)
        if (m_scene.steps[i].timed())
            return i;
    return -1;
}

// What stands right before a timed step was written for it, so it goes along.
int Editor::blockStart(int step) const {
    while (step > 0 && !m_scene.steps[step - 1].timed())
        --step;
    return step;
}

Edit Editor::removeStep(int index) const {
    const Step &step = m_scene.steps[index];
    const int from = lineStart(step.start), to = std::min(int(s.size()), lineEnd(step.end) + 1);
    Edit edit;
    edit.pieces = {{from, to - from, m_scene.steps.size() == 1 ? m_scene.indent + "pass\n" : QString()}};
    edit.time = step.begin;
    return edit;
}

Edit Editor::moveStep(int index, int direction) const {
    const int other = timedBeside(index, direction);
    if (other < 0)
        return refuse(direction < 0 ? Texts::tr("This is already the first step") : Texts::tr("This is already the last step"));
    const int first = std::min(index, other), second = std::max(index, other);
    const int a = lineStart(m_scene.steps[blockStart(first)].start), aEnd = lineEnd(m_scene.steps[first].end);
    const int b = lineStart(m_scene.steps[blockStart(second)].start), bEnd = lineEnd(m_scene.steps[second].end);
    Edit edit;
    edit.pieces = {{a, bEnd - a, s.mid(b, bEnd - b) + s.mid(aEnd, b - aEnd) + s.mid(a, aEnd - a)}};
    return checked(edit, Texts::tr("It can't go there: one of the two needs what the other makes"));
}

Edit Editor::joinPrevious(int index) const {
    const Step &step = m_scene.steps[index];
    const int before = timedBeside(index, -1);
    if (before < 0 || step.kind != Step::Play || m_scene.steps[before].kind != Step::Play)
        return refuse(Texts::tr("There is no animation before this one to play it with"));
    const Step &previous = m_scene.steps[before];
    QList<const Node *> arguments = previous.node.positional() + step.node.positional();
    for (int i = 1; i < previous.node.children.size(); ++i)
        if (!previous.node.children[i].keyword.isEmpty())
            arguments << &previous.node.children[i];
    // The joined play stands where the second one did, after what it needs.
    Edit edit;
    const int from = lineStart(previous.start), to = std::min(int(s.size()), lineEnd(previous.end) + 1);
    edit.pieces = {{from, to - from, {}}, {step.start, step.end - step.start, "self.play(" + argumentList(arguments) + ')'}};
    edit.time = previous.begin;
    for (const Animation &one : previous.animations)
        for (const Animation &two : step.animations)
            if (one.target == two.target)
                return refuse(Texts::tr("%1 can't do two things at once").arg(one.target));
    return checked(edit, Texts::tr("It can't go there: one of the two needs what the other makes"));
}
