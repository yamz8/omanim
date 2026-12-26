#include "backend.h"

#include <QDir>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>
#include <QTextBlock>
#include <QTextCursor>
#include <cmath>

#include "colors.h"
#include "equations.h"

namespace {

// Files are read whole; no scene is this long.
constexpr qint64 largest = 4 << 20;

bool readFile(const QString &path, QByteArray *bytes) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly) || file.size() > largest)
        return false;
    *bytes = file.readAll();
    return file.error() == QFileDevice::NoError;
}

} // namespace

Backend::Backend(Theme *theme, FilePicker *picker, Manim *manim, QObject *parent)
    : QObject(parent), m_picker(picker), m_manim(manim), m_theme(theme) {
    m_onDisk = Editor::starter().toUtf8();
    auto *document = new QTextDocument(this);
    document->setPlainText(Editor::starter());
    follow(document);
    connect(&Equations::instance(), &Equations::changed, this, [this] {
        // With the text half-typed, the scene on screen is an older one.
        if (!m_problem.message.isEmpty())
            return;
        // An equation of many letters takes longer to write.
        const Scene before = std::exchange(m_scene, Scene::read(m_source, m_wantedScene));
        m_time = sameMoment(before, m_time);
        emit sceneChanged();
        refreshWorld();
        emit selectionChanged();
    });

    // An editor saves in several steps; wait for the last of them.
    m_diskSettled.setSingleShot(true);
    m_diskSettled.setInterval(100);
    connect(&m_watcher, &QFileSystemWatcher::fileChanged, &m_diskSettled, qOverload<>(&QTimer::start));
    connect(&m_watcher, &QFileSystemWatcher::directoryChanged, &m_diskSettled, qOverload<>(&QTimer::start));
    connect(&m_diskSettled, &QTimer::timeout, this, &Backend::diskChanged);

    connect(picker, &FilePicker::openSelected, this, [this](const QUrl &url) { open(url.toLocalFile()); });
    connect(picker, &FilePicker::saveSelected, this, [this](const QUrl &url) {
        QString path = url.toLocalFile();
        const Saving saving = std::exchange(m_saving, Saving::Nothing);
        const QString suffix = saving == Saving::Film ? m_exportFormat : "py";
        // The dialog has asked about replacing the name it was given, not one
        // with a suffix added here.
        if (QFileInfo(path).suffix().compare(suffix, Qt::CaseInsensitive) != 0) {
            path += '.' + suffix;
            if (QFileInfo::exists(path)) {
                emit said(tr("%1 already exists").arg(QFileInfo(path).fileName()));
                emit saveDismissed();
                return;
            }
        }
        if (saving == Saving::Film)
            renderTo(path, m_exportFormat, m_exportQuality);
        else if (!write(path))
            emit saveDismissed();
    });
    connect(picker, &FilePicker::cancelled, this, [this] {
        m_saving = Saving::Nothing;
        emit saveDismissed();
    });
    connect(picker, &FilePicker::failed, this, [this](const QString &message) {
        m_saving = Saving::Nothing;
        emit said(message);
        emit saveDismissed();
    });
    connect(manim, &Manim::exported, this, [this](const QString &path) { emit said(tr("Exported %1").arg(QFileInfo(path).fileName())); });
    read();
}

QString Backend::fileName() const { return m_path.isEmpty() ? tr("Untitled") : QFileInfo(m_path).fileName(); }

void Backend::follow(QTextDocument *document) {
    m_document = document;
    // The highlighter belongs to the document and goes with it.
    new Highlighter(document, m_theme);
    connect(document, &QTextDocument::contentsChanged, this, &Backend::read);
    connect(document, &QTextDocument::undoAvailable, this, &Backend::undoChanged);
    connect(document, &QTextDocument::redoAvailable, this, &Backend::undoChanged);
}

// Moves the text into the code view's document, which is the one from then on.
void Backend::attach(QQuickTextDocument *view) {
    QTextDocument *before = m_document;
    before->disconnect(this);
    view->textDocument()->setPlainText(m_source);
    follow(view->textDocument());
    delete before;
    read();
}

// Reads the text again after any change to it, whoever made it.
void Backend::read() {
    // toPlainText() would turn the user's non-breaking spaces into spaces.
    const QString text = m_document->toRawText().replace(QChar::ParagraphSeparator, '\n');
    if (text == m_source && !m_scene.names.isEmpty())
        return;
    m_source = text;
    const QByteArray bytes = (m_crlf ? QString(text).replace('\n', "\r\n") : text).toUtf8();
    const bool dirty = bytes != m_onDisk;
    if (dirty != m_dirty) {
        m_dirty = dirty;
        emit fileChanged();
    }

    Scene scene = Scene::read(text, m_wantedScene);
    m_problem = scene.problem;
    if (m_problem.message.isEmpty() && scene.bodyStart < 0)
        m_problem = {tr("There is no Manim scene in this file"), 0};
    // Half-typed code keeps the last picture rather than blanking it.
    if (m_problem.message.isEmpty() || m_problem.line == 0) {
        const Scene before = std::exchange(m_scene, scene);
        if (m_problem.message.isEmpty())
            m_time = sameMoment(before, m_time);
    }
    if (m_selectedStep >= m_scene.steps.size())
        m_selectedStep = -1;
    m_selection.removeIf([this](const QString &name) { return !m_scene.definition(name); });
    m_time = std::min(m_time, m_scene.duration);
    m_anew = false;
    emit sceneChanged();
    refreshWorld();
    emit selectionChanged();
}

double Backend::sameMoment(const Scene &before, double time) const {
    if (before.steps.size() == m_scene.steps.size() && before.name == m_scene.name && time > 0)
        for (int i = int(before.steps.size()) - 1; i >= 0; --i)
            if (before.steps[i].timed() && std::abs(before.steps[i].finish() - time) < 1e-6)
                return m_scene.steps[i].finish();
    return std::min(time, m_scene.duration);
}

void Backend::refreshWorld() {
    m_world = m_scene.at(m_time);
    emit stageChanged();
}

