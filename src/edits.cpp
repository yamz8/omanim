#include "edits.h"

#include "colors.h"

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

bool looksLike(const Object &a, const Object &b) {
    return std::equal(a.parts.begin(), a.parts.end(), b.parts.begin(), b.parts.end(), [](const Part &one, const Part &two) {
        return one.stroke == two.stroke && one.fill == two.fill && std::abs(one.fillOpacity - two.fillOpacity) < 0.005 && std::abs(one.strokeOpacity - two.strokeOpacity) < 0.005 && std::abs(one.strokeWidth - two.strokeWidth) < 0.005;
    });
}

// Where an updater puts what it moves, if it is one the canvas can write.
std::optional<QPointF> aimOf(const World &world, const Node &updater) {
    const Node *body = updater.children.isEmpty() ? nullptr : &updater.children[0];
    if (!body || !body->isMethodCall() || body->children[0].text != "move_to" || body->children.size() != 2 || body->positional().size() != 1
        || body->children[0].children[0].kind != Node::Name)
        return {};
    return pointIn(world, *body->positional()[0]);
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

QString Editor::exactly(double value, double size) {
    const QString brief = number(value);
    if (value == 0 || (brief.toDouble() != 0 && std::abs(brief.toDouble() - value) * size < 5e-4))
        return brief;
    const int places = std::max(4, 4 - int(std::floor(std::log10(std::abs(value)))));
    return QString::number(value, 'f', places).remove(QRegularExpression("\\.?0+$"));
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
            if (animation.target != name || returns(step, animation))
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
    // Not for what was there before: an updater only Manim can read takes
    // something from every step after it, a new one too.
    return !after.problem.message.isEmpty() || after.brokenSteps() > m_scene.brokenSteps() ? refuse(why) : edit;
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

const Node *Editor::lastStyle(const Node &chain, const QString &method, const QString &key) {
    const Node *last = nullptr;
    for (const Node *call : chainCalls(chain))
        if (call->children[0].text == method)
            if (const Node *given = styleArgument(*call, key))
                last = given;
    return last;
}

Object Editor::outcome(const Edit &edit, const QString &name, double time) const {
    const Scene after = Scene::read(edit.applied(s), m_scene.name, m_scene.which);
    return after.at(edit.time >= 0 ? edit.time : time).objects.value(name);
}

Edit Editor::append(const QString &name, const QString &call, double time) const {
    const QList<Site> all = sites(name, time);
    for (int i = int(all.size()) - 1; i >= 0; --i)
        if (!lastCall(all[i].chain, "add_updater")) {
            Edit edit;
            edit.pieces = {{all[i].chain->end, 0, '.' + call}};
            return edit;
        }
    return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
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
            // What went there and back changed nothing.
            for (const Animation &animation : step.animations)
                if (animation.kind == "animate" && animation.target == name && !returns(step, animation))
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
    // Manim places them in the order they are drawn, so one that follows
    // another that follows would be a frame late if it is drawn first.
    const QString first = world.updaters.contains(to) ? to + ".update()" : to;
    Edit edit = insertAfter(std::max(insertionStep(name, time), insertionStep(to, time)),
                            {name + ".add_updater(lambda " + own + ": " + own + ".move_to(" + first + ".get_center() + " + pointText(object.center() - other.center()) + "))"});
    // In the middle of a pause it goes after it, so that is where to look.
    edit.time = std::max(edit.time, time);
    wait(&edit, name);
    return checked(edit, Texts::tr("%1 can't be attached to %2").arg(name, to));
}

void Editor::wait(Edit *edit, const QString &name) const {
    for (const Step &step : m_scene.steps) {
        const Node *call = step.kind == Step::Change ? lastCall(&step.node, "add_updater") : nullptr;
        QList<const Node *> left;
        if (call)
            left << call->positional();
        while (!left.isEmpty()) {
            const Node *node = left.takeFirst();
            const Node *of = node->kind == Node::Attribute && node->text.startsWith("get_") ? &node->children[0] : nullptr;
            if (of && of->kind == Node::Name && of->text == name)
                edit->pieces << Edit::Piece{of->end, 0, ".update()"};
            for (const Node &child : node->children)
                left << &child;
        }
    }
}

QString Editor::graphUnder(const QString &name, double time) const {
    const World world = m_scene.at(time);
    const QPointF at = world.objects.value(name).center();
    for (auto each = world.shown.crbegin(); each != world.shown.crend(); ++each) {
        const Object graph = world.objects.value(*each);
        if (graph.kind == "plot" && *each != name && !graph.parts.isEmpty() && isGrid(world.objects.value(graph.on).kind) && isOnAxes(*each, time)
            && distance(pointAlong(graph.parts[0].path, nearestAlong(graph.parts[0].path, at)), at) < onPath)
            return *each;
    }
    return {};
}

std::optional<Editor::Tie> Editor::tieOf(const QStringList &names, double time) const {
    if (names.size() < 2 || names.size() > 3)
        return {};
    const World world = m_scene.at(time);
    QStringList lines, others;
    for (const QString &name : names) {
        const Object object = world.objects.value(name);
        if (!world.shown.contains(name) || object.parts.isEmpty() || isGrid(object.kind) || object.kind == "plot")
            return {};
        (object.kind == "Line" && !world.updaters.contains(name) ? lines : others) << name;
    }
    const auto free = [&](const QString &name, const QString &to) { return !carriedBy(world, to).contains(name); };
    if (lines.size() == 1 && others.size() == 2 && free(lines[0], others[0]) && free(lines[0], others[1])) {
        // Each end goes to the nearer of the two.
        const QPainterPath path = world.objects.value(lines[0]).parts[0].path;
        const QPointF start = path.elementAt(0), end = path.currentPosition(), a = world.objects.value(others[0]).center(), b = world.objects.value(others[1]).center();
        if (distance(start, b) + distance(end, a) < distance(start, a) + distance(end, b))
            others.swapItemsAt(0, 1);
        return Tie{Tie::Join, lines[0], others, {}, {}};
    }
    if (lines.size() == 1 && others.size() == 1 && free(lines[0], others[0]))
        if (const QString graph = graphUnder(others[0], time); !graph.isEmpty())
            return Tie{Tie::Touch, lines[0], others, graph, {}};
    if (names.size() == 2 && lines.isEmpty())
        // The one picked last goes along, if it can.
        for (const int last : {1, 0}) {
            const QString &name = names[last], &to = names[1 - last];
            const QString graph = graphUnder(to, time), own = graphUnder(name, time);
            if (!world.updaters.contains(name) && free(name, to) && !graph.isEmpty() && !own.isEmpty() && graph != own)
                return Tie{Tie::Step, name, {to}, graph, own};
        }
    return {};
}

Edit Editor::tie(const Tie &tie, double time) const {
    const World world = m_scene.at(time);
    const QString why = Texts::tr("%1 can't be attached to %2").arg(tie.name, tie.to.join(", "));
    QStringList points;
    int after = insertionStep(tie.name, time);
    QStringList used{tie.graph, tie.own, world.objects.value(tie.graph).on, world.objects.value(tie.own).on};
    for (const QString &each : tie.to) {
        points << (world.updaters.contains(each) ? each + ".update()" : each) + ".get_center()";
        used << each;
    }
    for (const QString &each : std::as_const(used))
        if (!each.isEmpty())
            after = std::max(after, insertionStep(each, time));
    const QString m = used.contains("m") ? "it" : "m";
    const auto over = [](const QString &axes, const QString &x, const QString &graph) { return axes + ".i2gp(" + x + ", " + graph + ')'; };
    QString call;
    if (tie.kind == Tie::Join) {
        call = ".put_start_and_end_on(" + points.join(", ") + ')';
    } else {
        const Object graph = world.objects.value(tie.graph), axes = world.objects.value(graph.on);
        const QString x = graph.on + ".p2c(" + points[0] + ")[0]";
        const QPainterPath &path = graph.parts[0].path;
        const QTransform back = axes.coordinates.inverted();
        const double first = back.map(pointAlong(path, 0)).x(), last = back.map(pointAlong(path, 1)).x();
        // A hundredth of a tick to either side says which way the graph goes.
        const double aside = tie.kind == Tie::Touch ? axes.step / 100 : 0;
        const QString onto = tie.kind == Tie::Touch ? tie.graph : tie.own, on = world.objects.value(onto).on;
        // Without a value somewhere, Manim loses the object for good.
        for (int i = 0; i <= 50; ++i) {
            const QString at = over(on, QString::number(first - aside + (last - first + 2 * aside) * i / 50, 'f', 9), onto);
            if (!pointIn(world, Py::expression(at, 0, int(at.size()))))
                return refuse(why);
        }
        const QString by = exactly(aside);
        call = tie.kind == Tie::Step ? ".move_to(" + over(on, x, onto) + ')'
                                     : ".set_angle(angle_of_vector(" + over(on, x + " + " + by, onto) + " - " + over(on, x + " - " + by, onto) + ")).move_to(" + points[0] + ')';
    }
    Edit edit = insertAfter(after, {tie.name + ".add_updater(lambda " + m + ": " + m + call + ", call_updater=True)"});
    edit.time = std::max(edit.time, time);
    wait(&edit, tie.name);
    return checked(edit, why);
}

bool Editor::canTurnInto(const QString &name, const QString &other, double time) const {
    const World world = m_scene.at(time);
    const Object from = world.objects.value(name), to = world.objects.value(other);
    // Axes are many lines, which would come out of anything else one by one.
    return name != other && world.shown.contains(name) && !world.updaters.contains(name) && !carriedBy(world, other).contains(name) && !from.parts.isEmpty() && !to.parts.isEmpty() && isGrid(from.kind) == isGrid(to.kind);
}

Edit Editor::turnInto(const QString &name, const QString &other, double time) const {
    const World world = m_scene.at(time);
    const QString why = Texts::tr("%1 can't turn into %2").arg(name, other);
    if (world.updaters.contains(name))
        return refuse(Texts::tr("%1 goes where %2 goes. Detach it to move it by itself.").arg(name, attachedTo(world, name)));
    if (!canTurnInto(name, other, time))
        return refuse(why);
    // A line kept on a graph or between two objects is placed anew each frame,
    // which Manim can't do to what something is turning into.
    if (const auto tie = world.updaters.constFind(other); tie != world.updaters.constEnd())
        if (const QString how = s.mid(tie->start, tie->end - tie->start); how.contains("put_start_and_end_on") || how.contains("set_angle"))
            return refuse(why);
    const QString change = "ReplacementTransform(" + name + ", " + other + ')';
    for (int i = 0; i < m_scene.steps.size(); ++i) {
        const Step &step = m_scene.steps[i];
        if (step.kind != Step::Play || time < step.begin + instant || time > step.finish() + instant || !broughtIn(step).contains(other) || !m_scene.at(step.begin).shown.contains(name))
            continue;
        const auto its = std::find_if(step.animations.begin(), step.animations.end(), [&](const Animation &each) { return each.target == other; });
        const bool busy = std::any_of(step.animations.begin(), step.animations.end(), [&](const Animation &each) { return each.target == name; });
        // Anything more it was told was for coming in.
        if (busy || its == step.animations.end() || its->node.children.size() != 2)
            continue;
        Edit edit;
        edit.pieces = {{its->node.start, its->node.end - its->node.start, change}};
        // Brought in by a Write it may have taken longer.
        const Scene after = Scene::read(edit.applied(s), m_scene.name, m_scene.which);
        edit.time = i < after.steps.size() ? after.steps[i].finish() : step.finish();
        return checked(edit, why);
    }
    return checked(insertAfter(std::max(insertionStep(name, time), insertionStep(other, time)), {"self.play(" + change + ')'}), why);
}

std::optional<double> Editor::angle(const QString &name, double time) const {
    const World world = m_scene.at(time);
    const Object object = world.objects.value(name);
    static const QSet<QString> round{"Circle", "Dot", "Axes", "NumberPlane", "plot"};
    if (object.parts.isEmpty() || round.contains(object.kind))
        return {};
    double all = 0;
    if (object.kind == "Line" || object.kind == "Arrow") {
        const QPainterPath &path = object.parts[0].path;
        const QPointF way = path.currentPosition() - QPointF(path.elementAt(0));
        // One that follows something is turned by that.
        if (world.updaters.contains(name) || path.elementCount() != 2)
            return {};
        all = std::atan2(way.y(), way.x()) * 180 / M_PI;
    } else {
        if (!isMeasured(name, time))
            return {};
        for (const Site &site : sites(name, time))
            for (const Node *call : chainCalls(*site.chain))
                if (call->children[0].text == "rotate") {
                    const auto by = degrees(call->positional().value(0));
                    if (!by)
                        return {};
                    all += *by;
                }
        for (const Step &step : m_scene.steps)
            for (const Animation &animation : step.animations)
                if (step.begin < time - instant && animation.target == name && (animation.kind == "Rotate" || animation.kind == "Rotating") && !returns(step, animation)) {
                    const Node *given = animation.node.positional().size() > 1 ? animation.node.positional()[1] : animation.node.argument("angle");
                    const auto by = given ? degrees(given) : std::optional(animation.kind == "Rotate" ? 180.0 : 360.0);
                    if (!by)
                        return {};
                    all += *by;
                }
    }
    all = std::round(all * 100) / 100;
    all -= 360 * std::ceil((all - 180) / 360);
    return all;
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

bool Editor::isTurned(const QString &name, double time) const {
    for (const Site &site : sites(name, time))
        if (lastCall(site.chain, "rotate"))
            return true;
    for (const Step &step : m_scene.steps)
        for (const Animation &animation : step.animations)
            if (step.begin < time - instant && animation.target == name && (animation.kind == "Rotate" || animation.kind == "Rotating") && !returns(step, animation))
                return true;
    return false;
}

bool Editor::isMeasured(const QString &name, double time) const {
    static const QStringList fits{"scale_to_fit_width", "scale_to_fit_height", "set_width", "set_height", "match_width", "match_height", "become", "set"};
    for (const Site &site : sites(name, time))
        for (const Node *call : chainCalls(*site.chain))
            if (const QString &method = call->children[0].text; fits.contains(method) || (method == "scale" && (call->positional().size() != 1 || call->positional()[0]->kind != Node::Number)))
                return false;
    for (const Step &step : m_scene.steps)
        for (const Animation &animation : step.animations)
            if (step.begin < time - instant && animation.target == name && animation.kind == "Transform" && !returns(step, animation))
                return false;
    return true;
}

bool Editor::isOnAxes(const QString &graph, double time) const {
    const Step *made = m_scene.definition(graph, time);
    const Node *root = made ? chainRoot(made->node) : nullptr;
    if (!root || !isPlot(*root))
        return false;
    for (const Site &site : sites(graph, time)) {
        const auto calls = chainCalls(*site.chain);
        if (site.step->kind != Step::Play && std::any_of(calls.begin(), calls.end(), [](const Node *call) { return places(call->children[0].text); }))
            return false;
    }
    // Neither has gone anywhere without the other since it was made.
    const QString axes = root->children[0].children[0].text;
    const World then = m_scene.at(made->begin), now = m_scene.at(time);
    return distance(then.objects.value(graph).center() - then.objects.value(axes).center(), now.objects.value(graph).center() - now.objects.value(axes).center()) < 0.03;
}

double Editor::scaled(const QString &name, double time, const QString &key) const {
    const int way = key == "width" || key == "x_length" ? 0 : key == "height" || key == "y_length" ? 1 : -1;
    double factor = 1;
    for (const Site &site : sites(name, time))
        for (const Node *call : chainCalls(*site.chain))
            if (call->children[0].text == "scale" && call->positional().size() == 1 && call->positional()[0]->kind == Node::Number)
                factor *= call->positional()[0]->number;
            else if (call->children[0].text == "stretch" && call->positional().size() == 2 && call->positional()[0]->kind == Node::Number && call->positional()[1]->number == way)
                factor *= call->positional()[0]->number;
    return factor > 0 ? factor : 1;
}

Edit Editor::style(const QString &name, const QString &method, const QString &key, double value, double time, bool animate) const {
    if (animate)
        return animated(name, method, key + '=' + number(value), time);
    // What set it last is what to correct.
    const QList<Site> all = sites(name, time);
    Edit edit;
    for (int i = int(all.size()) - 1; i >= 0 && edit.pieces.isEmpty(); --i)
        if (const Node *old = lastStyle(*all[i].chain, method, key))
            edit.pieces = {{old->start, old->end - old->start, number(value)}};
    if (edit.pieces.isEmpty())
        edit = setArgument(name, method == "set_fill" ? "fill_opacity" : "stroke_width", number(value), time);
    if (!edit.error.isEmpty())
        return edit;
    // Unless something else did since, such as set_opacity().
    const auto is = [&](const Object &object) {
        return !object.parts.isEmpty() && std::abs((method == "set_fill" ? object.parts[0].fillOpacity : object.parts[0].strokeWidth) - value) < 0.01;
    };
    const Object got = outcome(edit, name, time);
    if (is(got))
        return edit;
    const Edit last = append(name, method + '(' + key + '=' + number(value) + ')', time);
    if (!last.error.isEmpty())
        return last;
    const Object wanted = outcome(last, name, time);
    if (looksLike(got, wanted) && !looksLike(got, m_scene.at(time).objects.value(name)))
        return edit;
    return is(wanted) || !looksLike(wanted, m_scene.at(time).objects.value(name)) ? last : refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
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
            if (animation.target != name || animation.kind != "animate" || returns(step, animation))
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
    const Edit edit = placed(name, to, time, animate);
    // On its path it goes to the nearest place there is.
    if (!edit.error.isEmpty() || edit.pieces.isEmpty() || (ride(name, time) && edit.animation.isEmpty()))
        return edit;
    const auto there = [&](const Edit &each) { return each.error.isEmpty() && distance(outcome(each, name, time).center(), to) < 0.015; };
    if (there(edit))
        return edit;
    if (!m_scene.at(time).updaters.contains(name)) {
        // A turn after it was placed moves the middle of what isn't even.
        if (edit.animation.isEmpty())
            if (const Edit beyond = placed(name, to * 2 - outcome(edit, name, time).center(), time, animate); there(beyond))
                return beyond;
        // Or something placed it since that isn't a call to correct.
        if (const Edit last = animate ? Editor(s, m_scene, true).animated(name, "move_to", pointText(to), time) : append(name, "move_to(" + pointText(to) + ')', time); there(last))
            return last;
    }
    return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
}

Edit Editor::placed(const QString &name, QPointF to, double time, bool animate) const {
    if (const World world = m_scene.at(time); world.updaters.contains(name)) {
        const QString other = attachedTo(world, name);
        // Its place is how far from the other it is.
        const Node updater = world.updaters.value(name);
        const Node &body = updater.children[0];
        const Node *sum = body.isMethodCall() ? body.positional().value(0) : nullptr;
        // Its middle, or a corner or a side of it.
        const auto from = sum && aimOf(world, updater) && sum->kind == Node::Binary && sum->text == "+" && sum->children[1].kind == Node::List ? pointIn(world, sum->children[0]) : std::nullopt;
        if (animate || !from)
            return refuse(Texts::tr("%1 goes where %2 goes. Detach it to move it by itself.").arg(name, other));
        const Node &offset = sum->children[1];
        Edit edit;
        // A turn after it was put there moves the middle of what isn't even.
        const auto put = [&](QPointF at, const Step &step) {
            const auto there = [&](const Edit &each) { return each.error.isEmpty() && distance(outcome(each, name, step.begin).center(), at) < 0.015; };
            Edit way = settle(name, at, step.begin);
            if (there(way))
                return way;
            if (way.error.isEmpty())
                way = settle(name, at * 2 - outcome(way, name, step.begin).center(), step.begin);
            // Brought there along a path, it is put in its place after that.
            if (!there(way)) {
                way = {};
                way.pieces = {{lineStart(step.start), 0, m_scene.indent + name + ".move_to(" + pointText(at) + ")\n"}};
            }
            return way;
        };
        // Where it was put before that goes along, or it would jump there. It
        // is all that shows, too, until something plays.
        for (const Step &step : m_scene.steps)
            if (step.kind == Step::Change && step.name == name && lastCall(&step.node, "add_updater") && step.begin <= time + instant) {
                const World then = m_scene.at(step.begin);
                const auto base = pointIn(then, sum->children[0]);
                const auto aim = aimOf(then, updater), now = aimOf(world, updater);
                // Not at its place beside the other yet, nothing has played since.
                if (now && distance(world.objects.value(name).center(), *now) > 0.02)
                    edit = put(to, step);
                else if (aim && base && distance(then.objects.value(name).center(), *aim) < 0.02)
                    edit = put(*base + to - *from, step);
            }
        if (!edit.error.isEmpty())
            edit = {};
        edit.pieces << Edit::Piece{offset.start, offset.end - offset.start, pointText(to - *from)};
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

Edit Editor::withGraphs(const Edit &edit) const {
    struct Pair {
        const Step *step;
        const Node *move;
        QString graph, axes;
    };
    const auto pairs = [](const Scene &scene) {
        QList<Pair> all;
        for (const Step &step : scene.steps)
            for (const Animation &animation : step.animations) {
                const Step *made = animation.kind == "animate" ? scene.definition(animation.target, step.begin) : nullptr;
                const Node *root = made ? chainRoot(made->node) : nullptr, *move = lastCall(&animation.node, "move_to");
                if (!root || !isPlot(*root) || !move || move->positional().size() != 1)
                    continue;
                const QString axes = root->children[0].children[0].text;
                if (std::any_of(step.animations.begin(), step.animations.end(), [&](const Animation &each) { return each.kind == "animate" && each.target == axes; }))
                    all << Pair{&step, move->positional()[0], animation.target, axes};
            }
        return all;
    };
    const QList<Pair> before = pairs(m_scene);
    QString text = edit.applied(s);
    bool changed = false;
    for (int i = 0; i < before.size(); ++i) {
        const Scene now = Scene::read(text, m_scene.name, m_scene.which);
        const QList<Pair> after = pairs(now);
        if (after.size() != before.size())
            break;
        const Pair &old = before[i], &pair = after[i];
        const auto middle = [](const World &world, const QString &name) { return world.objects.value(name).center(); };
        const World a = m_scene.at(old.step->begin), b = m_scene.at(old.step->finish()), c = now.at(pair.step->begin), d = now.at(pair.step->finish());
        // Not one that went its own way, or was sent it just now.
        if (distance(middle(a, old.graph) - middle(a, old.axes), middle(b, old.graph) - middle(b, old.axes)) > 0.03)
            continue;
        const QPointF from = middle(c, pair.graph) - middle(c, pair.axes);
        if (distance(from, middle(d, pair.graph) - middle(d, pair.axes)) < 0.015
            || (distance(middle(a, old.graph), middle(c, pair.graph)) < 0.005 && distance(middle(a, old.axes), middle(c, pair.axes)) < 0.005 && distance(middle(b, old.axes), middle(d, pair.axes)) < 0.005))
            continue;
        text.replace(pair.move->start, pair.move->end - pair.move->start, pointText(middle(d, pair.axes) + from));
        changed = true;
    }
    if (!changed)
        return edit;
    Edit all = between(s, text);
    all.time = edit.time;
    all.name = edit.name;
    return all;
}

Edit Editor::withFollowers(const Edit &made) const {
    if (!made.error.isEmpty() || made.pieces.isEmpty())
        return made;
    const Edit edit = withGraphs(made);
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
        if (!is.updaters.contains(step.name) || !was.updaters.contains(step.name))
            continue;
        const auto aim = aimOf(was, was.updaters.value(step.name)), then = aimOf(is, is.updaters.value(step.name));
        // Its place before was one of its own, if it jumps from there.
        if (!aim || !then || distance(was.objects.value(step.name).center(), *aim) > 0.02)
            continue;
        const QPointF by = *then - *aim;
        const QPointF own = is.objects.value(step.name).center();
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

Edit Editor::resize(const QString &name, double across, double up, double time, bool animate, bool exact) const {
    Edit edit = resized(name, across, up, time, animate, exact);
    if (animate || !edit.error.isEmpty())
        return edit;
    const Object was = m_scene.at(time).objects.value(name);
    const double factor = std::abs(std::log(across)) > std::abs(std::log(up)) ? across : up;
    const bool sides = (was.kind == "Rectangle" || was.kind == "Ellipse" || was.kind == "Axes") && !isTurned(name, time);
    const Edit last = append(name, sides && across != up ? "stretch(" + exactly(across, 100) + ", 0).stretch(" + exactly(up, 100) + ", 1)" : "scale(" + exactly(factor, 100) + ')', time);
    if (!last.error.isEmpty())
        return edit;
    const auto alike = [](const Object &a, const Object &b) {
        const QRectF one = a.bounds(), two = b.bounds();
        // Text comes in whole sizes, and nothing smaller than one can see.
        const double by = a.kind == "Text" || a.kind == "MathTypst" ? 0.15 : 0.03;
        // The marks on axes stay as long as they are.
        const double least = a.kind == "Axes" ? 0.25 : 0.005;
        return std::abs(one.width() - two.width()) < least + by * two.width() && std::abs(one.height() - two.height()) < least + by * two.height();
    };
    const Object wanted = outcome(last, name, time);
    Object got = outcome(edit, name, time);
    // Something gave it its size since.
    const auto same = [](const Object &a, const Object &b) {
        const QRectF one = a.bounds(), two = b.bounds();
        return std::abs(one.width() - two.width()) < 0.001 + 0.01 * two.width() && std::abs(one.height() - two.height()) < 0.001 + 0.01 * two.height();
    };
    if (std::abs(factor - 1) > 0.05 && same(got, was) && same(wanted, was))
        return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
    if (!alike(got, wanted) && std::min(got.bounds().width(), got.bounds().height()) > 0.05) {
        edit = last;
        got = wanted;
    }
    // Its middle stays, which for what isn't even takes another place.
    const Node *put = nullptr;
    for (const Site &site : sites(name, time))
        for (const Node *call : chainCalls(*site.chain))
            if (places(call->children[0].text))
                put = call;
    const QPointF by = was.center() - got.center();
    if (put && put->children[0].text == "move_to" && distance(by, {}) > 0.015 && !ride(name, time) && !m_scene.at(time).updaters.contains(name)) {
        Edit both = edit;
        both.pieces << settle(name, was.center() + by, time).pieces;
        if (distance(outcome(both, name, time).center(), was.center()) < 0.015)
            return both;
    }
    return edit;
}

Edit Editor::resized(const QString &name, double across, double up, double time, bool animate, bool exact) const {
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
        // Scaled by nothing it would be gone for good.
        return animated(name, "scale", exact || number(whole) == "0" ? exactly(whole, 100) : number(whole), time);
    }
    static const QHash<QString, QStringList> sizes{
        {"Circle", {"radius"}},   {"Dot", {"radius"}},          {"Square", {"side_length"}}, {"Rectangle", {"width", "height"}},
        {"Triangle", {"radius"}}, {"Star", {"outer_radius"}},   {"Text", {"font_size"}},     {"MathTypst", {"font_size"}},
        {"Ellipse", {"width", "height"}},   {"Axes", {"x_length", "y_length"}},
    };
    const bool turned = isTurned(name, time);
    Edit edit;
    const QStringList keys = sizes.value(root->children[0].text);
    for (const QString &key : keys) {
        const Node *node = constructorArgument(*root, key);
        if (!node || node->kind != Node::Number)
            continue;
        // The smallest text still goes a whole size up or down.
        const double least = std::abs(factor - 1) > 0.05 ? node->number + (factor > 1 ? 1 : -1) : node->number;
        const double sized = std::round(node->number * factor);
        const double value = key == "font_size" ? std::max(1.0, sized == node->number ? std::round(least) : sized)
            : std::max(0.02, node->number * (turned || keys.size() < 2 ? factor : key == "width" || key == "x_length" ? across : up));
                // Two decimals are too few for a small dot.
        const QString brief = number(value);
        edit.pieces << Edit::Piece{node->start, node->end - node->start, std::abs(brief.toDouble() - value) < 0.01 * value ? brief : exactly(value, 100)};
    }
    if (!edit.pieces.isEmpty() && edit.pieces.size() == keys.size())
        return edit;
    edit.pieces.clear();
    const Node *call = plain(lastCall(all[0].chain, "scale"));
    if (call) {
        const Node *old = call->positional()[0];
        edit.pieces = {{old->start, old->end - old->start, exactly(old->number * factor, 0.01)}};
    } else {
        edit.pieces = {{all[0].chain->end, 0, ".scale(" + exactly(factor, 0.01) + ')'}};
    }
    return edit;
}

Edit Editor::stretch(const QString &name, double factor, int way, double time) const {
    const auto text = [way](double by) { return exactly(by, 100) + ", " + QString::number(way); };
    for (const Site &site : sites(name, time)) {
        if (!correctable(*site.step, time))
            continue;
        for (const Node *call : chainCalls(*site.chain))
            if (const auto given = call->positional(); call->children[0].text == "stretch" && given.size() == 2 && given[0]->kind == Node::Number && given[1]->kind == Node::Number && given[1]->number == way) {
                Edit edit;
                edit.pieces = {{given[0]->start, given[1]->end - given[0]->start, text(given[0]->number * factor)}};
                return edit;
            }
        Edit edit;
        edit.pieces = {{site.chain->end, 0, ".stretch(" + text(factor) + ')'}};
        return edit;
    }
    return animated(name, "stretch", text(factor), time);
}

Edit Editor::turn(const QString &name, double by, double time, bool animate) const {
    const Edit edit = turned(name, by, time, animate);
    if (animate || !edit.error.isEmpty())
        return steadied(edit, name, time, animate);
    const Object was = m_scene.at(time).objects.value(name);
    // Turned before it was stretched, it would come out of shape.
    const auto done = [&](const Edit &each) {
        const Object is = outcome(each, name, time);
        if (is.parts.size() != was.parts.size())
            return false;
        const QTransform around = QTransform().rotate(by);
        const double close = 0.02 + 0.01 * std::max(was.bounds().width(), was.bounds().height());
        std::optional<QPointF> off;
        for (int i = 0; i < is.parts.size(); ++i) {
            const QPainterPath from = around.map(was.parts[i].path), &to = is.parts[i].path;
            if (from.elementCount() != to.elementCount())
                return false;
            for (int j = 0; j < to.elementCount(); ++j) {
                const QPointF apart = QPointF(to.elementAt(j)) - QPointF(from.elementAt(j));
                if (!off)
                    off = apart;
                if (distance(*off, apart) > close)
                    return false;
            }
        }
        return true;
    };
    if (done(edit))
        return steadied(edit, name, time, false);
    const Edit last = append(name, "rotate(" + number(by) + " * DEGREES)", time);
    return !last.error.isEmpty() || done(last) ? steadied(last, name, time, false) : refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
}

QPointF Editor::pivot(const Object &object, double time) const {
    if (object.kind == "Triangle" || object.kind == "Star") {
        // Where it would balance.
        const QPolygonF outline = object.parts.isEmpty() ? QPolygonF() : object.parts[0].path.toFillPolygon();
        double area = 0;
        QPointF sum;
        for (int i = 0; i < outline.size(); ++i) {
            const QPointF a = outline[i], b = outline[(i + 1) % outline.size()];
            const double cross = a.x() * b.y() - b.x() * a.y();
            area += cross;
            sum += (a + b) * cross;
        }
        return std::abs(area) > 1e-9 ? sum / (3 * area) : object.center();
    }
    const Step *made = m_scene.definition(object.name, time);
    const Node *root = made ? chainRoot(made->node) : nullptr;
    if (!root || (object.kind != "Text" && object.kind != "MathTypst"))
        return object.center();
    // The middle of the words as they were written, level.
    Edit bare;
    bare.pieces = {{root->end, made->node.end - root->end, {}}};
    const Object level = outcome(bare, object.name, made->begin);
    if (level.parts.isEmpty() || level.parts.size() != object.parts.size())
        return object.center();
    const auto at = [](const Object &each, bool last) {
        const QPainterPath &path = last ? each.parts.last().path : each.parts.first().path;
        return path.isEmpty() ? QPointF() : QPointF(path.elementAt(last ? path.elementCount() / 2 : 0));
    };
    const QPointF a = at(level, false), b = at(level, true) - a, c = at(object, false), d = at(object, true) - c, middle = level.center() - a;
    const double length = QPointF::dotProduct(b, b);
    if (length < 1e-9)
        return object.center();
    const double along = QPointF::dotProduct(b, d) / length, across = (b.x() * d.y() - b.y() * d.x()) / length;
    return c + QPointF(middle.x() * along - middle.y() * across, middle.x() * across + middle.y() * along);
}

Edit Editor::steadied(const Edit &edit, const QString &name, double time, bool animate) const {
    static const QStringList uneven{"Triangle", "Star", "Text", "MathTypst"};
    const World world = m_scene.at(time);
    const Object was = world.objects.value(name);
    if (!edit.error.isEmpty() || edit.pieces.isEmpty() || !uneven.contains(was.kind) || world.updaters.contains(name) || (!animate && ride(name, time)))
        return edit;
    // Only what the step that ends here says is the turn's to change.
    const Step *step = nullptr;
    if (animate && edit.animation.isEmpty())
        for (const Site &site : sites(name, time))
            if (correctable(*site.step, time))
                step = site.step;
    const QPointF from = pivot(was, time);
    const Object got = outcome(edit, name, time);
    const QPointF off = pivot(got, time) - from;
    if (distance(off, {}) < 0.015)
        return edit;
    const auto steady = [&](const Edit &each) { return each.error.isEmpty() && distance(pivot(outcome(each, name, time), time), from) < 0.015; };
    Edit both = edit;
    const QString there = ".move_to(" + pointText(got.center() - off) + ')';
    if (!edit.animation.isEmpty()) {
        for (Edit::Piece &piece : both.pieces)
            piece.text.replace(edit.animation, edit.animation + there);
        both.animation += there;
        return steady(both) ? both : edit;
    }
    // Whatever put it there says where, a little aside.
    const Node *put = nullptr;
    const Site *last = nullptr;
    const QList<Site> all = sites(name, time);
    for (const Site &site : all)
        if (!step || site.step == step) {
            last = &site;
            for (const Node *call : chainCalls(*site.chain))
                if (places(call->children[0].text))
                    put = call;
        }
    if (put && put->children[0].text == "move_to" && put->children.size() == 2 && put->positional().size() == 1)
        if (const auto at = pointIn(world, *put->positional()[0])) {
            const Node *old = put->positional()[0];
            both.pieces << Edit::Piece{old->start, old->end - old->start, pointText(*at - off)};
            if (steady(both))
                return both;
            both = edit;
        }
    if (last) {
        both.pieces << Edit::Piece{last->chain->end, 0, there};
        if (steady(both))
            return both;
    }
    return edit;
}

Edit Editor::turned(const QString &name, double by, double time, bool animate) const {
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
    // A line is where its ends are, and keeps them to be dragged by.
    if (const auto ends = lineEnds(name, time)) {
        const Node *root = chainRoot(*all[0].chain), *a = constructorArgument(*root, "start"), *b = constructorArgument(*root, "end");
        const QPointF middle = (ends->first + ends->second) / 2;
        const QTransform around = QTransform().translate(middle.x(), middle.y()).rotate(by).translate(-middle.x(), -middle.y());
        const auto place = [](QPointF at) { return '[' + exactly(at.x(), 1) + ", " + exactly(at.y(), 1) + ", 0]"; };
        edit.pieces = {{a->start, a->end - a->start, place(around.map(ends->first))}, {b->start, b->end - b->start, place(around.map(ends->second))}};
        return edit;
    }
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
    const Edit edit = painted(name, color, time);
    const Edit last = append(name, "set_color(" + color + ')', time);
    if (!edit.error.isEmpty() || !last.error.isEmpty())
        return edit;
    // A fill or an outline colored since would keep its color.
    const Object was = m_scene.at(time).objects.value(name), wanted = outcome(last, name, time);
    if (looksLike(outcome(edit, name, time), wanted) && !looksLike(wanted, was))
        return edit;
    if (!looksLike(wanted, was))
        return last;
    // As it was: of this color already, or made another by later code.
    const QColor is = manimColor(color);
    const bool already = !is.isValid() || std::any_of(was.parts.begin(), was.parts.end(), [&](const Part &part) { return part.stroke == is || part.fill == is; });
    return already ? edit : refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
}

Edit Editor::painted(const QString &name, const QString &color, double time) const {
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

Edit Editor::removeObjects(const QStringList &names, double time) const {
    const World world = m_scene.at(time);
    // What goes where one of these goes, or went along one.
    QStringList left;
    for (auto each = world.objects.begin(); each != world.objects.end(); ++each) {
        const QStringList by = carriedBy(world, each.key());
        if (!names.contains(each.key()) && std::any_of(by.begin(), by.end(), [&](const QString &name) { return names.contains(name); }))
            left << each.key();
    }
    for (const Step &step : m_scene.steps)
        for (const Animation &animation : step.animations)
            if (const auto given = animation.node.positional(); step.begin < time - instant && animation.kind == "MoveAlongPath" && given.size() > 1 && names.contains(given[1]->text) && !names.contains(animation.target))
                left << animation.target;
    left.removeDuplicates();
    int played = 0;
    Edit edit;
    const auto touched = [&](const Node &node) {
        return std::any_of(names.begin(), names.end(), [&](const QString &name) { return this->names(node, name); });
    };
    auto removeLines = [&](const Step &step) {
        const int from = lineStart(step.start), to = std::min(int(s.size()), lineEnd(step.end) + 1);
        edit.pieces << Edit::Piece{from, to - from, {}};
    };
    int kept = 0;
    QHash<QString, int> definitions;
    for (const Step &step : m_scene.steps) {
        const auto used = std::find_if(names.begin(), names.end(), [&](const QString &name) { return uses(step, name); });
        const QString name = used == names.end() ? QString() : *used;
        const bool past = step.timed() && step.finish() <= time + instant;
        if (name.isEmpty()) {
            ++kept;
            played += past;
            continue;
        }
        // Deletion follows a name through the whole scene. A second assignment
        // means we would also erase a different object and its animations.
        if (step.kind == Step::Define && names.contains(step.name)) {
            if (definitions.contains(step.name)) {
                const int other = m_scene.definition(step.name, time) == &step ? definitions.value(step.name) : step.line;
                return refuse(Texts::tr("%1 is still used on line %2").arg(step.name).arg(other));
            }
            definitions.insert(step.name, step.line);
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
                    // What it was to turn into comes in by itself instead.
                    if (const auto given = argument.positional(); argument.isCall("ReplacementTransform") && given.size() > 1
                        && given[1]->kind == Node::Name && !names.contains(given[1]->text) && !touched(*given[1])
                        && !m_scene.at(step.begin).shown.contains(given[1]->text)) {
                        stay << "Create(" + given[1]->text + ')';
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
            played += past;
            const int open = int(s.indexOf('(', step.node.children[0].end)) + 1, close = step.node.close;
            edit.pieces << Edit::Piece{open, close - open, stay.join(", ")};
        } else {
            return refuse(Texts::tr("%1 is still used on line %2").arg(name).arg(step.line));
        }
    }
    // Python needs something in construct().
    if (kept == 0 && !edit.pieces.isEmpty())
        edit.pieces.first().text = m_scene.indent + "pass\n";
    // Those stay where they are, at the same step as now.
    QString text = edit.applied(s);
    bool changed = false;
    for (const QString &name : std::as_const(left)) {
        const Scene now = Scene::read(text, m_scene.name, m_scene.which);
        double then = 0;
        int count = 0;
        for (const Step &step : now.steps)
            if (step.timed() && ++count <= played)
                then = step.finish();
        const QPointF at = world.objects.value(name).center();
        const World after = now.at(then);
        const Object was = world.objects.value(name), is = after.objects.value(name);
        const auto shape = [](const Object &object) { return QPointF(object.bounds().width(), object.bounds().height()); };
        const bool turned = was.kind == "Line" && !was.parts.isEmpty() && distance(shape(was), shape(is)) > 0.01;
        if (!after.objects.contains(name) || (distance(is.center(), at) < 0.015 && !turned))
            continue;
        const QPainterPath path = turned ? was.parts[0].path : QPainterPath();
        const Edit stay = turned ? Editor(text, now).append(name, "put_start_and_end_on(" + pointText(path.elementAt(0)) + ", " + pointText(path.currentPosition()) + ')', then)
                                 : Editor(text, now).place(name, at, then, false);
        if (!stay.error.isEmpty() || stay.pieces.isEmpty())
            continue;
        text = stay.applied(text);
        changed = true;
    }
    return changed ? between(s, text) : edit;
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
        const QPointF aside(0.5, -0.5);
        // A line is where its ends are, and keeps them to be dragged by.
        const auto ends = lineEnds(name, time);
        if (ends) {
            const Node *a = constructorArgument(*root, "start"), *b = constructorArgument(*root, "end");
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
                if (animation.target != name || returns(step, animation))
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
        // What turned a line without a word of how far, its ends tell.
        const bool tied = object.kind == "Line" && std::any_of(all.begin(), all.end(), [](const Site &site) { return lastCall(site.chain, "add_updater"); });
        if (tied)
            line += ".put_start_and_end_on(" + pointText(QPointF(object.parts[0].path.elementAt(0)) + aside) + ", " + pointText(object.parts[0].path.currentPosition() + aside) + ')';
        // A graph is where its axes are, unless it went off by itself.
        else if (!ends && (!isPlot(*root) || !isOnAxes(name, time)))
            line += ".move_to(" + pointText(object.center() + aside) + ')';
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

Edit::Piece Editor::given(const Animation &animation, const QString &key, const QString &value) {
    const Node *at = &animation.node;
    // name.animate or name.animate(…), under the methods.
    if (animation.kind == "animate")
        while (at->text != "animate" || at->kind != Node::Attribute) {
            if (at->kind == Node::Call && at->children[0].kind == Node::Attribute && at->children[0].text == "animate")
                break;
            at = &at->children[0];
        }
    if (at->kind != Node::Call)
        return {at->end, 0, '(' + key + '=' + value + ')'};
    if (const Node *old = at->argument(key))
        return {old->start, old->end - old->start, value};
    if (at->children.size() > 1)
        return {at->children.last().end, 0, ", " + key + '=' + value};
    return {at->close, 0, key + '=' + value};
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
        } else {
            edit.pieces << given(animation, "rate_func", easing);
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
        // What something turned into came in with that, too.
        else if (const auto given = animation.node.positional(); animation.kind == "ReplacementTransform" && given.size() > 1
                 && before.objects.contains(given[1]->text) && !before.shown.contains(given[1]->text))
            there << given[1]->text;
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
        // Nothing may come to stand above the line that makes what it names.
        static const QRegularExpression assigned("^[ \\t]*([A-Za-z_]\\w*)[ \\t]*=(?!=)", QRegularExpression::MultilineOption);
        const auto makes = [&](int from, int to, int usedFrom, int usedTo) {
            auto each = assigned.globalMatch(s.mid(from, to - from));
            while (each.hasNext())
                if (mentions(usedFrom, usedTo, each.next().captured(1)))
                    return true;
            return false;
        };
        if (makes(a, aEnd, aEnd, bEnd) || makes(aEnd, b, b, bEnd)) {
            edit = refuse(Texts::tr("It can't go there: one of the two needs what the other makes"));
            continue;
        }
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
    // Each goes on as long and with the easing it had: what a play() gives all
    // of its animations goes to each, unless both plays give the same.
    QStringList arguments;
    QList<Edit::Piece> own[2];
    const Step *plays[] = {&previous, &step};
    const auto written = [&](const Node *node) { return node ? s.mid(node->start, node->end - node->start) : QString(); };
    QStringList shared;
    for (const QString &key : {QString("run_time"), QString("rate_func")}) {
        const QString one = written(previous.node.argument(key)), two = written(step.node.argument(key));
        if (one == two) {
            if (!one.isEmpty())
                shared << key + '=' + one;
            continue;
        }
        for (int i = 0; i < 2; ++i) {
            const QString value = i ? two : one;
            if (value.isEmpty())
                continue;
            for (const Node *argument : plays[i]->node.positional()) {
                const auto found = std::find_if(plays[i]->animations.begin(), plays[i]->animations.end(), [&](const Animation &each) { return each.node.start == argument->start; });
                if (found == plays[i]->animations.end() || found->kind.isEmpty() || (found->node.kind != Node::Call && found->kind != "animate"))
                    return refuse(Texts::tr("The two don't move at the same pace"));
                const Edit::Piece piece = given(*found, key, value);
                // Two arguments that go to one place go there as one.
                const auto beside = std::find_if(own[i].begin(), own[i].end(), [&](const Edit::Piece &each) { return each.start == piece.start && !each.length && !piece.length; });
                if (beside == own[i].end())
                    own[i] << piece;
                else if (beside->text.endsWith(')'))
                    beside->text = beside->text.chopped(1) + ", " + piece.text.mid(1);
                else
                    beside->text += (piece.text.startsWith(',') ? "" : ", ") + piece.text;
            }
        }
    }
    for (int i = 0; i < 2; ++i)
        for (const Node *argument : plays[i]->node.positional()) {
            Edit inside;
            for (Edit::Piece piece : std::as_const(own[i]))
                if (piece.start >= argument->start && piece.start <= argument->end) {
                    piece.start -= argument->start;
                    inside.pieces << piece;
                }
            arguments << inside.applied(written(argument));
        }
    for (int i = 1; i < previous.node.children.size(); ++i)
        if (const Node &argument = previous.node.children[i]; !argument.keyword.isEmpty() && argument.keyword != "run_time" && argument.keyword != "rate_func")
            arguments << argumentList({&argument});
    arguments += shared;
    // The joined play stands where the second one did, after what it needs.
    Edit edit;
    const int from = lineStart(previous.start), to = std::min(int(s.size()), lineEnd(previous.end) + 1);
    edit.pieces = {{from, to - from, {}}, {step.start, step.end - step.start, "self.play(" + arguments.join(", ") + ')'}};
    edit.time = previous.begin;
    for (const Animation &one : previous.animations)
        for (const Animation &two : step.animations)
            if (one.target == two.target)
                return refuse(Texts::tr("%1 can't do two things at once").arg(one.target));
    // A graph made after its axes moved would be left where they were.
    const World was = m_scene.at(step.finish());
    const Scene after = Scene::read(edit.applied(s), m_scene.name, m_scene.which);
    const World is = after.at(edit.time + std::max(previous.duration, step.duration));
    for (auto each = was.objects.begin(); each != was.objects.end(); ++each)
        if (is.objects.contains(each.key()) && distance(is.objects.value(each.key()).center(), each->center()) > 0.03)
            return refuse(Texts::tr("It can't go there: one of the two needs what the other makes"));
    return checked(edit, Texts::tr("It can't go there: one of the two needs what the other makes"));
}
