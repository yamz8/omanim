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

// A turn or a size about the object's own middle, with nothing else to it.
const Node *plain(const Node *call) {
    if (!call || call->children.size() != 2 || call->positional().size() != 1)
        return nullptr;
    const Node *by = call->positional()[0];
    return (call->children[0].text == "rotate" ? degrees(by).has_value() : by->kind == Node::Number) ? call : nullptr;
}

// How far from a path still counts as on it: positions are written rounded.
constexpr double onPath = 0.02;

QString fine(double value) { return QString::number(value, 'f', 4).remove(QRegularExpression("\\.?0+$")); }

// The animation that takes `name` from one proportion of a path to another.
// `rest` is what else its call was given.
QString along(const QString &name, const QString &path, bool loop, double from, double to, const QString &easing = "smooth", const QString &rest = {}) {
    from = std::round(from * 10000) / 10000;
    double way = std::round((to - from) * 10000) / 10000;
    const QString start = "MoveAlongPath(" + name + ", " + path + rest;
    if (from == 0 && way == 1)
        return start + (easing == "smooth" ? ")" : ", rate_func=" + easing + ')');
    // Manim stops with an error at 1.0000000000000002.
    while (!loop && from + way > 1)
        way -= 0.0001;
    while (!loop && from + way < 0)
        way += 0.0001;
    const QString size = fine(std::abs(way)), by = (size == "1" ? QString() : size + " * ") + easing + "(t)";
    const QString sum = from == 0 && way > 0 ? by : fine(from) + (way < 0 ? " - " : " + ") + by;
    return start + ", rate_func=lambda t: " + (loop ? '(' + sum + ") % 1" : sum) + ')';
}

// The point written as [x, y, 0], if it is plain numbers.
std::optional<QPointF> pointOf(const Node &node) {
    double at[2] = {};
    for (int i = 0; i < 2; ++i) {
        const Node *each = node.kind == Node::List && node.children.size() > i ? &node.children[i] : nullptr;
        const bool minus = each && each->kind == Node::Unary && each->text == "-";
        if (minus)
            each = &each->children[0];
        if (!each || each->kind != Node::Number)
            return {};
        at[i] = minus ? -each->number : each->number;
    }
    return QPointF(at[0], at[1]);
}

// How far from the other an updater keeps what it moves.
std::optional<QPointF> offsetOf(const Node &updater) {
    const Node *to = !updater.children.isEmpty() && updater.children[0].isMethodCall() ? updater.children[0].positional().value(0) : nullptr;
    if (!to)
        return {};
    if (to->kind == Node::Binary && to->text == "+" && to->children[1].kind == Node::List)
        return pointOf(to->children[1]);
    return to->isMethodCall() && to->children[0].text == "get_center" && updater.children[0].children[0].text == "move_to" ? std::optional(QPointF()) : std::nullopt;
}

double distance(QPointF a, QPointF b) { return std::hypot(a.x() - b.x(), a.y() - b.y()); }

QString entrance(const QString &kind) { return kind == "Text" || kind == "MathTypst" ? "Write" : kind == "Dot" ? "FadeIn" : "Create"; }

} // namespace

QList<Edit::Piece> Edit::ordered() const {
    QList<Piece> sorted(pieces.rbegin(), pieces.rend());
    std::stable_sort(sorted.begin(), sorted.end(), [](const Piece &a, const Piece &b) { return a.start > b.start; });
    return sorted;
}