void Backend::setSceneName(const QString &name) {
    if (name == m_scene.name || !m_problem.message.isEmpty())
        return;
    m_wantedScene = name;
    m_scene = Scene::read(m_source, name);
    m_selection.clear();
    m_selectedStep = -1;
    m_time = 0;
    emit sceneChanged();
    refreshWorld();
    emit selectionChanged();
}

QVariantList Backend::timeline() const {
    QVariantList list;
    for (int i = 0; i < m_scene.steps.size(); ++i) {
        const Step &step = m_scene.steps[i];
        if (!step.timed() && step.understood)
            continue;
        QVariantList animations;
        for (const Animation &animation : step.animations) {
            QString what = animation.kind;
            if (what == "animate") {
                QStringList methods;
                for (const Py::Node *call : chainCalls(animation.node))
                    if (call->children[0].text != "animate")
                        methods << call->children[0].text;
                what = methods.join(", ");
            }
            animations << QVariantMap{{"kind", animation.kind}, {"what", what}, {"target", animation.target}, {"along", animation.kind == "MoveAlongPath" && animation.node.positional().size() > 1 ? animation.node.positional()[1]->text : QString()}};
        }
        list << QVariantMap{{"step", i},
                            {"type", step.kind == Step::Play ? "play" : step.kind == Step::Wait ? "wait" : "code"},
                            {"begin", step.begin},
                            {"duration", step.duration},
                            {"line", step.line},
                            {"understood", step.understood},
                            {"animations", animations}};
    }
    return list;
}

void Backend::setTime(double time) {
    time = std::clamp(time, 0.0, m_scene.duration);
    if (time == m_time)
        return;
    m_time = time;
    m_anew = false;
    refreshWorld();
    if (!m_playing)
        emit selectionChanged();
}

void Backend::togglePlaying() {
    m_playing = !m_playing && m_scene.duration > 0;
    if (m_playing && m_time >= m_scene.duration)
        setTime(0);
    emit playingChanged();
    if (!m_playing)
        emit selectionChanged();
}

void Backend::advance(double seconds) {
    if (!m_playing)
        return;
    setTime(m_time + seconds);
    if (m_time >= m_scene.duration)
        togglePlaying();
}

void Backend::jump(int direction) {
    double to = direction < 0 ? 0 : m_scene.duration;
    for (const Step &step : m_scene.steps) {
        if (direction < 0 && step.finish() < m_time - 1e-6)
            to = std::max(to, step.finish());
        else if (direction > 0 && step.finish() > m_time + 1e-6)
            to = std::min(to, step.finish());
    }
    setTime(to);
}

void Backend::setAnimating(bool animating) {
    if (animating == m_animating)
        return;
    m_animating = animating;
    m_anew = false;
    emit animatingChanged();
    emit selectionChanged();
}

void Backend::select(const QString &name) {
    const QStringList now = name.isEmpty() ? QStringList() : QStringList{name};
    if (now == m_selection && m_selectedStep < 0)
        return;
    m_selection = now;
    m_selectedStep = -1;
    emit selectionChanged();
}

void Backend::toggle(const QString &name) {
    if (name.isEmpty())
        return;
    if (!m_selection.removeOne(name))
        m_selection << name;
    m_selectedStep = -1;
    emit selectionChanged();
}

void Backend::selectAll() {
    m_selection = m_world.shown;
    m_selectedStep = -1;
    emit selectionChanged();
}

void Backend::selectIn(QPointF from, QPointF to) {
    const QRectF box = QRectF(from, to).normalized();
    m_selection.clear();
    m_selectedStep = -1;
    for (const QString &name : std::as_const(m_world.shown)) {
        const Object object = m_world.objects.value(name);
        const QRectF each = object.bounds();
        // A grid behind everything is picked by going round it.
        const bool grid = isGrid(object.kind);
        if (grid ? box.contains(each) : each.left() <= box.right() && each.right() >= box.left() && each.top() <= box.bottom() && each.bottom() >= box.top())
            m_selection << name;
    }
    emit selectionChanged();
}

void Backend::selectStep(int step) {
    if (step >= m_scene.steps.size())
        return;
    m_selectedStep = step;
    m_selection.clear();
    emit selectionChanged();
}

void Backend::selectNext(int direction) {
    const QStringList &shown = m_world.shown;
    if (shown.isEmpty())
        return;
    const int at = int(shown.indexOf(selected()));
    select(shown[at < 0 ? (direction > 0 ? 0 : shown.size() - 1) : (at + direction + shown.size()) % shown.size()]);
}

