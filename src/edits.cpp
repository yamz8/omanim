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

Edit Editor::refuse(const QString &why) const {
    Edit edit;
    edit.error = why;
    return edit;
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
    if (kind == "MathTypst")
        base = "equation";
    QString name = base;
    // Free in the whole file, so it never hides one of the user's own names.
    for (int i = 2; mentions(0, int(s.size()), name); ++i)
        name = base + QString::number(i);

    static const QHash<QString, QString> made{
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
    else
        line += made.value(kind) + ").move_to(" + pointText(at) + ')';
    const QString how = kind == "Text" || kind == "MathTypst" ? "Write" : kind == "Dot" ? "FadeIn" : "Create";
    Edit edit = insertAfter(insertionStep({}, time), {line, "self.play(" + how + '(' + name + "))"});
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
        if (site.step->kind != Step::Play || std::abs(site.step->finish() - time) > instant)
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
    return insertAfter(insertionStep(name, time), {"self.play(" + name + ".animate." + method + '(' + value + "))"});
}

Edit Editor::place(const QString &name, QPointF to, double time, bool animate) const {
    if (animate)
        return animated(name, "move_to", pointText(to), time);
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
    const QString kind = root->children[0].text;
    if (!last && (kind == "Line" || kind == "Arrow")) {
        // A line is where its ends are.
        const World world = m_scene.at(time);
        const QPointF by = to - world.objects.value(name).center();
        auto end = [&](const char *key) -> std::optional<QPointF> {
            const Node *node = constructorArgument(*root, key);
            if (!node || node->kind != Node::List || node->children.size() < 2)
                return {};
            QPointF at;
            for (int i = 0; i < 2; ++i) {
                const Node &part = node->children[i];
                const bool minus = part.kind == Node::Unary && part.text == "-";
                const Node &plain = minus ? part.children[0] : part;
                if (plain.kind != Node::Number)
                    return {};
                (i ? at.ry() : at.rx()) = minus ? -plain.number : plain.number;
            }
            return at;
        };
        const auto start = end("start"), finish = end("end");
        if (start && finish) {
            const Node *a = constructorArgument(*root, "start"), *b = constructorArgument(*root, "end");
            edit.pieces = {{a->start, a->end - a->start, pointText(*start + by)}, {b->start, b->end - b->start, pointText(*finish + by)}};
            return edit;
        }
    }
    if (call && call->children[0].text == "move_to" && call->positional().size() == 1 && call->children.size() == 2) {
        const Node *old = call->positional()[0];
        edit.pieces = {{old->start, old->end - old->start, pointText(to)}};
    } else {
        edit.pieces = {{(last ? last : &all[0])->chain->end, 0, ".move_to(" + pointText(to) + ')'}};
    }
    return edit;
}

Edit Editor::resize(const QString &name, double factor, double time, bool animate) const {
    const QList<Site> all = sites(name, time);
    const Node *root = all.isEmpty() ? nullptr : chainRoot(*all[0].chain);
    if (!root)
        return refuse(Texts::tr("%1 is made by code the canvas can't change").arg(name));
    if (animate) {
        double whole = factor;
        for (const Site &site : all)
            if (site.step->kind == Step::Play && std::abs(site.step->finish() - time) <= instant)
                if (const Node *call = lastCall(site.chain, "scale"); call && call->positional().size() == 1 && call->positional()[0]->kind == Node::Number)
                    whole *= call->positional()[0]->number;
        return animated(name, "scale", number(whole), time);
    }
    static const QHash<QString, QStringList> sizes{
        {"Circle", {"radius"}},   {"Dot", {"radius"}},          {"Square", {"side_length"}}, {"Rectangle", {"width", "height"}},
        {"Triangle", {"radius"}}, {"Star", {"outer_radius"}},   {"Text", {"font_size"}},     {"MathTypst", {"font_size"}},
        {"Ellipse", {"width", "height"}},
    };
    Edit edit;
    const QStringList keys = sizes.value(root->children[0].text);
    for (const QString &key : keys) {
        const Node *node = constructorArgument(*root, key);
        if (!node || node->kind != Node::Number)
            continue;
        const double value = key == "font_size" ? std::max(1.0, std::round(node->number * factor)) : std::max(0.02, node->number * factor);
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
            if (each.step->kind == Step::Play && std::abs(each.step->finish() - time) <= instant)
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

Edit Editor::removeObject(const QString &name) const {
    Edit edit;
    auto removeLines = [&](const Step &step) {
        const int from = lineStart(step.start), to = std::min(int(s.size()), lineEnd(step.end) + 1);
        edit.pieces << Edit::Piece{from, to - from, {}};
    };
    int kept = 0;
    for (const Step &step : m_scene.steps) {
        if (!mentions(step.start, step.end, name)) {
            ++kept;
            continue;
        }
        if ((step.kind == Step::Define || step.kind == Step::Change) && step.name == name) {
            removeLines(step);
        } else if (step.kind == Step::Play || step.kind == Step::Add || step.kind == Step::Remove) {
            QList<const Node *> stay;
            bool any = false;
            for (int i = 1; i < step.node.children.size(); ++i) {
                const Node &argument = step.node.children[i];
                if (mentions(argument.start, argument.end, name))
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
    if (animation.kind == "animate" || animation.kind.isEmpty())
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
