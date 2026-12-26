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
        m_scene = Scene::read(m_source, m_wantedScene);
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
    if (m_problem.message.isEmpty() || m_problem.line == 0)
        m_scene = scene;
    if (m_selectedStep >= m_scene.steps.size())
        m_selectedStep = -1;
    if (!m_selected.isEmpty() && !m_scene.definition(m_selected))
        m_selected.clear();
    m_time = std::min(m_time, m_scene.duration);
    emit sceneChanged();
    refreshWorld();
    emit selectionChanged();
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
    m_selected.clear();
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
            animations << QVariantMap{{"kind", animation.kind}, {"what", what}, {"target", animation.target}};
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
    emit animatingChanged();
}

void Backend::select(const QString &name) {
    if (name == m_selected && m_selectedStep < 0)
        return;
    m_selected = name;
    m_selectedStep = -1;
    emit selectionChanged();
}

void Backend::selectStep(int step) {
    if (step >= m_scene.steps.size())
        return;
    m_selectedStep = step;
    m_selected.clear();
    emit selectionChanged();
}

void Backend::selectNext(int direction) {
    const QStringList &shown = m_world.shown;
    if (shown.isEmpty())
        return;
    const int at = int(shown.indexOf(m_selected));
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
    const Step *step = m_scene.definition(m_selected);
    if (!step || !m_world.objects.contains(m_selected))
        return {};
    const Object object = m_world.objects.value(m_selected);
    const Py::Node *root = chainRoot(step->node);
    static const QHash<QString, QStringList> own{
        {"Circle", {"radius"}},   {"Dot", {"radius"}},        {"Square", {"side_length"}},      {"Rectangle", {"width", "height"}},
        {"Triangle", {"radius"}}, {"Star", {"n", "outer_radius"}}, {"Text", {"text", "font_size"}}, {"MathTypst", {"math_expression", "font_size"}},
        {"Ellipse", {"width", "height"}}, {"Line", {}}, {"Arrow", {}},
    };
    static const QHash<QString, double> usual{{"radius", 1}, {"side_length", 2}, {"width", 4}, {"height", 2}, {"n", 5},
                                              {"outer_radius", 1}, {"font_size", 48}, {"fill_opacity", 0}, {"stroke_width", 4}};
    QStringList keys = own.value(object.kind);
    const bool words = object.kind == "Text" || object.kind == "MathTypst";
    if (!words && object.kind != "Dot" && object.kind != "Line" && object.kind != "Arrow")
        keys << "fill_opacity";
    if (!words && object.kind != "Dot")
        keys << "stroke_width";
    QVariantList fields;
    for (const QString &key : std::as_const(keys)) {
        const Py::Node *node = constructorArgument(*root, key);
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
    QVariantMap map{{"type", "object"}, {"name", m_selected}, {"kind", object.kind}, {"line", step->line}, {"fields", fields},
                    {"x", at.x()}, {"y", at.y()}, {"shown", m_world.shown.contains(m_selected)},
                    {"color", object.parts.isEmpty() ? QColor() : words || object.kind == "Dot" ? object.parts[0].fill : object.parts[0].stroke}};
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
    if (m_playing)
        togglePlaying();
    QList<Edit::Piece> pieces = edit.pieces;
    std::sort(pieces.begin(), pieces.end(), [](const auto &a, const auto &b) { return a.start > b.start; });
    // The playhead first: reading the new text clamps it to the new end.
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

void Backend::settle(const QString &name) {
    for (const Step &step : m_scene.steps)
        if (step.kind == Step::Play && m_time > step.begin + 1e-6 && m_time < step.finish() - 1e-6)
            for (const Animation &animation : step.animations)
                if (animation.target == name) {
                    setTime(step.finish());
                    return;
                }
}

void Backend::addObject(const QString &kind, QPointF at) {
    if (!editable())
        return;
    const Edit edit = editor().addObject(kind, at, m_time);
    if (apply(edit))
        select(edit.name);
}

void Backend::addWait() {
    if (editable())
        apply(editor().addWait(m_time));
}

void Backend::place(const QString &name, QPointF to, bool follows) {
    if (!editable() || name.isEmpty())
        return;
    if (!follows)
        settle(name);
    apply(editor().place(name, to, m_time, m_animating), follows);
}

void Backend::nudge(double x, double y) {
    if (m_world.objects.contains(m_selected))
        place(m_selected, m_world.objects.value(m_selected).center() + QPointF(x, y), false);
}

void Backend::resize(double factor) {
    if (m_selected.isEmpty() || !editable())
        return;
    settle(m_selected);
    apply(editor().resize(m_selected, factor, m_time, m_animating));
}

void Backend::turn(double degrees) {
    if (m_selected.isEmpty() || !editable())
        return;
    settle(m_selected);
    apply(editor().turn(m_selected, degrees, m_time, m_animating));
}

void Backend::paint(const QString &color) {
    if (m_selected.isEmpty() || !editable())
        return;
    settle(m_selected);
    apply(editor().paint(m_selected, color, m_time, m_animating));
}

bool Backend::setProperty(const QString &key, const QString &value) {
    if (m_selected.isEmpty() || !editable())
        return false;
    QString code;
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
    return apply(editor().setArgument(m_selected, key, code));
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
    } else if (!m_selected.isEmpty()) {
        apply(editor().removeObject(m_selected));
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

void Backend::moveStep(int direction) {
    if (m_selectedStep < 0 || !editable() || !m_scene.steps[m_selectedStep].timed())
        return;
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
    if (m_selectedStep >= 0 && editable() && apply(editor().joinPrevious(m_selectedStep)))
        selectStep(-1);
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
    m_selected.clear();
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