QVariantMap Backend::properties() const {
    if (m_selectedStep >= 0) {
        const Step &step = m_scene.steps[m_selectedStep];
        QVariantMap map{{"type", step.kind == Step::Play ? "play" : step.kind == Step::Wait ? "wait" : "code"},
                        {"line", step.line},
                        {"understood", step.understood},
                        {"duration", step.duration}};
        for (const QVariant &each : timeline())
            if (each.toMap().value("step").toInt() == m_selectedStep)
                map["animations"] = each.toMap().value("animations");
        return map;
    }
    QVariantMap common{{"correcting", correcting()}, {"anew", m_anew}};
    if (const auto pair = rider()) {
        common["rider"] = pair->first;
        common["path"] = pair->second;
    }
    if (m_selection.size() > 1) {
        common.insert({{"type", "several"}, {"count", m_selection.size()}});
        return common;
    }
    const QString name = selected();
    const Step *step = m_scene.definition(name);
    if (!step || !m_world.objects.contains(name))
        return {};
    const Object object = m_world.objects.value(name);
    const Py::Node *root = chainRoot(step->node);
    static const QHash<QString, QStringList> own{
        {"Circle", {"radius"}},   {"Dot", {"radius"}},        {"Square", {"side_length"}},      {"Rectangle", {"width", "height"}},
        {"Triangle", {"radius"}}, {"Star", {"n", "outer_radius"}}, {"Text", {"text", "font_size"}}, {"MathTypst", {"math_expression", "font_size"}},
        {"Ellipse", {"width", "height"}}, {"Line", {}}, {"Arrow", {}},
        {"Axes", {"x_range", "y_range", "x_length", "y_length"}}, {"NumberPlane", {"x_range", "y_range"}}, {"plot", {"function", "x_range"}},
    };
    static const QHash<QString, double> usual{{"radius", 1}, {"side_length", 2}, {"width", 4}, {"height", 2}, {"n", 5},
                                              {"outer_radius", 1}, {"font_size", 48}, {"fill_opacity", 0}, {"stroke_width", 4}, {"x_length", 12}, {"y_length", 6}};
    static const QHash<QString, QString> ranges{{"Axesx_range", "-7, 7, 1"}, {"Axesy_range", "-4, 4, 1"},
                                                {"NumberPlanex_range", "-7.11, 7.11, 1"}, {"NumberPlaney_range", "-4, 4, 1"}};
    QStringList keys = own.value(object.kind);
    const bool words = object.kind == "Text" || object.kind == "MathTypst";
    const bool grid = isGrid(object.kind);
    if (!words && !grid && object.kind != "Dot" && object.kind != "Line" && object.kind != "Arrow" && object.kind != "plot")
        keys << "fill_opacity";
    if (!words && !grid && object.kind != "Dot")
        keys << "stroke_width";
    QVariantList fields;
    for (const QString &key : std::as_const(keys)) {
        const Py::Node *node = constructorArgument(*root, key);
        if (key == "function" || key == "x_range" || key == "y_range") {
            QString value = ranges.value(object.kind + key);
            if (node && key == "function")
                value = m_source.mid(node->children[0].start, node->children[0].end - node->children[0].start);
            else if (node)
                value = m_source.mid(node->start, node->end - node->start).remove('[').remove(']').remove('(').remove(')');
            // A graph is as wide as its axes unless it says.
            if (!node && object.kind == "plot") {
                const Object axes = m_world.objects.value(root->children[0].children[0].text);
                value = QLocale::c().toString(axes.range.x(), 'g', 6) + ", " + QLocale::c().toString(axes.range.y(), 'g', 6);
            }
            fields << QVariantMap{{"key", key}, {"value", value}, {"text", key == "function"}, {"plain", true}};
            continue;
        }
        const bool text = key == "text" || key == "math_expression";
        QString value = text ? QString() : Editor::number(key == "radius" && object.kind == "Dot" ? 0.08 : object.kind == "Arrow" ? 6 : usual.value(key));
        bool plain = true;
        if (node) {
            plain = node->kind == (text ? Py::Node::String : Py::Node::Number);
            value = !plain ? m_source.mid(node->start, node->end - node->start) : text ? node->text : Editor::number(node->number);
        }
        // An expression the user wrote is shown, and changed only in the code.
        fields << QVariantMap{{"key", key}, {"value", value}, {"text", text}, {"plain", plain}};
    }
    const QPointF at = object.center();
    QVariantMap map{{"type", "object"}, {"name", name}, {"kind", object.kind}, {"line", step->line}, {"fields", fields},
                    {"x", at.x()}, {"y", at.y()}, {"shown", m_world.shown.contains(name)},
                    {"color", object.parts.isEmpty() ? QColor() : words || object.kind == "Dot" ? object.parts[0].fill : object.parts[0].stroke}};
    map.insert(common);
    // Whether its width and height are its own to set apart.
    map["free"] = (object.kind == "Rectangle" || object.kind == "Ellipse" || object.kind == "Axes") && !m_animating && !m_source.mid(step->start, step->end - step->start).contains(".rotate(");
    if (const auto ends = editor().lineEnds(name, m_time))
        map["ends"] = QVariantList{ends->first, ends->second};
    if (const Py::Node *equation = object.kind == "MathTypst" ? constructorArgument(*root, "math_expression") : nullptr)
        map["error"] = Equations::instance().error(equation->text);
    return map;
}

bool Backend::editable() {
    if (m_problem.message.isEmpty())
        return true;
    emit said(m_problem.line > 0 ? tr("Fix line %1 first: %2").arg(m_problem.line).arg(m_problem.message) : m_problem.message);
    return false;
}

bool Backend::apply(const Edit &edit, bool follows) {
    if (!edit.error.isEmpty()) {
        emit said(edit.error);
        return false;
    }
    if (edit.pieces.isEmpty())
        return false;
    if (m_playing)
        togglePlaying();
    QList<Edit::Piece> pieces = edit.pieces;
    std::sort(pieces.begin(), pieces.end(), [](const auto &a, const auto &b) { return a.start > b.start; });
    QTextCursor cursor(m_document);
    if (follows)
        cursor.joinPreviousEditBlock();
    else
        cursor.beginEditBlock();
    for (const Edit::Piece &piece : std::as_const(pieces)) {
        cursor.setPosition(piece.start);
        cursor.setPosition(piece.start + piece.length, QTextCursor::KeepAnchor);
        cursor.insertText(piece.text);
    }
    cursor.endEditBlock();
    if (edit.time >= 0)
        setTime(edit.time);
    return true;
}

void Backend::settle(const QStringList &names) {
    for (const Step &step : m_scene.steps)
        if (step.kind == Step::Play && m_time > step.begin + 1e-6 && m_time < step.finish() - 1e-6)
            for (const Animation &animation : step.animations)
                if (names.contains(animation.target)) {
                    setTime(step.finish());
                    return;
                }
}

QStringList Backend::graphsOn(const QString &axes) const {
    QStringList graphs;
    for (const Step &step : m_scene.steps)
        if (step.kind == Step::Define)
            if (const Py::Node *root = chainRoot(step.node); root && isPlot(*root) && root->children[0].children[0].text == axes)
                graphs << step.name;
    return graphs;
}