QString Edit::applied(const QString &source) const {
    QString text = source;
    for (const Piece &piece : ordered())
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
    // One that ends back where it began has no end to correct.
    return !m_anew && step.kind == Step::Play && std::abs(step.finish() - time) <= instant && pace(int(&step - m_scene.steps.constData())) != "there_and_back";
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
    const Scene after = Scene::read(edit.applied(s), m_scene.name, m_scene.which);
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

// Whether this expression means the object of that name: not a word in a text,
// nor what a lambda calls its own.
bool Editor::names(const Node &node, const QString &name) const {
    if (node.kind == Node::Name)
        return node.text == name;
    if (node.kind == Node::Other)
        return mentions(node.start, node.end, name);
    if (node.kind == Node::Lambda && node.text == name)
        return false;
    return std::any_of(node.children.begin(), node.children.end(), [&](const Node &child) { return names(child, name); });
}

bool Editor::uses(const Step &step, const QString &name) const {
    if (step.kind == Step::Ignored)
        return false;
    return step.kind == Step::Code ? mentions(step.start, step.end, name) : step.name == name || names(step.node, name);
}

Edit Editor::between(const QString &before, const QString &after) {
    const qsizetype least = std::min(before.size(), after.size());
    qsizetype from = 0, back = 0;
    while (from < least && before[from] == after[from])
        ++from;
    while (back < least - from && before[before.size() - 1 - back] == after[after.size() - 1 - back])
        ++back;
    Edit edit;
    if (before != after)
        edit.pieces = {{int(from), int(before.size() - from - back), after.mid(from, after.size() - from - back)}};
    return edit;
}

const Node *Editor::styleArgument(const Node &call, const QString &key) {
    if (const Node *given = call.argument(key))
        return given;
    // set_fill(color, opacity), set_stroke(color, width, opacity)
    const int place = key == "width" ? 1 : call.children[0].text == "set_fill" ? 1 : 2;
    return call.positional().value(place);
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
        if (step.timed() ? step.begin < time - instant : step.begin <= time + instant && !name.isEmpty() && uses(step, name))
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
    const Scene after = Scene::read(edit.applied(s), m_scene.name, m_scene.which);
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

QString Editor::graphColor() const {
    QStringList colors{"BLUE", "YELLOW", "GREEN", "RED", "PURPLE", "ORANGE", "TEAL", "PINK"};
    for (const Step &step : m_scene.steps)
        if (const Node *root = step.kind == Step::Define ? chainRoot(step.node) : nullptr; root && isPlot(*root))
            if (const Node *color = root->argument("color"); color && colors.size() > 1)
                colors.removeAll(color->text);
    return colors.first();
}

Edit Editor::addGraph(const QString &axes, double time) const {
    const QString name = freeName("graph");
    const auto lines = [&](const QString &on) {
        return QStringList{name + " = " + on + ".plot(lambda x: np.sin(x), color=" + graphColor() + ')', "self.play(Create(" + name + "))"};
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
    if (!m_scene.at(time).objects.contains(name))
        return refuse(Texts::tr("%1 isn't made until later").arg(name));
    // The animation that ends at the playhead is the one being made: a second
    // drag corrects it rather than adding another.
    for (const Site &site : sites(name, time)) {
        if (!correctable(*site.step, time))
            continue;
        Edit edit;
        const Node *call = lastCall(site.chain, method);
        // What places it after this one would move it on from there.
        if (call && method == "move_to")
            for (const Node *each : chainCalls(*site.chain))
                if (each->start == call->start && each->end > call->end && (places(each->children[0].text) || each->argument("about_point")))
                    call = nullptr;
        if (call && method == "move_to" && call->children.size() > 2)
            call = nullptr;
        // One more turn or size goes with the last only when that is a plain
        // one about its own middle.
        if (method == "rotate" || method == "scale")
            call = plain(call);
        static const QRegularExpression keyed("^(\\w+)=(.*)$");
        const auto key = keyed.match(value);
        const Node *old = !call ? nullptr : key.hasMatch() ? styleArgument(*call, key.captured(1)) : call->positional().value(0);
        if (old)
            edit.pieces = {{old->start, old->end - old->start, key.hasMatch() ? key.captured(2) : value}};
        else if (call && key.hasMatch() && call->children.size() > 1)
            edit.pieces = {{call->children.last().end, 0, ", " + value}};
        else if (call && call->children.size() == 2) {
            const int from = int(s.indexOf('(', call->children[0].end)) + 1;
            edit.pieces = {{from, call->close - from, value}};
        } else
            edit.pieces = {{site.chain->end, 0, '.' + method + '(' + value + ')'}};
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
    // Some already move in the step that ends here: the others join it, if
    // all it needs has been made by then.
    int needs = -1;
    for (const QString &animation : std::as_const(fresh))
        needs = std::max(needs, insertionStep(animation.section('.', 0, 0), time));
    // One that already does something there can't do another thing at once.
    const auto busy = [&](const Step &step) {
        return std::any_of(step.animations.begin(), step.animations.end(), [&](const Animation &each) {
            return std::any_of(fresh.begin(), fresh.end(), [&](const QString &animation) { return animation.section('.', 0, 0) == each.target; });
        });
    };
    if (!all.pieces.isEmpty())
        for (const Step &step : m_scene.steps)
            if (correctable(step, time) && !busy(step) && needs <= &step - m_scene.steps.constData() && !step.node.positional().isEmpty()) {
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

Edit Editor::setLineEnd(const QString &name, bool end, QPointF to, double time) const { return setArgument(name, end ? "end" : "start", pointText(to), time); }

Edit Editor::reroute(const QString &name, const Animation &ridden, const Step &step, QPointF to) const {
    const Node *path = ridden.node.positional().value(1);
    const Object way = path ? m_scene.at(step.finish()).objects.value(path->text) : Object();
    const Node *easing = easingOf(ridden);
    const QString pace = easing ? easing->text : QString("smooth");
    // An easing for the whole play() would go before the one written here.
    if (!isPath(way.kind) || way.parts.isEmpty() || (pace != "smooth" && pace != "linear") || step.node.argument("rate_func"))
        return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
    const QPainterPath &line = way.parts[0].path;
    const double end = nearestAlong(line, to);
    if (distance(pointAlong(line, end), to) > onPath)
        return refuse(Texts::tr("%1 moves along %2 here. Turn on Animate to take it further.").arg(name, path->text));
    // Where it is as it sets off, and halfway, which way round it goes.
    const World first = m_scene.at(step.begin + step.duration * 1e-4), middle = m_scene.at(step.begin + step.duration / 2);
    const Object before = first.objects.value(path->text), then = middle.objects.value(path->text);
    if (before.parts.isEmpty() || then.parts.isEmpty())
        return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
    const double from = nearestAlong(before.parts[0].path, first.objects.value(name).center());
    double target = end;
    if (isLoop(way.kind)) {
        double half = nearestAlong(then.parts[0].path, middle.objects.value(name).center()) - from;
        half -= std::round(half);
        const double wanted = std::abs(half) > 0.499 ? 1 : 2 * half;
        double best = 1e9;
        for (const int round : {-1, 0, 1})
            if (const double by = end + round - from; std::abs(by) <= 1.0005 && std::abs(by) > 0.001 && std::abs(by - wanted) < best) {
                best = std::abs(by - wanted);
                target = end + round;
            }
    }
    QString rest;
    for (int i = 1; i < ridden.node.children.size(); ++i)
        if (const Node &argument = ridden.node.children[i]; !argument.keyword.isEmpty() && argument.keyword != "rate_func" && argument.keyword != "path")
            rest += ", " + argument.keyword + '=' + s.mid(argument.start, argument.end - argument.start);
    Edit edit;
    edit.pieces = {{ridden.node.start, ridden.node.end - ridden.node.start, along(name, path->text, isLoop(way.kind), from < 0.0005 ? 0 : from, target, pace, rest)}};
    return edit;
}

Edit Editor::attach(const QString &name, const QString &to, double time) const {
    const World world = m_scene.at(time);
    const Object object = world.objects.value(name), other = world.objects.value(to);
    // Not in a ring of them, each waiting for the next.
    if (to == name || carriedBy(world, to).contains(name))
        return refuse(Texts::tr("%1 can't be attached to %2").arg(name, to));
    if (object.parts.isEmpty() || other.parts.isEmpty() || isGrid(object.kind) || object.kind == "plot" || world.updaters.contains(name))
        return refuse(Texts::tr("%1 can't be attached to %2").arg(name, to));
    const QString own = to == "m" ? "it" : "m";
    Edit edit = insertAfter(std::max(insertionStep(name, time), insertionStep(to, time)),
                            {name + ".add_updater(lambda " + own + ": " + own + ".move_to(" + to + ".get_center() + " + pointText(object.center() - other.center()) + "))"});
    // In the middle of a pause it goes after it, so that is where to look.
    edit.time = std::max(edit.time, time);
    return checked(edit, Texts::tr("%1 can't be attached to %2").arg(name, to));
}

Edit Editor::detach(const QString &name, double time) const {
    // Attached at this same moment, it never was.
    for (int i = int(m_scene.steps.size()) - 1; i >= 0; --i)
        if (const Step &step = m_scene.steps[i]; step.kind == Step::Change && step.name == name && std::abs(step.begin - time) <= instant && lastCall(&step.node, "add_updater"))
            if (chainCalls(step.node).size() == 1) {
                Edit edit = removeStep(i);
                edit.time = -1;
                return edit;
            }
    Edit edit = insertAfter(insertionStep(name, time), {name + ".clear_updaters()"});
    edit.time = std::max(edit.time, time);
    return edit;
}

double Editor::scaled(const QString &name, double time) const {
    double factor = 1;
    for (const Site &site : sites(name, time))
        for (const Node *call : chainCalls(*site.chain))
            if (call->children[0].text == "scale" && call->positional().size() == 1 && call->positional()[0]->kind == Node::Number)
                factor *= call->positional()[0]->number;
    return factor > 0 ? factor : 1;
}

Edit Editor::style(const QString &name, const QString &method, const QString &key, double value, double time, bool animate) const {
    if (animate)
        return animated(name, method, key + '=' + number(value), time);
    // What set it last is what to correct.
    const QList<Site> all = sites(name, time);
    for (int i = int(all.size()) - 1; i >= 0; --i)
        if (const Node *call = lastCall(all[i].chain, method))
            if (const Node *old = styleArgument(*call, key)) {
                Edit edit;
                edit.pieces = {{old->start, old->end - old->start, number(value)}};
                return edit;
            }
    return setArgument(name, method == "set_fill" ? "fill_opacity" : "stroke_width", number(value), time);
}

Edit Editor::follow(const QString &name, const QString &path, double time) const {
    const World world = m_scene.at(time);
    const Object mover = world.objects.value(name), way = world.objects.value(path);
    if (world.updaters.contains(name))
        return refuse(Texts::tr("%1 goes where %2 goes. Detach it to move it by itself.").arg(name, attachedTo(world, name)));
    if (name == path || carriedBy(world, path).contains(name) || mover.parts.isEmpty() || way.parts.isEmpty() || !isPath(way.kind) || isGrid(mover.kind) || mover.kind == "plot")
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
            // An easing for the whole play() would go before the one written here.
            if (calls.isEmpty() || calls.last()->children[0].text != "move_to" || calls.size() > 2 || (calls.size() == 2 && calls[0]->children[0].text != "animate")
                || step.node.argument("rate_func"))
                return {};
            const Node *easing = easingOf(animation);
            QString rest;
            if (calls.size() == 2)
                for (int i = 1; i < calls[0]->children.size(); ++i)
                    if (const Node &argument = calls[0]->children[i]; argument.keyword != "rate_func")
                        rest += ", " + argument.keyword + '=' + s.mid(argument.start, argument.end - argument.start);
            const World before = m_scene.at(step.begin), after = m_scene.at(time);
            const Object way = after.objects.value(path);
            // Along a straight line it goes already.
            if (carriedBy(after, path).contains(name) || !isPath(way.kind) || way.kind == "Line" || way.kind == "Arrow" || way.parts.isEmpty() || !before.objects.contains(path))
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
            edit.pieces = {{animation.node.start, animation.node.end - animation.node.start, along(name, path, loop, from, to, easing ? easing->text : "smooth", rest)}};
            return checked(edit, {});
        }
    }
    return {};
}

Edit Editor::place(const QString &name, QPointF to, double time, bool animate) const {
    if (const World world = m_scene.at(time); world.updaters.contains(name)) {
        const QString other = attachedTo(world, name);
        // Its place is how far from the other it is.
        const Node updater = world.updaters.value(name);
        const Node &body = updater.children[0];
        const Node *sum = body.isMethodCall() ? body.positional().value(0) : nullptr;
        if (animate || !sum || sum->kind != Node::Binary || sum->text != "+" || sum->children[1].kind != Node::List)
            return refuse(Texts::tr("%1 goes where %2 goes. Detach it to move it by itself.").arg(name, other));
        const Node &offset = sum->children[1];
        Edit edit;
        // Where it was put before that goes along, or it would jump there. It
        // is all that shows, too, until something plays.
        for (const Step &step : m_scene.steps)
            if (step.kind == Step::Change && step.name == name && lastCall(&step.node, "add_updater") && step.begin <= time + instant) {
                const World then = m_scene.at(step.begin);
                const QPointF own = then.objects.value(name).center(), from = then.objects.value(other).center();
                if (const auto old = pointOf(offset); old && distance(own, from + *old) < 0.02)
                    edit = settle(name, from + to - world.objects.value(other).center(), step.begin);
            }
        if (!edit.error.isEmpty())
            edit = {};
        edit.pieces << Edit::Piece{offset.start, offset.end - offset.start, pointText(to - world.objects.value(other).center())};
        return edit;
    }
    const Step *riding = nullptr;
    const Animation *ridden = ride(name, time, &riding);
    if (animate) {
        // Elsewhere on its path is where a ride that ends here should end.
        // Anywhere else is the next move.
        if (ridden && correctable(*riding, time)) {
            const Edit edit = reroute(name, *ridden, *riding, to);
            return edit.error.isEmpty() ? edit : Editor(s, m_scene, true).animated(name, "move_to", pointText(to), time);
        }
        return animated(name, "move_to", pointText(to), time);
    }
    if (ridden)
        return reroute(name, *ridden, *riding, to);
    return settle(name, to, time);
}

Edit Editor::withFollowers(const Edit &edit) const {
    if (!edit.error.isEmpty() || edit.pieces.isEmpty())
        return edit;
    const auto attaching = [](const Scene &scene) {
        QList<int> all;
        for (int i = 0; i < scene.steps.size(); ++i)
            if (const Step &step = scene.steps[i]; step.kind == Step::Change && lastCall(&step.node, "add_updater"))
                all << i;
        return all;
    };
    const QList<int> before = attaching(m_scene);
    if (before.isEmpty())
        return edit;
    QString text = edit.applied(s);
    Scene now = Scene::read(text, m_scene.name, m_scene.which);
    bool changed = false;
    for (int i = 0; i < before.size(); ++i) {
        const QList<int> after = attaching(now);
        if (after.size() != before.size())
            break;
        const Step &old = m_scene.steps[before[i]], &step = now.steps[after[i]];
        const World was = m_scene.at(old.begin), is = now.at(step.begin);
        const QString other = attachedTo(is, step.name);
        if (other.isEmpty() || !was.updaters.contains(step.name))
            continue;
        const QPointF by = is.objects.value(other).center() - was.objects.value(other).center();
        const QPointF own = is.objects.value(step.name).center();
        // Its place before was one of its own, if it jumps from there.
        const auto offset = offsetOf(is.updaters.value(step.name));
        if (!offset || distance(was.objects.value(step.name).center(), was.objects.value(other).center() + *offset) > 0.02)
            continue;
        // Unless it was moved, too.
        if (distance(by, {}) < 0.005 || distance(own, was.objects.value(step.name).center()) > 0.005)
            continue;
        const Edit along = Editor(text, now).settle(step.name, own + by, step.begin);
        if (!along.error.isEmpty() || along.pieces.isEmpty())
            continue;
        text = along.applied(text);
        now = Scene::read(text, m_scene.name, m_scene.which);
        changed = true;
    }
    if (!changed)
        return edit;
    Edit all = between(s, text);
    all.time = edit.time;
    all.name = edit.name;
    return all;
}

Edit Editor::settle(const QString &name, QPointF to, double time) const {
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
                if (const Node *call = plain(lastCall(site.chain, "scale")))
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
    const Node *call = plain(lastCall(all[0].chain, "scale"));
    if (call) {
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
    call = plain(call);
    const auto before = call ? degrees(call->positional()[0]) : std::nullopt;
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
    // Given apart, its fill and outline would keep their colors.
    for (int i = int(all.size()) - 1; i >= 0; --i)
        for (const Node *call : chainCalls(*all[i].chain))
            if (const QString &method = call->children[0].text; (method == "set_fill" || method == "set_stroke") && (call->argument("color") || !call->positional().isEmpty())) {
                Edit edit;
                edit.pieces = {{all[i].chain->end, 0, ".set_color(" + color + ')'}};
                return edit;
            }
    if (const Node *root = all.isEmpty() ? nullptr : chainRoot(*all[0].chain); root && (root->argument("fill_color") || root->argument("stroke_color"))) {
        Edit edit;
        edit.pieces = {{all[0].chain->end, 0, ".set_color(" + color + ')'}};
        return edit;
    }
    // Axes take no color of their own; what they are made of does.
    if (const Step *step = m_scene.definition(name, time); step && chainRoot(step->node) && isGrid(chainRoot(step->node)->children[0].text)) {
        Edit edit;
        edit.pieces = {{step->node.end, 0, ".set_color(" + color + ')'}};
        return edit;
    }
    return setArgument(name, "color", color, time);
}

Edit Editor::setArgument(const QString &name, const QString &key, const QString &value, double time) const {
    const Step *step = m_scene.definition(name, time);
    const Node *root = step ? chainRoot(step->node) : nullptr;
    if (!root)
        return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
    Edit edit;
    if (const Node *old = constructorArgument(*root, key))
        edit.pieces = {{old->start, old->end - old->start, value}};
    else
        // After the last argument, before a trailing comma or line break.
        edit.pieces = {{root->children.size() > 1 ? root->children.last().end : root->close, 0,
                        (root->children.size() > 1 ? ", " : "") + key + '=' + value}};
    return edit;
}

Edit Editor::removeObjects(const QStringList &names) const {
    Edit edit;
    const auto touched = [&](const Node &node) {
        return std::any_of(names.begin(), names.end(), [&](const QString &name) { return this->names(node, name); });
    };
    auto removeLines = [&](const Step &step) {
        const int from = lineStart(step.start), to = std::min(int(s.size()), lineEnd(step.end) + 1);
        edit.pieces << Edit::Piece{from, to - from, {}};
    };
    int kept = 0;
    for (const Step &step : m_scene.steps) {
        const auto used = std::find_if(names.begin(), names.end(), [&](const QString &name) { return uses(step, name); });
        const QString name = used == names.end() ? QString() : *used;
        if (name.isEmpty()) {
            ++kept;
            continue;
        }
        // What was attached to it stays, by itself.
        if (((step.kind == Step::Define || step.kind == Step::Change) && names.contains(step.name))
            || (step.kind == Step::Change && lastCall(&step.node, "add_updater") && chainCalls(step.node).size() == 1)) {
            removeLines(step);
        } else if (step.kind == Step::Play || step.kind == Step::Add || step.kind == Step::Remove) {
            QStringList stay;
            bool any = false;
            for (int i = 1; i < step.node.children.size(); ++i) {
                const Node &argument = step.node.children[i];
                if (touched(argument)) {
                    // FadeIn(a, b) without a is FadeIn(b).
                    QList<const Node *> others;
                    bool left = false;
                    if (argument.isCall("FadeIn") || argument.isCall("FadeOut"))
                        for (int j = 1; j < argument.children.size(); ++j)
                            if (const Node &one = argument.children[j]; !touched(one)) {
                                others << &one;
                                left |= one.keyword.isEmpty();
                            }
                    if (left) {
                        stay << argument.children[0].text + '(' + argumentList(others) + ')';
                        any = true;
                    }
                    continue;
                }
                stay << argumentList({&argument});
                any |= argument.keyword.isEmpty();
            }
            if (!any) {
                removeLines(step);
                continue;
            }
            ++kept;
            const int open = step.node.children[0].end + 1, close = step.node.close;
            edit.pieces << Edit::Piece{open, close - open, stay.join(", ")};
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
        // np2 mustn't become np, which is numpy.
        if (base == "np")
            base = name;
        const QString copy = freeName(base, copies.values());
        // A graph copied along with its axes belongs to the new ones.
        const Node &callee = root->children[0];
        QString line = s.mid(root->start, root->end - root->start);
        if (isPlot(*root))
            line = copies.value(callee.children[0].text, callee.children[0].text) + s.mid(callee.children[0].end, root->close + 1 - callee.children[0].end);
        // On the same axes it would hide the one it was made from.
        if (const Node *color = root->argument("color"); color && isPlot(*root) && !copies.contains(callee.children[0].text))
            line.replace(color->start - root->start, color->end - color->start, graphColor());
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
        const auto add = [&](const Node &chain) {
            static const QStringList left{"animate", "add_updater", "clear_updaters"};
            for (const Node *call : chainCalls(chain))
                if (!places(call->children[0].text) && !left.contains(call->children[0].text))
                    line += '.' + s.mid(call->children[0].end - int(call->children[0].text.size()), call->close + 1 - call->children[0].end + int(call->children[0].text.size()));
        };
        bool defined = false;
        for (int i = 0; i < m_scene.steps.size(); ++i) {
            const Step &step = m_scene.steps[i];
            if (step.begin > time + instant || (step.timed() && step.begin > time - instant))
                break;
            if (&step == all[0].step)
                defined = true;
            if (!defined)
                continue;
            if ((step.kind == Step::Define || step.kind == Step::Change) && step.name == name)
                add(step.node);
            for (const Animation &animation : step.animations) {
                if (animation.target != name || pace(i) == "there_and_back")
                    continue;
                const auto given = animation.node.positional();
                if (animation.kind == "animate") {
                    add(animation.node);
                } else if (animation.kind == "Rotate" || animation.kind == "Rotating") {
                    const Node *angle = given.size() > 1 ? given[1] : animation.node.argument("angle");
                    line += ".rotate(" + (angle ? s.mid(angle->start, angle->end - angle->start) : QString(animation.kind == "Rotate" ? "PI" : "TAU")) + ')';
                } else if (animation.kind == "Transform" || animation.kind == "ReplacementTransform") {
                    return refuse(Texts::tr("%1 has turned into something else, which can't be copied").arg(name));
                }
            }
        }
        if (!isPlot(*root) && !ends)
            line += ".move_to(" + pointText(object.center() + QPointF(0.5, -0.5)) + ')';
        // Over several lines it needs brackets round it.
        if (line.contains('\n'))
            line = '(' + line + ')';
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
        edit.pieces = {{int(s.indexOf('(', step.node.children[0].end)) + 1, 0, value + (step.node.children.size() > 1 ? ", " : "")}};
    else
        edit.pieces = {{step.node.children.last().end, 0, ", run_time=" + value}};
    return edit;
}

QString Editor::pace(int index) const {
    const Step &step = m_scene.steps[index];
    static const QStringList own{"Write", "Unwrite", "DrawBorderThenFill", "Indicate", "Rotating", "AddTextLetterByLetter", "ShowIncreasingSubsets"};
    static const QStringList known{"smooth", "linear", "there_and_back"};
    const Node *whole = step.node.kind == Node::Call ? step.node.argument("rate_func") : nullptr;
    QString all;
    for (const Animation &animation : step.animations) {
        const Node *easing = whole ? whole : easingOf(animation);
        const QString one = easing ? easing->text : QString("smooth");
        if (own.contains(animation.kind) || !known.contains(one) || (!all.isEmpty() && all != one) || (easing && easing->kind != Node::Name))
            return {};
        all = one;
    }
    return all;
}

Edit Editor::setPace(int index, const QString &easing) const {
    const Step &step = m_scene.steps[index];
    if (easing == "there_and_back" && !std::all_of(step.animations.begin(), step.animations.end(), canReturn))
        return {};
    Edit edit;
    if (const Node *whole = step.node.argument("rate_func")) {
        edit.pieces = {{whole->start, whole->end - whole->start, easing}};
        return edit;
    }
    int done = -1;
    for (const Animation &animation : step.animations) {
        // Made before, and only named here.
        if (animation.node.kind != Node::Call && animation.kind != "animate")
            return refuse(Texts::tr("%1 is made by code the canvas can't change").arg("self.play()"));
        // One of several objects was seen to with the first of them.
        if (std::exchange(done, animation.node.start) == animation.node.start)
            continue;
        if (const Node *old = easingOf(animation)) {
            edit.pieces << Edit::Piece{old->start, old->end - old->start, easing};
        } else if (animation.kind != "animate") {
            edit.pieces << Edit::Piece{animation.node.children.last().end, 0, ", rate_func=" + easing};
        } else {
            // name.animate or name.animate(…), under the methods.
            const Node *at = &animation.node;
            while (at->text != "animate" || at->kind != Node::Attribute) {
                if (at->kind == Node::Call && at->children[0].kind == Node::Attribute && at->children[0].text == "animate")
                    break;
                at = &at->children[0];
            }
            if (at->kind == Node::Call && at->children.size() > 1)
                edit.pieces << Edit::Piece{at->children.last().end, 0, ", rate_func=" + easing};
            else if (at->kind == Node::Call)
                edit.pieces << Edit::Piece{at->close, 0, "rate_func=" + easing};
            else
                edit.pieces << Edit::Piece{at->end, 0, "(rate_func=" + easing + ')'};
        }
    }
    return checked(edit, Texts::tr("%1 is made by code the canvas can't change").arg("self.play()"));
}

Edit Editor::setAnimation(int index, int which, const QString &kind) const {
    const Animation &animation = m_scene.steps[index].animations[which];
    if (animation.kind == "animate" || animation.kind == "MoveAlongPath" || animation.kind.isEmpty())
        return refuse(Texts::tr("This one is a change to %1, not an effect to swap").arg(animation.target));
    // Of the rest only what any of them understands stays.
    QStringList rest;
    for (int i = 1; i < animation.node.children.size(); ++i)
        if (const Node &argument = animation.node.children[i]; argument.keyword == "run_time" || argument.keyword == "rate_func")
            rest << argumentList({&argument});
    // A fade takes any number of objects, the others one, however it is made.
    const bool fade = animation.kind == "FadeIn" || animation.kind == "FadeOut";
    QStringList all;
    for (const Node *each : animation.node.kind == Node::Call ? animation.node.positional() : QList<const Node *>()) {
        const QString what = s.mid(each->start, each->end - each->start);
        if (what.startsWith('*'))
            return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(what));
        all << kind + '(' + (QStringList{what} + rest).join(", ") + ')';
        if (!fade)
            break;
    }
    if (all.isEmpty())
        return refuse(Texts::tr("%1 is made by code the canvas can't change").arg("self.play()"));
    Edit edit;
    edit.pieces = {{animation.node.start, animation.node.end - animation.node.start, all.join(", ")}};
    return checked(edit, Texts::tr("%1 is made by code the canvas can't change").arg(animation.target));
}

Edit Editor::takeAway(const QStringList &names, double time) const {
    int after = insertionStep({}, time);
    QStringList leaving;
    for (const QString &name : names) {
        after = std::max(after, insertionStep(name, time));
        leaving << "FadeOut(" + name + ')';
    }
    return checked(insertAfter(after, {"self.play(" + leaving.join(", ") + ')'}), Texts::tr("%1 is made by code the canvas can't change").arg(names.join(", ")));
}

int Editor::timedBeside(int step, int direction) const {
    for (int i = step + direction; i >= 0 && i < m_scene.steps.size(); i += direction)
        if (m_scene.steps[i].timed())
            return i;
    return -1;
}

// What stands right before a timed step and makes what it plays goes along
// with it, or else all that stands there.
int Editor::blockStart(int step, bool all) const {
    const Step &timed = m_scene.steps[step];
    while (step > 0 && !m_scene.steps[step - 1].timed()) {
        const Step &line = m_scene.steps[step - 1];
        if (!all && (line.name.isEmpty() || !uses(timed, line.name)))
            break;
        --step;
    }
    return step;
}

QStringList Editor::broughtIn(const Step &step) const {
    static const QStringList entrances{"Create", "Write", "DrawBorderThenFill", "FadeIn", "GrowFromCenter", "GrowArrow", "SpinInFromNothing"};
    const World before = m_scene.at(step.begin);
    QStringList there;
    for (const Animation &animation : step.animations)
        if (entrances.contains(animation.kind) && before.objects.contains(animation.target) && !before.shown.contains(animation.target))
            there << animation.target;
    return there;
}

Edit Editor::removeStep(int index) const {
    const Step &step = m_scene.steps[index];
    const int from = lineStart(step.start), to = std::min(int(s.size()), lineEnd(step.end) + 1);
    Edit edit;
    const QStringList there = broughtIn(step);
    edit.pieces = {{from, to - from, !there.isEmpty() ? m_scene.indent + "self.add(" + there.join(", ") + ")\n"
                                     : m_scene.steps.size() == 1 ? m_scene.indent + "pass\n" : QString()}};
    edit.time = step.begin;
    return edit;
}

Edit Editor::moveStep(int index, int direction) const {
    const int other = timedBeside(index, direction);
    if (other < 0)
        return refuse(direction < 0 ? Texts::tr("This is already the first step") : Texts::tr("This is already the last step"));
    const int first = std::min(index, other), second = std::max(index, other);
    const int aEnd = lineEnd(m_scene.steps[first].end), bEnd = lineEnd(m_scene.steps[second].end);
    // What the first brings in, the second can't do anything with before.
    const Step &later = m_scene.steps[second];
    for (const QString &name : broughtIn(m_scene.steps[first]))
        if (uses(later, name))
            return refuse(Texts::tr("It can't go there: one of the two needs what the other makes"));
    // Each with what it needs; or the earlier one alone, as the later may need
    // what was made for it, too.
    Edit edit;
    for (const auto &[from, to] : {qMakePair(blockStart(first, false), blockStart(second, false)), qMakePair(first, blockStart(second, true)),
                                   qMakePair(blockStart(first, true), blockStart(second, true))}) {
        const int a = lineStart(m_scene.steps[from].start), b = lineStart(m_scene.steps[to].start);
        edit = {};
        edit.pieces = {{a, bEnd - a, s.mid(b, bEnd - b) + s.mid(aEnd, b - aEnd) + s.mid(a, aEnd - a)}};
        edit = checked(edit, Texts::tr("It can't go there: one of the two needs what the other makes"));
        if (edit.error.isEmpty())
            break;
    }
    return edit;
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
    // An easing for a whole play() would be the other's too.
    const Node *one = previous.node.argument("rate_func"), *two = step.node.argument("rate_func");
    const auto bends = [](const Step &each) {
        return std::any_of(each.animations.begin(), each.animations.end(), [](const Animation &animation) {
            const Node *easing = animation.node.argument("rate_func");
            return easing && easing->kind == Node::Lambda;
        });
    };
    if ((one || two) && (pace(before) != pace(index) || bends(previous) || bends(step)))
        return refuse(Texts::tr("The two don't move at the same pace"));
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