QStringList Backend::carriers(const QStringList &names, bool moving) {
    QStringList result;
    for (const QString &name : names) {
        const Step *step = m_scene.definition(name);
        const Py::Node *root = step ? chainRoot(step->node) : nullptr;
        if (root && isPlot(*root) && !m_animating) {
            result << root->children[0].children[0].text;
            continue;
        }
        result << name;
        if (!root || !m_animating || !isGrid(root->children[0].text))
            continue;
        const QStringList graphs = graphsOn(name);
        // Each would size and turn about its own middle, and come apart.
        if (!moving && !graphs.isEmpty()) {
            emit said(tr("Axes with a graph can only be moved with Animate on"));
            return {};
        }
        for (const QString &graph : graphs)
            if (m_world.shown.contains(graph))
                result << graph;
    }
    result.removeDuplicates();
    return result;
}

void Backend::setGuides(const QVariantList &guides) {
    if (guides == m_guides)
        return;
    m_guides = guides;
    emit guidesChanged();
}

void Backend::moveTo(const QList<QPair<QString, QPointF>> &places, bool follows) {
    QList<Edit> edits;
    for (const auto &[name, to] : places)
        edits << editor().place(name, to, m_time, m_animating);
    if (!edits.isEmpty())
        apply(editor().together(edits, m_time), follows);
}

std::optional<QPair<QString, QString>> Backend::rider() const {
    auto moves = [this](const QString &name) {
        const Object object = m_world.objects.value(name);
        return m_world.objects.contains(name) && !isGrid(object.kind) && object.kind != "plot";
    };
    auto leads = [this](const QString &name) { return isPath(m_world.objects.value(name).kind); };
    if (m_selection.size() == 2) {
        // Of two that could each be the path, the larger is.
        QString a = m_selection[0], b = m_selection[1];
        const QSizeF one = m_world.objects.value(a).bounds().size(), two = m_world.objects.value(b).bounds().size();
        if (one.width() + one.height() > two.width() + two.height())
            std::swap(a, b);
        if (moves(a) && leads(b))
            return qMakePair(a, b);
        if (moves(b) && leads(a))
            return qMakePair(b, a);
    } else if (m_selection.size() == 1 && moves(selected())) {
        const QPointF at = m_world.objects.value(selected()).center();
        for (auto name = m_world.shown.crbegin(); name != m_world.shown.crend(); ++name) {
            const Object path = m_world.objects.value(*name);
            if (*name == selected() || !isPath(path.kind) || path.parts.isEmpty())
                continue;
            const QPainterPath &line = path.parts[0].path;
            if (QLineF(pointAlong(line, nearestAlong(line, at)), at).length() < 0.02)
                return qMakePair(selected(), *name);
        }
    }
    return {};
}

bool Backend::correcting() const {
    if (!m_animating || m_anew)
        return false;
    for (const Step &step : m_scene.steps)
        if (step.kind == Step::Play && std::abs(step.finish() - m_time) < 1e-6)
            for (const Animation &animation : step.animations)
                if ((animation.kind == "animate" || animation.kind == "MoveAlongPath") && m_selection.contains(animation.target))
                    return true;
    return false;
}

void Backend::startMove() {
    if (!m_animating || m_selection.isEmpty())
        return;
    m_anew = true;
    emit selectionChanged();
}

void Backend::follow() {
    if (!editable())
        return;
    settle(m_selection);
    const auto pair = rider();
    if (!pair) {
        emit said(tr("Pick an object and the shape, line or graph it should move along"));
        return;
    }
    if (apply(editor().follow(pair->first, pair->second, m_time)))
        select(pair->first);
}

void Backend::beginDrag() {
    m_dragging = false;
    m_paths.clear();
    m_along.clear();
    m_dragged.clear();
    m_still.clear();
    if (m_selection.isEmpty() || !editable())
        return;
    settle(m_selection);
    for (const QString &name : carriers(m_selection, true))
        if (m_world.objects.contains(name))
            m_dragged.insert(name, m_world.objects.value(name).bounds());
    // Something small can be put right on a curve.
    if (m_dragged.size() == 1 && m_dragged.begin()->width() <= 1 && m_dragged.begin()->height() <= 1)
        for (const QString &name : std::as_const(m_world.shown)) {
            const Object object = m_world.objects.value(name);
            if (!m_dragged.contains(name) && isPath(object.kind) && !object.parts.isEmpty())
                m_paths << qMakePair(name, object.parts[0].path);
        }
    for (const QString &name : std::as_const(m_world.shown)) {
        const Object object = m_world.objects.value(name);
        // Its own graph moves along with the axes, so it is no landmark.
        if (!m_dragged.contains(name) && !m_selection.contains(name) && object.kind != "NumberPlane" && object.kind != "plot")
            m_still.insert(name, object.bounds());
    }
}

void Backend::dragBy(QPointF delta, double reach) {
    if (m_dragged.isEmpty() || !editable())
        return;
    QRectF box;
    bool first = true;
    for (const QRectF &each : std::as_const(m_dragged)) {
        // united() drops a line's box, which has no height.
        box = first ? each : QRectF(QPointF(std::min(box.left(), each.left()), std::min(box.top(), each.top())),
                                    QPointF(std::max(box.right(), each.right()), std::max(box.bottom(), each.bottom())));
        first = false;
    }
    box.translate(delta);
    QVariantList guides;
    m_along.clear();
    double closest = reach;
    QPointF onto;
    for (const auto &[name, path] : std::as_const(m_paths)) {
        const QPointF at = pointAlong(path, nearestAlong(path, box.center()));
        const double away = QLineF(at, box.center()).length();
        if (away < closest) {
            closest = away;
            onto = at - box.center();
            m_along = name;
        }
    }
    // The nearest of the lines that an edge or the middle could rest on.
    auto snap = [&](bool across) {
        const double low = across ? box.left() : box.top(), high = across ? box.right() : box.bottom(), middle = (low + high) / 2;
        const double edge = (across ? frameWidth : frameHeight) / 2 - 0.5;
        double best = reach, by = 0, line = 0;
        auto consider = [&](double mine, double target) {
            if (std::abs(target - mine) < best) {
                best = std::abs(target - mine);
                by = target - mine;
                line = target;
            }
        };
        consider(middle, 0);
        consider(low, -edge);
        consider(high, edge);
        for (const QRectF &other : std::as_const(m_still)) {
            const double a = across ? other.left() : other.top(), c = across ? other.right() : other.bottom();
            consider(middle, (a + c) / 2);
            for (const double mine : {low, high})
                for (const double target : {a, c})
                    consider(mine, target);
        }
        if (best < reach)
            guides << QVariantMap{{"across", across}, {"at", line}};
        return by;
    };
    if (m_along.isEmpty()) {
        const double right = snap(true), up = snap(false);
        delta += QPointF(right, up);
    } else {
        delta += onto;
    }
    setGuides(guides);
    QList<QPair<QString, QPointF>> places;
    for (auto it = m_dragged.cbegin(); it != m_dragged.cend(); ++it)
        places << qMakePair(it.key(), it->center() + delta);
    // In the order they are on screen, not the hash's, so the code is stable.
    std::sort(places.begin(), places.end(), [this](const auto &a, const auto &b) { return m_world.shown.indexOf(a.first) < m_world.shown.indexOf(b.first); });
    moveTo(places, m_dragging);
    m_dragging = true;
}

void Backend::dragCorner(double across, double up) {
    if (!m_dragged.isEmpty() && scale(across, up, m_dragging))
        m_dragging = true;
}

void Backend::dragLineEnd(bool end, QPointF to, double reach) {
    const auto ends = editor().lineEnds(selected(), m_time);
    if (!ends || !editable())
        return;
    // Level or upright with the other end.
    const QPointF other = end ? ends->first : ends->second;
    QVariantList guides;
    if (std::abs(to.x() - other.x()) < reach) {
        to.setX(other.x());
        guides << QVariantMap{{"across", true}, {"at", other.x()}};
    } else if (std::abs(to.y() - other.y()) < reach) {
        to.setY(other.y());
        guides << QVariantMap{{"across", false}, {"at", other.y()}};
    }
    setGuides(guides);
    apply(editor().setLineEnd(selected(), end, to), m_dragging);
    m_dragging = true;
}

void Backend::endDrag() {
    // Taken from one place on a curve to another, it goes along the curve.
    if (m_dragging && m_animating && !m_along.isEmpty() && m_dragged.size() == 1)
        apply(editor().bend(m_dragged.begin().key(), m_along, m_time), true);
    m_dragging = false;
    m_paths.clear();
    m_along.clear();
    m_dragged.clear();
    m_still.clear();
    setGuides({});
}

void Backend::align(const QString &where) {
    if (m_selection.size() < 2 || !editable())
        return;
    settle(m_selection);
    QList<QPair<QString, QRectF>> boxes;
    double left = 1e9, right = -1e9, low = 1e9, high = -1e9;
    for (const QString &name : carriers(m_selection, true)) {
        const QRectF box = m_world.objects.value(name).bounds();
        boxes << qMakePair(name, box);
        left = std::min(left, box.left());
        right = std::max(right, box.right());
        low = std::min(low, box.top());
        high = std::max(high, box.bottom());
    }
    QList<QPair<QString, QPointF>> places;
    for (const auto &[name, box] : std::as_const(boxes)) {
        QPointF to = box.center();
        if (where == "left")
            to.setX(left + box.width() / 2);
        else if (where == "center")
            to.setX((left + right) / 2);
        else if (where == "right")
            to.setX(right - box.width() / 2);
        else if (where == "bottom")
            to.setY(low + box.height() / 2);
        else if (where == "middle")
            to.setY((low + high) / 2);
        else
            to.setY(high - box.height() / 2);
        places << qMakePair(name, to);
    }
    moveTo(places, false);
}

void Backend::spread(bool across) {
    if (m_selection.size() < 3 || !editable())
        return;
    settle(m_selection);
    QList<QPair<QString, QRectF>> boxes;
    double taken = 0;
    for (const QString &name : carriers(m_selection, true)) {
        const QRectF box = m_world.objects.value(name).bounds();
        boxes << qMakePair(name, box);
        taken += across ? box.width() : box.height();
    }
    if (boxes.size() < 3)
        return;
    std::sort(boxes.begin(), boxes.end(), [across](const auto &a, const auto &b) {
        return across ? a.second.center().x() < b.second.center().x() : a.second.center().y() < b.second.center().y();
    });
    const QRectF first = boxes.first().second, last = boxes.last().second;
    const double whole = across ? last.right() - first.left() : last.bottom() - first.top();
    const double gap = (whole - taken) / double(boxes.size() - 1);
    double at = across ? first.left() : first.top();
    QList<QPair<QString, QPointF>> places;
    for (const auto &[name, box] : std::as_const(boxes)) {
        const double size = across ? box.width() : box.height();
        places << qMakePair(name, across ? QPointF(at + size / 2, box.center().y()) : QPointF(box.center().x(), at + size / 2));
        at += size + gap;
    }
    moveTo(places, false);
}

void Backend::addGraph() {
    if (!editable())
        return;
    QString axes;
    for (const QString &name : m_world.shown + m_selection)
        if (isGrid(m_world.objects.value(name).kind))
            axes = name;
    const Edit edit = editor().addGraph(axes, m_time);
    if (apply(edit))
        select(edit.name);
}

void Backend::addObject(const QString &kind, QPointF at) {
    if (!editable())
        return;
    const Edit edit = editor().addObject(kind, at, m_time);
    if (apply(edit))
        select(edit.name);
}

void Backend::addInSpace(const QString &kind) {
    static const QHash<QString, QSizeF> sizes{{"Text", {3, 1}}, {"MathTypst", {4, 1}}, {"Dot", {0.6, 0.6}}, {"Line", {2.4, 0.6}},
                                              {"Arrow", {2.4, 0.6}}, {"Rectangle", {3.4, 1.9}}};
    const QSizeF size = sizes.value(kind, {2.4, 2.4});
    QList<QRectF> taken;
    QList<QPolygonF> lines;
    for (const QString &name : std::as_const(m_world.shown)) {
        const Object object = m_world.objects.value(name);
        // A plane fills the frame, and is there to be drawn on.
        if (object.kind == "NumberPlane")
            continue;
        const bool open = isGrid(object.kind) || object.kind == "plot" || object.kind == "Line" || object.kind == "Arrow";
        if (!open)
            taken << object.bounds();
        else
            for (const Part &part : object.parts)
                lines << part.path.toSubpathPolygons();
    }
    auto clear = [&](const QRectF &box) {
        if (std::any_of(taken.begin(), taken.end(), [&](const QRectF &each) { return each.intersects(box); }))
            return false;
        for (const QPolygonF &line : std::as_const(lines))
            for (int i = 1; i < line.size(); ++i) {
                const double length = QLineF(line[i - 1], line[i]).length();
                for (double at = 0; at <= length; at += 0.2)
                    if (box.contains(QLineF(line[i - 1], line[i]).pointAt(length > 0 ? at / length : 0)))
                        return false;
            }
        return true;
    };
    // Nearest to the middle first, above before below and right before left.
    QPointF best;
    double nearest = 1e9;
    for (double y = 3; y >= -3; y -= 0.5)
        for (double x = 6; x >= -6; x -= 0.5) {
            const QPointF at(x, y);
            const QRectF box(at - QPointF(size.width() / 2, size.height() / 2), size);
            if (std::hypot(x, y) < nearest && std::abs(x) + size.width() / 2 < frameWidth / 2 && std::abs(y) + size.height() / 2 < frameHeight / 2 && clear(box)) {
                nearest = std::hypot(x, y);
                best = at;
            }
        }
    addObject(kind, best);
}

void Backend::duplicate() {
    if (m_selection.isEmpty() || !editable())
        return;
    settle(m_selection);
    // In the order they are on screen: axes come before the graphs on them.
    QStringList names, made;
    for (const QString &name : std::as_const(m_world.shown))
        if (m_selection.contains(name))
            names << name;
    if (names.isEmpty())
        return;
    if (apply(editor().duplicate(names, m_time, &made))) {
        m_selection = made;
        emit selectionChanged();
    }
}

void Backend::addWait() {
    if (editable())
        apply(editor().addWait(m_time));
}

void Backend::nudge(double x, double y) {
    const bool more = m_nudged == m_document->revision() && m_nudgedNames == m_selection && m_nudgedAt == m_time;
    beginDrag();
    m_dragging = more;
    dragBy({x, y}, 0);
    endDrag();
    m_nudged = m_document->revision();
    m_nudgedNames = m_selection;
    m_nudgedAt = m_time;
}

bool Backend::scale(double across, double up, bool follows) {
    if (m_selection.isEmpty() || !editable())
        return false;
    settle(m_selection);
    QList<Edit> edits;
    for (const QString &name : carriers(m_selection, false))
        edits << editor().resize(name, across, up, m_time, m_animating);
    return !edits.isEmpty() && apply(editor().together(edits, m_time), follows);
}

void Backend::resize(double factor) { scale(factor, factor, false); }

void Backend::turn(double degrees) {
    if (m_selection.isEmpty() || !editable())
        return;
    settle(m_selection);
    QList<Edit> edits;
    for (const QString &name : carriers(m_selection, false))
        edits << editor().turn(name, degrees, m_time, m_animating);
    if (!edits.isEmpty())
        apply(editor().together(edits, m_time));
}

void Backend::paint(const QString &color) {
    if (m_selection.isEmpty() || !editable())
        return;
    settle(m_selection);
    QList<Edit> edits;
    for (const QString &name : std::as_const(m_selection))
        edits << editor().paint(name, color, m_time, m_animating);
    apply(editor().together(edits, m_time));
}

// Whether the scene still reads as well with this change in it.
bool Backend::takesFunction(const Edit &edit) const {
    const Scene after = Scene::read(edit.applied(m_source), m_scene.name);
    return after.problem.message.isEmpty() && after.steps.size() == m_scene.steps.size() && after.understoodSteps() >= m_scene.understoodSteps();
}

bool Backend::setProperty(const QString &key, const QString &value) {
    if (m_selection.size() != 1 || !editable())
        return false;
    const QString name = selected();
    if (key == "x" || key == "y") {
        bool ok = false;
        double number = QLocale().toDouble(value, &ok);
        if (!ok)
            number = value.toDouble(&ok);
        if (!ok || !std::isfinite(number) || std::abs(number) > 1000) {
            emit said(tr("%1 isn't a place").arg(value));
            return false;
        }
        const QPointF at = m_world.objects.value(name).center();
        beginDrag();
        dragBy(key == "x" ? QPointF(number - at.x(), 0) : QPointF(0, number - at.y()), 0);
        endDrag();
        return true;
    }
    QString code;
    if (key == "function") {
        // As it is written on paper, too: x^2, sin(x), pi.
        static const QRegularExpression bare("(?<![\\w.])(sin|cos|tan|arcsin|arccos|arctan|sinh|cosh|tanh|exp|log2|log10|log|sqrt|floor|ceil|pi)\\b");
        const Py::Node *old = constructorArgument(*chainRoot(m_scene.definition(name)->node), "function");
        code = "lambda " + (old && old->kind == Py::Node::Lambda ? old->text : QString("x")) + ": "
            + QString(value).replace('^', "**").replace(bare, "np.\\1").trimmed();
        Edit edit = editor().setArgument(name, key, code);
        const Py::Node function = Py::expression(code, 0, int(code.size()));
        const Py::Node *root = chainRoot(m_scene.definition(name)->node);
        if (function.kind == Py::Node::Lambda && old && isPlot(*root)) {
            const Object axes = m_world.objects.value(root->children[0].children[0].text);
            auto rangeOf = [&](const Py::Node &of) {
                const auto over = stretchOf(of, axes);
                return over ? '[' + QString::number(over->x()) + ", " + QString::number(over->y()) + ']' : QString();
            };
            // Drawn only where it has values: log(x) from just above 0. A range
            // chosen so for the last function goes with it; any other stays.
            const Py::Node *given = constructorArgument(*root, "x_range");
            const bool chosen = given && m_source.mid(given->start, given->end - given->start) == rangeOf(*old);
            const QString range = chosen || !takesFunction(edit) ? rangeOf(function) : QString();
            if (!range.isEmpty() && given)
                edit.pieces << editor().setArgument(name, "x_range", range).pieces;
            else if (!range.isEmpty())
                edit = editor().setArgument(name, key, code + ", x_range=" + range);
        }
        if (function.kind != Py::Node::Lambda || !takesFunction(edit)) {
            emit said(tr("%1 isn't a function of x the canvas can draw").arg(value));
            return false;
        }
        return apply(edit);
    }
    if (key == "x_range" || key == "y_range") {
        code = '[' + value.trimmed() + ']';
        const Py::Node list = Py::expression(code, 0, int(code.size()));
        const Edit edit = editor().setArgument(name, key, code);
        if (list.kind != Py::Node::List || list.children.size() < 2 || list.children.size() > 3 || !takesFunction(edit)) {
            emit said(tr("A range is from, to and step, such as -5, 5, 1"));
            return false;
        }
        return apply(edit);
    }
    if (key == "text" || key == "math_expression") {
        if (value.trimmed().isEmpty()) {
            emit said(tr("It can't be empty. Press Delete on the canvas to remove it."));
            return false;
        }
        code = Py::quoted(value);
    } else {
        // Typed with the user's decimal comma or a point.
        bool ok = false;
        double number = QLocale().toDouble(value, &ok);
        if (!ok)
            number = value.toDouble(&ok);
        const bool atLeastZero = key == "fill_opacity" || key == "stroke_width";
        if (!ok || number < 0 || (number == 0 && !atLeastZero)) {
            emit said(tr("%1 isn't a size").arg(value));
            return false;
        }
        if (key == "fill_opacity")
            number = std::min(1.0, number);
        if (key == "n")
            number = std::clamp(std::round(number), 5.0, 100.0);
        code = Editor::number(number);
    }
    return apply(editor().setArgument(name, key, code));
}

void Backend::bringIn(const QString &name) {
    if (editable())
        apply(editor().bringIn(name, m_time));
}

void Backend::removeSelected() {
    if (!editable())
        return;
    if (m_selectedStep >= 0) {
        const int step = m_selectedStep;
        m_selectedStep = -1;
        apply(editor().removeStep(step));
    } else if (!m_selection.isEmpty()) {
        // A graph can't be without its axes.
        QStringList names = m_selection;
        for (const QString &name : std::as_const(m_selection))
            names << graphsOn(name);
        names.removeDuplicates();
        apply(editor().removeObjects(names));
    }
}

void Backend::setStepDuration(int step, double seconds, bool follows) {
    if (editable() && step >= 0 && step < m_scene.steps.size() && m_scene.steps[step].timed())
        apply(editor().setDuration(step, seconds), follows);
}

void Backend::setStepAnimation(int step, int animation, const QString &kind) {
    if (editable() && step >= 0 && step < m_scene.steps.size() && animation >= 0 && animation < m_scene.steps[step].animations.size())
        apply(editor().setAnimation(step, animation, kind));
}

int Backend::stepHere() const {
    if (m_selectedStep >= 0)
        return m_selectedStep;
    for (int i = 0; i < m_scene.steps.size(); ++i)
        if (const Step &step = m_scene.steps[i]; step.kind == Step::Play && m_time > step.begin + 1e-6 && m_time < step.finish() + 1e-6)
            return i;
    return -1;
}

void Backend::moveStep(int direction) {
    if (!editable())
        return;
    const int here = stepHere();
    if (here < 0 || !m_scene.steps[here].timed())
        return;
    m_selectedStep = here;
    // It is found again by its place among the timed ones.
    int place = 0;
    for (int i = 0; i < m_selectedStep; ++i)
        place += m_scene.steps[i].timed();
    if (!apply(editor().moveStep(m_selectedStep, direction)))
        return;
    place += direction;
    for (int i = 0; i < m_scene.steps.size(); ++i)
        if (m_scene.steps[i].timed() && place-- == 0) {
            selectStep(i);
            setTime(m_scene.steps[i].begin);
            return;
        }
}

void Backend::joinPrevious() {
    if (!editable())
        return;
    const int here = stepHere();
    if (here < 0) {
        emit said(tr("There is no animation at the playhead"));
        return;
    }
    const bool picked = m_selectedStep >= 0;
    const Edit edit = editor().joinPrevious(here);
    if (!apply(edit))
        return;
    // On the end of the two, now one.
    for (int i = 0; i < m_scene.steps.size(); ++i)
        if (const Step step = m_scene.steps[i]; step.kind == Step::Play && std::abs(step.begin - edit.time) < 1e-6) {
            if (picked)
                selectStep(i);
            setTime(step.finish());
            return;
        }
}

void Backend::undo() { m_document->undo(); }
void Backend::redo() { m_document->redo(); }

void Backend::renderTo(const QString &output, const QString &format, const QString &quality) {
    int plays = 0;
    for (const Step &step : m_scene.steps)
        plays += step.timed();
    Manim::Job job;
    job.source = m_source;
    job.scene = m_scene.name;
    job.folder = m_path.isEmpty() ? QString() : QFileInfo(m_path).absolutePath();
    job.format = format;
    job.quality = quality;
    job.output = output;
    job.animations = plays;
    m_manim->render(job);
}

void Backend::preview() {
    if (!m_manim->running() && editable())
        renderTo({}, "mp4", "l");
}

void Backend::exportDialog(const QString &format, const QString &quality) {
    if (m_manim->running() || !editable())
        return;
    m_saving = Saving::Film;
    m_exportFormat = format;
    m_exportQuality = quality;
    QString folder = QStandardPaths::writableLocation(QStandardPaths::MoviesLocation);
    if (!QDir(folder).exists())
        folder = QDir::homePath();
    m_picker->save(folder + '/' + m_scene.name + '.' + format, tr("Export"));
}

void Backend::setText(const QString &text) {
    m_wantedScene.clear();
    m_selection.clear();
    m_selectedStep = -1;
    m_time = 0;
    m_document->setPlainText(text);
    read();
    emit undoChanged();
}

void Backend::load(const QString &path, const QByteArray &bytes) {
    m_path = path;
    m_onDisk = bytes;
    m_conflict = false;
    QString text = QString::fromUtf8(bytes);
    m_crlf = text.contains("\r\n");
    setText(text.replace("\r\n", "\n"));
    watch();
    emit fileChanged();
}

void Backend::open(const QString &path) {
    const QString absolute = QFileInfo(path).absoluteFilePath();
    QByteArray bytes;
    if (!QFileInfo(absolute).isFile() || !readFile(absolute, &bytes)) {
        emit said(tr("Can't open %1").arg(QFileInfo(path).fileName()));
        return;
    }
    // Saving it again would write other bytes than it had.
    if (QString::fromUtf8(bytes).toUtf8() != bytes) {
        emit said(tr("%1 isn't UTF-8 text").arg(QFileInfo(path).fileName()));
        return;
    }
    load(absolute, bytes);
}

void Backend::openDialog() { m_picker->openScene(m_path.isEmpty() ? QDir::homePath() : QFileInfo(m_path).absolutePath()); }

void Backend::newFile() {
    m_path.clear();
    m_onDisk = Editor::starter().toUtf8();
    m_conflict = false;
    m_crlf = false;
    setText(Editor::starter());
    watch();
    emit fileChanged();
}

void Backend::save() {
    if (m_path.isEmpty())
        saveAs();
    else if (m_conflict)
        emit said(tr("The file changed on disk. Pick a version first."));
    else
        write(m_path);
}

void Backend::saveAs() {
    m_saving = Saving::Scene;
    m_picker->save(m_path.isEmpty() ? QDir::homePath() + "/scene.py" : m_path, tr("Save scene"));
}

bool Backend::write(const QString &path) {
    // Through a link, to the file it stands for.
    const QString target = QFileInfo(path).exists() ? QFileInfo(path).canonicalFilePath() : path;
    // The disk may have changed a moment ago, before the watcher said so.
    QByteArray now;
    if (path == m_path && readFile(target, &now) && now != m_onDisk) {
        diskChanged();
        return false;
    }
    const QByteArray bytes = (m_crlf ? QString(m_source).replace('\n', "\r\n") : m_source).toUtf8();
    QSaveFile file(target);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        emit said(tr("Can't write to %1").arg(QFileInfo(path).fileName()));
        return false;
    }
    m_path = path;
    m_onDisk = bytes;
    m_dirty = false;
    m_conflict = false;
    watch();
    emit fileChanged();
    emit saved();
    return true;
}

void Backend::watch() {
    const QStringList before = m_watcher.files() + m_watcher.directories();
    if (!before.isEmpty())
        m_watcher.removePaths(before);
    // The folder too: most editors save by putting a new file in its place.
    if (!m_path.isEmpty())
        m_watcher.addPaths({m_path, QFileInfo(m_path).absolutePath()});
}

void Backend::diskChanged() {
    if (m_path.isEmpty())
        return;
    if (!m_watcher.files().contains(m_path) && QFileInfo::exists(m_path))
        m_watcher.addPath(m_path);
    QByteArray bytes;
    if (!readFile(m_path, &bytes) || bytes == m_onDisk)
        return;
    if (m_dirty) {
        m_conflict = true;
        emit fileChanged();
        return;
    }
    reload();
}

// Takes the disk's version, as a change that can be undone.
void Backend::reload() {
    QByteArray bytes;
    if (!readFile(m_path, &bytes)) {
        emit said(tr("Can't open %1").arg(fileName()));
        return;
    }
    m_onDisk = bytes;
    m_conflict = false;
    QString text = QString::fromUtf8(bytes);
    m_crlf = text.contains("\r\n");
    QTextCursor cursor(m_document);
    cursor.beginEditBlock();
    cursor.select(QTextCursor::Document);
    cursor.insertText(text.replace("\r\n", "\n"));
    cursor.endEditBlock();
    m_dirty = false;
    emit fileChanged();
}

// Keeps what is here; the next save replaces what is on disk.
void Backend::keepMine() {
    QByteArray bytes;
    if (readFile(m_path, &bytes))
        m_onDisk = bytes;
    m_conflict = false;
    emit fileChanged();
}

int Backend::lineOf(int position) const { return m_document->findBlock(std::clamp(position, 0, m_document->characterCount() - 1)).blockNumber() + 1; }

int Backend::positionOfLine(int line) const {
    return m_document->findBlockByNumber(std::clamp(line, 1, m_document->blockCount()) - 1).position();
}

int Backend::newline(int start, int end) {
    QTextCursor cursor(m_document);
    cursor.setPosition(start);
    const QString line = cursor.block().text().left(cursor.positionInBlock());
    static const QRegularExpression space("^[ \t]*");
    QString text = '\n' + space.match(line).captured();
    if (line.trimmed().endsWith(':'))
        text += "    ";
    cursor.setPosition(end, QTextCursor::KeepAnchor);
    cursor.insertText(text);
    return cursor.position();
}

int Backend::indent(int start, int end, bool out) {
    QTextCursor cursor(m_document);
    if (!out && start == end) {
        cursor.setPosition(start);
        cursor.insertText(QString(4 - cursor.positionInBlock() % 4, ' '));
        return cursor.position();
    }
    const int first = m_document->findBlock(start).blockNumber();
    const QTextBlock lastBlock = m_document->findBlock(end);
    // A selection that ends where a line begins leaves that line alone.
    const int last = end > start && lastBlock.position() == end ? lastBlock.blockNumber() - 1 : lastBlock.blockNumber();
    cursor.beginEditBlock();
    for (int i = first; i <= last; ++i) {
        const QTextBlock block = m_document->findBlockByNumber(i);
        cursor.setPosition(block.position());
        if (!out) {
            cursor.insertText("    ");
            continue;
        }
        int spaces = 0;
        while (spaces < 4 && spaces < block.text().size() && block.text()[spaces] == ' ')
            ++spaces;
        cursor.setPosition(block.position() + spaces, QTextCursor::KeepAnchor);
        cursor.removeSelectedText();
    }
    cursor.endEditBlock();
    return -1;
}
