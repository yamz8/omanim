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
#include "filepaths.h"

namespace {

// Files are read whole; no scene is this long.
constexpr qint64 largest = 4 << 20;

bool readFile(const QString &path, QByteArray *bytes) {
    QFile file(path);
    if (!QFileInfo(path).isFile() || !file.open(QIODevice::ReadOnly) || file.size() > largest)
        return false;
    *bytes = file.read(largest + 1);
    return bytes->size() <= largest && file.error() == QFileDevice::NoError;
}

bool isSide(const QString &key) { return key == "width" || key == "height" || key == "x_length" || key == "y_length"; }
bool isSize(const QString &key) { return key == "radius" || key == "outer_radius" || key == "side_length" || key == "font_size" || isSide(key); }

// What Manim makes it with when it isn't told.
double usualSize(const QString &kind, const QString &key) {
    static const QHash<QString, double> usual{{"radius", 1}, {"side_length", 2}, {"width", 4}, {"height", 2}, {"n", 5}, {"outer_radius", 1}, {"font_size", 48},
                                              {"fill_opacity", 0}, {"stroke_width", 4}, {"x_length", 12}, {"y_length", 6},
                                              {"Dotradius", 0.08}, {"Arrowstroke_width", 6}, {"Ellipsewidth", 2}, {"Ellipseheight", 1}};
    return usual.value(kind + key, usual.value(key));
}

// Never "0" for what is there, however small.
QString shown(double value) { return Editor::number(value) == "0" ? Editor::exactly(value) : Editor::number(value); }

// Where a step sets something about this object.
QList<const Py::Node *> chainsOf(const Step &step, const QString &name) {
    QList<const Py::Node *> chains;
    if (step.name == name && (step.kind == Step::Define || step.kind == Step::Change))
        chains << &step.node;
    for (const Animation &animation : step.animations)
        if (animation.kind == "animate" && animation.target == name && !returns(step, animation))
            chains << &animation.node;
    return chains;
}

// What paper says without Python's np, but for names the file has given to
// something else.
QStringList paperNames(const QString &source) {
    QStringList names{"arcsin", "arccos", "arctan", "sinh", "cosh", "tanh", "sin", "cos", "tan", "exp", "log2", "log10", "log", "ln", "sqrt", "floor", "ceil", "abs", "pi", "e"};
    names.removeIf([&](const QString &name) {
        return QRegularExpression("^[ \\t]*(?:(?:\\w+\\s*,\\s*)*" + name + "\\s*(?:,\\s*\\w+\\s*)*(?::[^=\\n]*)?=(?!=)|(?:def|class)\\s+" + name
                                      + "\\b|for\\b[^\\n]*\\b" + name + "\\b[^\\n]*\\bin\\b|(?:from|import)\\b[^\\n]*\\b" + name + "\\b)",
                                  QRegularExpression::MultilineOption).match(source).hasMatch();
    });
    // The one is written as the other.
    if (!names.contains("log"))
        names.removeAll("ln");
    return names;
}

// Python's spelling of a function, without what only Python needs…
QString onPaper(QString code, const QStringList &names) {
    if (names.contains("ln"))
        code.replace(QRegularExpression("\\bnp\\.log\\b"), "ln");
    return code.remove(QRegularExpression("\\bnp\\.(?=(?:" + names.join('|') + ")\\b)")).replace("**", "^");
}

// Where the bracket that opens at `from` closes, or -1.
qsizetype closing(const QString &text, qsizetype from) {
    int depth = 0;
    for (qsizetype i = from; i < text.size(); ++i)
        if ((depth += text[i] == '(' ? 1 : text[i] == ')' ? -1 : 0) == 0)
            return i;
    return -1;
}

// |x| is abs(x): a bar closes the one before it when it follows a value, and
// else opens. Left as they are when they don't pair up.
QString barless(const QString &text, const QString &functions) {
    static const QRegularExpression called("(?<![A-Za-z_.])(?:" + functions + ")\\s*$"), value("[\\w)]\\s*$");
    QString out;
    QStringList open;
    for (const QChar c : text) {
        if (c != '|') {
            out += c;
        } else if (!called.match(out).hasMatch() && value.match(out).hasMatch() && !open.isEmpty()) {
            out += open.takeLast();
        } else if (called.match(out).hasMatch()) {
            out += "(abs(";
            open << "))";
        } else {
            // |2|x|-3| could be either: what is between has no sign to tell.
            static const QRegularExpression between("\\)\\v?\\s*[\\w.]+\\s*$");
            if (out.contains("abs(") && between.match(out).hasMatch() && open.isEmpty())
                return text;
            // Close to what it multiplies, or apart from it.
            if (value.match(out).hasMatch())
                out += '\v';
            out += "abs(";
            open << ")";
        }
    }
    return open.isEmpty() ? out : text;
}

// Where the factor that starts at `from` ends, or -1: 2, x^2, sin(x), (x + 1).
qsizetype factorEnd(const QString &text, qsizetype from) {
    static const QRegularExpression head("\\s*[-+]?\\s*(?:(?:\\d+\\.?\\d*|\\.\\d+)(?:e[-+]?\\d+)?|[A-Za-z_][\\w.]*(\\()?|(\\())"), power("\\s*\\^");
    const auto match = head.match(text, from, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
    if (!match.hasMatch())
        return -1;
    qsizetype end = match.capturedEnd();
    if (text[end - 1] == '(') {
        end = closing(text, end - 1) + 1;
        if (end == 0)
            return -1;
    }
    const auto raised = power.match(text, end, QRegularExpression::NormalMatch, QRegularExpression::AnchorAtOffsetMatchOption);
    return raised.hasMatch() ? factorEnd(text, raised.capturedEnd()) : end;
}

// …and back: 2 sin(x), 3x^2 and (x + 1)(x - 1) say what they multiply. What is
// written together belongs together: 1/2x is one over 2x, 1/2 x half of x.
QString inPython(QString text, const QStringList &names) {
    static const QString functions = "arcsin|arccos|arctan|sinh|cosh|tanh|sin|cos|tan|exp|log2|log10|log|sqrt|floor|ceil|abs";
    static const QString plain = "((?:\\d+\\.?\\d*|\\.\\d+|pi\\b|x\\b)(?:\\s*(?:pi|x)\\b)*(?:\\s*\\^\\s*\\d+)?)(?=\\s*(?:$|[-+*/)]))";
    static const QRegularExpression powered("(?<![A-Za-z_.])(" + functions + ")\\s*\\^\\s*(\\d+)\\s*(?=\\()"), poweredBare("(?<![A-Za-z_.])(" + functions + ")\\s*\\^\\s*(\\d+)\\s+" + plain);
    static const QRegularExpression unopened("(?<![A-Za-z_.])(" + functions + ")\\s+" + plain);
    static const QRegularExpression afterNumber("(?<![\\w.])(\\d+\\.?\\d*|\\.\\d+)\\s*(?=[A-Za-df-z_(]|e(?!\\d|[-+]\\d))");
    static const QRegularExpression afterBracket("(\\))\\s*(?=[\\w(])"), afterName("(?<![\\w.])(x|pi|e)\\s*(?=\\()"), betweenNames("(?<![\\w.])(x|pi|e)\\s+(?=[A-Za-z_])");
    static const QRegularExpression natural("(?<![A-Za-z_.])ln\\b");
    text.replace(QChar(0x00D7), '*').replace(QChar(0x00B7), '*').replace(QChar(0x2212), '-').replace("**", "^");
    // Somebody's own pi isn't the one meant by the letter.
    text.replace(QChar(0x03C0), names.contains("pi") ? "\vpi\v" : "\vnp.pi\v");
    if (names.contains("ln"))
        text.replace(natural, "log");
    text.remove(QRegularExpression("\\bnp\\.(?=(?:" + names.join('|') + ")\\b)"));
    text = barless(text, functions);
    text.replace(poweredBare, "\\1(\\3)^\\2").replace(unopened, "\\1(\\2)");
    // sin^2(x) is all of it squared.
    for (auto match = powered.match(text); match.hasMatch(); match = powered.match(text)) {
        const qsizetype close = closing(text, match.capturedEnd());
        if (close < 0)
            break;
        text.insert(close + 1, '^' + match.captured(2));
        text.replace(match.capturedStart(), match.capturedLength(), match.captured(1));
    }
    const QChar together(1);
    for (const QRegularExpression *each : {&afterNumber, &afterName, &betweenNames, &afterBracket}) {
        QString out;
        qsizetype done = 0;
        for (auto all = each->globalMatch(text); all.hasNext();) {
            const auto match = all.next();
            out += text.mid(done, match.capturedEnd(1) - done);
            out += match.captured(0).contains(' ') ? QChar('*') : together;
            done = match.capturedEnd();
        }
        text = out + text.mid(done);
    }
    for (qsizetype i = 0; i < text.size(); ++i) {
        if (text[i] != '/')
            continue;
        qsizetype from = i + 1, end = factorEnd(text, from);
        const qsizetype one = end;
        while (end >= 0 && end < text.size() && text[end] == together)
            end = factorEnd(text, end + 1);
        while (from < text.size() && text[from].isSpace())
            ++from;
        if (end > one)
            text.insert(end, ')').insert(from, '(');
    }
    text.replace(together, '*');
    text.replace('^', "**").replace(QRegularExpression("(?<![\\w.])(" + names.join('|') + ")\\b"), "np.\\1");
    return text.simplified().replace("( ", "(").replace(" )", ")");
}

// Whatever the code calls it, on paper it is x, unless that is something else
// there already.
bool isRenamed(const Py::Node &lambda, const QString &body) {
    static const QRegularExpression word("^\\w+$"), x("(?<![\\w.])x\\b");
    return lambda.text != "x" && word.match(lambda.text).hasMatch() && !x.match(body).hasMatch();
}

} // namespace

Backend::Backend(Theme *theme, FilePicker *picker, Manim *manim, QObject *parent)
    : QObject(parent), m_picker(picker), m_manim(manim), m_theme(theme) {
    rememberDisk(Editor::starter().toUtf8());
    auto *document = new QTextDocument(this);
    document->setPlainText(Editor::starter());
    follow(document);
    connect(&Equations::instance(), &Equations::changed, this, [this] {
        // With the text half-typed, the scene on screen is an older one.
        if (!m_problem.message.isEmpty())
            return;
        // Nothing is made anew under someone who types.
        if (m_typing) {
            if (!m_draft.isEmpty())
                showDraft();
            m_late = true;
            emit stageChanged();
            return;
        }
        // An equation of many letters takes longer to write.
        const Scene before = std::exchange(m_scene, Scene::read(m_source, m_wantedScene, m_scene.which));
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
        const bool exactName = QFileInfo(path).suffix().compare(suffix, Qt::CaseInsensitive) == 0;
        if (!exactName) {
            path += '.' + suffix;
            if (QFileInfo::exists(path)) {
                emit said(tr("%1 already exists").arg(QFileInfo(path).fileName()));
                emit saveDismissed();
                return;
            }
        }
        if (saving == Saving::Film)
            renderTo(path, m_exportFormat, m_exportQuality);
        else if (!write(path, saving == Saving::Scene && exactName))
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
    const bool dirty = text != m_savedSource;
    if (dirty != m_dirty) {
        m_dirty = dirty;
        emit fileChanged();
    }

    const int at = m_scene.which;
    Scene scene = Scene::read(text, m_wantedScene, at);
    // A scene given another name is still the one being worked on, also while
    // that name is another's.
    if (at >= 0 && scene.names.size() == m_scene.names.size() && scene.names[at] != m_scene.name) {
        QStringList others = scene.names, same = m_scene.names;
        others.removeAt(at);
        same.removeAt(at);
        if (others == same) {
            m_wantedScene = scene.names[at];
            scene = Scene::read(text, m_wantedScene, at);
        }
    }
    m_problem = scene.problem;
    if (m_problem.message.isEmpty() && scene.bodyStart < 0)
        m_problem = {tr("There is no Manim scene in this file"), 0};
    // Half-typed code keeps the last picture rather than blanking it.
    if (m_problem.message.isEmpty() || m_problem.line == 0) {
        const Scene before = std::exchange(m_scene, scene);
        if (m_problem.message.isEmpty())
            m_time = sameMoment(before, m_time);
    }
    // Typed over, or undone to something else, the numbers of the steps and
    // what was remembered from here on are no longer true.
    if (!m_applying) {
        m_selectedStep = -1;
        const auto stale = [this](const auto &each) { return each.key() >= m_undoSteps; };
        m_before.removeIf(stale);
        m_after.removeIf(stale);
    }
    m_undoSteps = m_document->availableUndoSteps();
    if (m_selectedStep >= m_scene.steps.size())
        m_selectedStep = -1;
    m_selection.removeIf([this](const QString &name) { return !m_scene.definition(name); });
    m_time = std::min(m_time, m_scene.duration);
    m_anew = m_typing = m_late = false;
    emit sceneChanged();
    refreshWorld();
    emit selectionChanged();
}

double Backend::sameMoment(const Scene &before, double time) const { return sameMoment(before, m_scene, time); }

double Backend::sameMoment(const Scene &before, const Scene &after, double time) {
    if (before.steps.size() == after.steps.size() && before.name == after.name && time > 0)
        for (int i = int(before.steps.size()) - 1; i >= 0; --i)
            if (before.steps[i].timed() && std::abs(before.steps[i].finish() - time) < 1e-6)
                return after.steps[i].finish();
    return std::min(time, after.duration);
}

// More letters take longer to write: at the end of that, all of them show.
void Backend::showDraft() {
    const Scene after = Scene::read(m_draft, m_scene.name, m_scene.which);
    m_world = after.at(sameMoment(m_scene, after, m_time));
}

void Backend::refreshWorld() {
    m_draft.clear();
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
    arrive();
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

// A film of what was here before is no preview of this.
void Backend::arrive() {
    if (m_manim->previewing())
        m_manim->cancel();
    emit opened();
}

void Backend::showWork() {
    double time = m_scene.duration;
    if (m_scene.at(time).shown.isEmpty()) {
        // All of it left at the end: just before the last of it does.
        time = 0;
        for (auto step = m_scene.steps.crbegin(); step != m_scene.steps.crend() && time == 0; ++step)
            if (step->timed() && !m_scene.at(step->begin).shown.isEmpty())
                time = step->begin;
    }
    setTime(time);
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
    m_nudged = -1;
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
        // A grid or a graph behind everything is picked by going round it.
        const bool grid = isGrid(object.kind) || object.kind == "plot";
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
                        {"why", step.why},
                        {"duration", step.duration}};
        map["returns"] = std::all_of(step.animations.begin(), step.animations.end(), canReturn);
        map["pace"] = step.kind == Step::Play ? editor().pace(m_selectedStep) : QString();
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
    if (const auto two = pair()) {
        common["attaches"] = two->first;
        common["to"] = two->second;
    }
    common["attached"] = attachedTo(m_world, bound());
    if (const auto tie = editor().tieOf(m_selection, m_time)) {
        common["tie"] = tie->kind == Editor::Tie::Touch ? "touch" : tie->kind == Editor::Tie::Step ? "step" : "join";
        common["tied"] = tie->name;
        common["ties"] = tie->kind == Editor::Tie::Touch ? QStringList{tie->graph} : tie->to;
    }
    if (m_selection.size() == 2 && editor().canTurnInto(m_selection[0], m_selection[1], m_time)) {
        common["turns"] = m_selection[0];
        common["into"] = m_selection[1];
    }
    if (m_selection.size() > 1) {
        common.insert({{"type", "several"}, {"count", m_selection.size()}});
        return common;
    }
    const QString name = selected();
    const Step *step = m_scene.definition(name, m_time);
    if (!step || !chainRoot(step->node) || !m_world.objects.contains(name))
        return {};
    const Object object = m_world.objects.value(name);
    const Py::Node *root = chainRoot(step->node);
    static const QHash<QString, QStringList> own{
        {"Circle", {"radius"}},   {"Dot", {"radius"}},        {"Square", {"side_length"}},      {"Rectangle", {"width", "height"}},
        {"Triangle", {"radius"}}, {"Star", {"n", "outer_radius"}}, {"Text", {"text", "font_size"}}, {"MathTypst", {"math_expression", "font_size"}},
        {"Ellipse", {"width", "height"}}, {"Line", {}}, {"Arrow", {}}, {"Vector", {}},
        // An arc's own angle would share its name with how far it is turned.
        {"Polygon", {}}, {"Arc", {"radius", "start_angle"}},
        {"Axes", {"x_range", "y_range", "x_length", "y_length"}}, {"NumberPlane", {"x_range", "y_range"}}, {"plot", {"function", "x_range"}},
    };
    static const QHash<QString, QString> ranges{{"Axesx_range", "-7, 7, 1"}, {"Axesy_range", "-4, 4, 1"},
                                                {"NumberPlanex_range", "-7.11, 7.11, 1"}, {"NumberPlaney_range", "-4, 4, 1"}};
    QStringList keys = own.value(object.kind);
    const bool words = object.kind == "Text" || object.kind == "MathTypst";
    const bool grid = isGrid(object.kind);
    if (!words && !grid && object.kind != "Dot" && object.kind != "Line" && object.kind != "Arrow" && object.kind != "Vector" && object.kind != "plot")
        keys << "fill_opacity";
    if (!words && !grid && object.kind != "Dot")
        keys << "stroke_width";
    QVariantList fields;
    for (const QString &key : std::as_const(keys)) {
        const Py::Node *node = constructorArgument(*root, key);
        if (key == "function" || key == "x_range" || key == "y_range") {
            QString value = ranges.value(object.kind + key);
            if (node && key == "function" && node->kind == Py::Node::Lambda) {
                value = m_source.mid(node->children[0].start, node->children[0].end - node->children[0].start);
                if (isRenamed(*node, value))
                    value.replace(QRegularExpression("(?<![\\w.])" + QRegularExpression::escape(node->text) + "\\b"), "x");
                value = onPaper(value, paperNames(m_source));
            } else if (node) {
                value = m_source.mid(node->start, node->end - node->start);
                if (node->kind == Py::Node::List)
                    value = onPaper(value.mid(1, value.size() - 2).trimmed(), paperNames(m_source));
            }
            // A graph is as wide as its axes unless it says.
            if (!node && object.kind == "plot") {
                const Object axes = m_world.objects.value(root->children[0].children[0].text);
                value = QString::number(std::round(axes.range.x() * 100) / 100) + ", " + QString::number(std::round(axes.range.y() * 100) / 100);
            }
            fields << QVariantMap{{"key", key}, {"value", value}, {"text", key == "function"}, {"plain", true}};
            continue;
        }
        const bool text = key == "text" || key == "math_expression";
        QString value = text ? QString() : Editor::number(usualSize(object.kind, key));
        bool plain = true;
        if (node) {
            plain = node->kind == (text ? Py::Node::String : Py::Node::Number);
            value = !plain ? m_source.mid(node->start, node->end - node->start) : text ? node->text : shown(node->number);
        }
        // As it is by now, not as it was made.
        if (plain && isSize(key)) {
            value = shown((node ? node->number : usualSize(object.kind, key)) * editor().scaled(name, m_time, key));
            // Turned, its width is no longer how wide it is, and axes are more
            // than their lines: these can't change alone from here on.
            plain = editor().isMeasured(name, m_time) && (!m_animating || !isSide(key) || (object.kind != "Axes" && !editor().isTurned(name, m_time)));
        }
        if (plain && (key == "fill_opacity" || key == "stroke_width"))
            for (const Step &each : m_scene.steps)
                if (!each.timed() || each.finish() <= m_time + 1e-6)
                    for (const Py::Node *chain : chainsOf(each, name))
                        if (const Py::Node *set = Editor::lastStyle(*chain, key == "fill_opacity" ? "set_fill" : "set_stroke", key == "fill_opacity" ? "opacity" : "width"); set && set->kind == Py::Node::Number)
                            value = shown(set->number);
        // An expression the user wrote is shown, and changed only in the code.
        fields << QVariantMap{{"key", key}, {"value", value}, {"text", text}, {"plain", plain}};
    }
    if (const auto angle = editor().angle(name, m_time))
        fields << QVariantMap{{"key", "angle"}, {"value", shown(*angle)}, {"text", false}, {"plain", true}};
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

void Backend::hold(int step) {
    m_held = QTextCursor(m_document);
    m_held.setPosition(step >= 0 && step < m_scene.steps.size() ? m_scene.steps[step].start : 0);
}

int Backend::held() const {
    for (int i = 0; i < m_scene.steps.size(); ++i)
        if (m_scene.steps[i].start == m_held.position())
            return i;
    return -1;
}

bool Backend::apply(const Edit &edit, bool follows) {
    if (m_drafting) {
        if (!edit.error.isEmpty() || edit.pieces.isEmpty())
            return false;
        m_draft = edit.applied(m_source);
        showDraft();
        return true;
    }
    if (!edit.error.isEmpty()) {
        emit said(edit.error);
        return false;
    }
    if (edit.pieces.isEmpty())
        return false;
    if (m_playing)
        togglePlaying();
    const int undoSteps = m_document->availableUndoSteps();
    if (!follows) {
        const auto stale = [undoSteps](const auto &each) { return each.key() >= undoSteps; };
        m_before.removeIf(stale);
        m_after.removeIf(stale);
        m_before.insert(undoSteps, here());
    }
    // The step picked stays picked, whatever is written before it.
    QTextCursor picked(m_document);
    if (m_selectedStep >= 0)
        picked.setPosition(m_scene.steps[m_selectedStep].start);
    m_applying = true;
    QTextCursor cursor(m_document);
    if (follows)
        cursor.joinPreviousEditBlock();
    else
        cursor.beginEditBlock();
    for (const Edit::Piece &piece : edit.ordered()) {
        cursor.setPosition(piece.start);
        cursor.setPosition(piece.start + piece.length, QTextCursor::KeepAnchor);
        cursor.insertText(piece.text);
    }
    cursor.endEditBlock();
    // Or what is typed next to it would be undone along with it.
    m_document->setModified(false);
    m_applying = false;
    if (m_selectedStep >= 0) {
        const auto same = std::find_if(m_scene.steps.begin(), m_scene.steps.end(), [&](const Step &step) { return step.start == picked.position() && step.timed(); });
        selectStep(same == m_scene.steps.end() ? -1 : int(same - m_scene.steps.begin()));
    }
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
        const Step *step = m_scene.definition(name, m_time);
        const Py::Node *root = step ? chainRoot(step->node) : nullptr;
        if (root && isPlot(*root) && !m_animating && editor().isOnAxes(name, m_time)) {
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
    // What is attached goes along by itself.
    if (moving)
        result.removeIf([this, all = result](const QString &name) {
            const QStringList by = carriedBy(m_world, name);
            return std::any_of(by.begin(), by.end(), [&](const QString &each) { return all.contains(each); });
        });
    return result;
}

void Backend::setGuides(const QVariantList &guides) {
    if (guides == m_guides)
        return;
    m_guides = guides;
    emit guidesChanged();
}

bool Backend::moveTo(const QList<QPair<QString, QPointF>> &places, bool follows) {
    QList<Edit> edits;
    for (const auto &[name, to] : places)
        edits << editor().place(name, to, m_time, m_animating);
    return !edits.isEmpty() && apply(editor().withFollowers(editor().together(edits, m_time)), follows);
}

std::optional<QPair<QString, QString>> Backend::pair() const {
    if (m_selection.size() != 2)
        return {};
    const auto words = [this](const QString &name) { return m_world.objects.value(name).kind == "Text" || m_world.objects.value(name).kind == "MathTypst"; };
    const auto held = [this](const QString &name) {
        const QString kind = m_world.objects.value(name).kind;
        return !isGrid(kind) && kind != "plot" && !kind.isEmpty() && !m_world.updaters.contains(name);
    };
    // A label goes with what it names; else the one picked last goes along.
    QString a = m_selection[1], b = m_selection[0];
    if ((words(b) && !words(a)) || !held(a))
        std::swap(a, b);
    if (!held(a) || !m_world.shown.contains(a) || !m_world.shown.contains(b) || carriedBy(m_world, b).contains(a))
        return {};
    return qMakePair(a, b);
}

void Backend::attach() {
    if (!editable())
        return;
    settle(m_selection);
    if (const auto two = pair())
        apply(editor().attach(two->first, two->second, m_time)) ? emit said(tr("%1 goes where %2 goes from here on").arg(two->first, two->second)) : void();
    else if (!bound().isEmpty())
        detach();
    else
        emit said(tr("Pick two objects to attach one to the other"));
}

void Backend::detach() {
    const QString name = bound();
    if (!name.isEmpty() && editable() && apply(editor().detach(name, m_time)))
        emit said(tr("%1 is on its own from here on").arg(name));
}

void Backend::tie() {
    if (!editable())
        return;
    settle(m_selection);
    auto tie = editor().tieOf(m_selection, m_time);
    // A line and a graph mean the one point that is on it.
    if (!tie && m_selection.size() == 2) {
        QStringList dots;
        const int graph = m_world.objects.value(m_selection[0]).kind == "plot" ? 0 : 1;
        for (const QString &name : std::as_const(m_world.shown))
            if (m_world.objects.value(name).kind == "Dot" && editor().graphUnder(name, m_time) == m_selection[graph])
                dots << name;
        if (dots.size() == 1)
            tie = editor().tieOf({m_selection[1 - graph], dots[0]}, m_time);
    }
    if (!tie)
        emit said(tr("Pick a line and a point on a graph, points on two graphs, or a line and two objects"));
    else if (apply(editor().tie(*tie, m_time)))
        emit said(tr("%1 goes where %2 goes from here on").arg(tie->name, tie->to.join(", ")));
}

void Backend::turnInto() {
    if (!editable())
        return;
    settle(m_selection);
    if (m_selection.size() != 2) {
        emit said(tr("Pick two objects: the first turns into the second"));
        return;
    }
    const QString other = m_selection[1];
    if (apply(editor().turnInto(m_selection[0], other, m_time)))
        select(other);
}

QString Backend::bound() const {
    if (m_selection.size() == 1 && m_world.updaters.contains(selected()))
        return selected();
    for (int i = 0; i < 2 && m_selection.size() == 2; ++i)
        if (attachedTo(m_world, m_selection[i]) == m_selection[1 - i])
            return m_selection[i];
    return {};
}

std::optional<QPair<QString, QString>> Backend::rider() const {
    auto moves = [this](const QString &name) {
        const Object object = m_world.objects.value(name);
        return !m_world.updaters.contains(name) && m_world.objects.contains(name) && !isGrid(object.kind) && object.kind != "plot";
    };
    auto leads = [this](const QString &name) { return isPath(m_world.objects.value(name).kind); };
    if (m_selection.size() == 2) {
        // Of two that could each be the path, the larger is.
        QString a = m_selection[0], b = m_selection[1];
        const QSizeF one = m_world.objects.value(a).bounds().size(), two = m_world.objects.value(b).bounds().size();
        if (one.width() + one.height() > two.width() + two.height())
            std::swap(a, b);
        if (moves(a) && leads(b) && !carriedBy(m_world, b).contains(a))
            return qMakePair(a, b);
        if (moves(b) && leads(a) && !carriedBy(m_world, a).contains(b))
            return qMakePair(b, a);
    } else if (m_selection.size() == 1 && moves(selected())) {
        const QPointF at = m_world.objects.value(selected()).center();
        for (auto name = m_world.shown.crbegin(); name != m_world.shown.crend(); ++name) {
            const Object path = m_world.objects.value(*name);
            if (*name == selected() || !isPath(path.kind) || path.parts.isEmpty() || carriedBy(m_world, *name).contains(selected()))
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
    m_nudged = -1;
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
    m_landmarks.clear();
    m_along.clear();
    m_dragged.clear();
    m_still.clear();
    if (m_selection.isEmpty() || !editable())
        return;
    settle(m_selection);
    for (const QString &name : carriers(m_selection, true))
        if (m_world.objects.contains(name))
            m_dragged.insert(name, m_world.objects.value(name).bounds());
    m_rideEnd = -1;
    if (m_dragged.size() == 1 && m_animating && !m_anew)
        for (const Step &step : m_scene.steps)
            if (step.kind == Step::Play && std::abs(step.finish() - m_time) < 1e-6)
                for (const Animation &animation : step.animations)
                    if (animation.kind == "MoveAlongPath" && animation.target == m_dragged.begin().key())
                        m_rideEnd = m_time;
    // Something small can be put right on a curve.
    if (m_dragged.size() == 1 && m_dragged.begin()->width() <= 1 && m_dragged.begin()->height() <= 1)
        for (const QString &name : std::as_const(m_world.shown)) {
            const Object object = m_world.objects.value(name);
            if (!m_dragged.contains(name) && isPath(object.kind) && !object.parts.isEmpty())
                m_paths << qMakePair(name, object.parts[0].path), m_landmarks.insert(name, landmarks(m_world, object));
        }
    for (const QString &name : std::as_const(m_world.shown)) {
        const Object object = m_world.objects.value(name);
        // Its own graph moves along with the axes, so it is no landmark.
        const QStringList by = carriedBy(m_world, name);
        const bool along = std::any_of(by.begin(), by.end(), [this](const QString &each) { return m_dragged.contains(each); });
        if (!along && !m_dragged.contains(name) && !m_selection.contains(name) && object.kind != "NumberPlane" && object.kind != "plot")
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
    // Where it begins, crosses zero or turns back is where one stops.
    closest = reach;
    for (const QPointF &at : m_landmarks.value(m_along))
        if (const double away = QLineF(at, box.center()).length(); away < closest) {
            closest = away;
            onto = at - box.center();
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
    if (m_dragging && m_rideEnd >= 0) {
        m_document->undo();
        m_time = m_rideEnd;
        refreshWorld();
        m_dragging = false;
    }
    // A refused one is no change for the next to be part of.
    m_dragging |= moveTo(places, m_dragging);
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
    // Or right on a curve.
    for (const QString &name : std::as_const(m_world.shown)) {
        const Object object = m_world.objects.value(name);
        if (name == selected() || !isPath(object.kind) || object.parts.isEmpty() || object.parts[0].path.isEmpty())
            continue;
        const QPointF at = pointAlong(object.parts[0].path, nearestAlong(object.parts[0].path, to));
        if (QLineF(at, to).length() < reach) {
            to = at;
            reach = 0;
        }
    }
    if (std::abs(to.x() - other.x()) < reach) {
        to.setX(other.x());
        guides << QVariantMap{{"across", true}, {"at", other.x()}};
    } else if (std::abs(to.y() - other.y()) < reach) {
        to.setY(other.y());
        guides << QVariantMap{{"across", false}, {"at", other.y()}};
    }
    setGuides(guides);
    m_dragging |= apply(editor().withFollowers(editor().setLineEnd(selected(), end, to, m_time)), m_dragging);
}

void Backend::endDrag() {
    // Taken from one place on a curve to another, it goes along the curve.
    if (m_dragging && m_animating && !m_along.isEmpty() && m_dragged.size() == 1)
        apply(editor().bend(m_dragged.begin().key(), m_along, m_time), true);
    m_dragging = false;
    m_paths.clear();
    m_landmarks.clear();
    m_along.clear();
    m_dragged.clear();
    m_still.clear();
    setGuides({});
}

void Backend::dropDrag() {
    m_dragging ? undo() : endDrag();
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

// By hand is never quite on the middle: a dot goes on a curve close by, all
// else on the nearest tenth.
QPointF Backend::landing(const QString &kind, QPointF at) const {
    if (kind == "Dot")
        for (const QString &name : std::as_const(m_world.shown)) {
            const Object object = m_world.objects.value(name);
            if (!isPath(object.kind) || object.parts.isEmpty() || object.parts[0].path.isEmpty())
                continue;
            const QPointF near = pointAlong(object.parts[0].path, nearestAlong(object.parts[0].path, at));
            if (QLineF(near, at).length() < 0.15)
                return near;
        }
    return {std::round(at.x() * 10) / 10, std::round(at.y() * 10) / 10};
}

void Backend::addObject(const QString &kind, QPointF at) {
    if (!editable())
        return;
    const Edit edit = editor().addObject(kind, landing(kind, at), m_time);
    if (apply(edit))
        select(edit.name);
}

double Backend::typed(const QString &text) {
    QString number = text.trimmed();
    const bool percent = number.endsWith('%');
    if (percent)
        number.chop(1);
    if (number.count(',') == 1 && !number.contains('.'))
        number.replace(',', '.');
    bool ok = false;
    double value = number.toDouble(&ok);
    if (!ok)
        value = QLocale().toDouble(number, &ok);
    return ok ? percent ? value / 100 : value : qQNaN();
}

void Backend::addNear(const QString &kind, QPointF at) {
    const double room = kind == "Dot" ? 0.1 : 1;
    const bool grid = isGrid(kind);
    const bool fits = std::abs(at.x()) < 64.0 / 9 - room && std::abs(at.y()) < 4 - room;
    const auto words = [](const QString &each) { return each == "Text" || each == "MathTypst"; };
    const bool taken = std::any_of(m_world.shown.begin(), m_world.shown.end(), [&](const QString &name) {
        const Object object = m_world.objects.value(name);
        // Words on words can't be read, however long they are.
        if (words(kind) && words(object.kind))
            return object.bounds().adjusted(-1.5, -0.4, 1.5, 0.4).contains(at);
        // What is a good deal larger still shows around it.
        const QRectF box = object.bounds();
        return !isGrid(object.kind) && object.kind != "plot" && std::max(box.width(), box.height()) < (kind == "Dot" ? 0.3 : 3.6)
            && QLineF(object.center(), landing(kind, at)).length() < (kind == "Dot" ? 0.05 : 0.4);
    });
    grid || (fits && !taken) ? addObject(kind, at) : addInSpace(kind);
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
    // Where nothing is free, a little aside of what is in the middle.
    QPointF best;
    while (best.y() > -2.5 && std::any_of(m_world.shown.begin(), m_world.shown.end(), [&](const QString &name) {
        const Object object = m_world.objects.value(name);
        return object.kind != "NumberPlane" && QLineF(object.center(), best).length() < 0.3;
    }))
        best += QPointF(0.5, -0.5);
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
    const int before = m_document->revision();
    beginDrag();
    m_dragging = more;
    dragBy({x, y}, 0);
    endDrag();
    // Only on from a change that was made.
    m_nudged = m_document->revision() != before ? m_document->revision() : -1;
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
    return !edits.isEmpty() && apply(editor().withFollowers(editor().together(edits, m_time)), follows);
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
        apply(editor().withFollowers(editor().together(edits, m_time)));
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
    const Scene after = Scene::read(edit.applied(m_source), m_scene.name, m_scene.which);
    return after.problem.message.isEmpty() && after.steps.size() == m_scene.steps.size() && after.understoodSteps() >= m_scene.understoodSteps();
}

bool Backend::setProperty(const QString &key, const QString &value) {
    if (m_selection.size() != 1 || !editable())
        return false;
    const QString name = selected();
    // Only what this kind of object has.
    const QVariantList fields = properties().value("fields").toList();
    if (key != "x" && key != "y" && std::none_of(fields.begin(), fields.end(), [&](const QVariant &each) { return each.toMap().value("key") == key && each.toMap().value("plain").toBool(); }))
        return false;
    if (key == "x" || key == "y") {
        const double number = typed(value);
        if (!std::isfinite(number) || std::abs(number) > 1000) {
            emit said(tr("%1 isn't a place").arg(value));
            return false;
        }
        const QPointF at = m_world.objects.value(name).center();
        beginDrag();
        // On a graph it stays on it, at the height that is there.
        std::optional<QPointF> on;
        for (const auto &[path, line] : std::as_const(m_paths))
            if (key == "x" && !on && m_world.objects.value(path).kind == "plot" && QLineF(pointAlong(line, nearestAlong(line, at)), at).length() < 0.02)
                on = pointAcross(line, number, at);
        if (on)
            dragBy(*on - at, 1e-3);
        else
            dragBy(key == "x" ? QPointF(number - at.x(), 0) : QPointF(0, number - at.y()), 0);
        endDrag();
        return true;
    }
    QString code;
    if (key == "angle") {
        const double number = typed(QString(value).remove(QChar(0x00B0)));
        if (!std::isfinite(number) || std::abs(number) > 3600) {
            emit said(tr("%1 isn't an angle").arg(value));
            return false;
        }
        settle(m_selection);
        const auto now = editor().angle(name, m_time);
        return now && (*now == number || apply(editor().withFollowers(editor().turn(name, number - *now, m_time, m_animating))));
    }
    if (key == "function") {
        // As it is written on paper, too: x^2, 2 sin(x), pi.
        const Py::Node *old = constructorArgument(*chainRoot(m_scene.definition(name, m_time)->node), "function");
        QString of = "x";
        if (old && old->kind == Py::Node::Lambda && !isRenamed(*old, m_source.mid(old->children[0].start, old->children[0].end - old->children[0].start)))
            of = old->text;
        code = "lambda " + of + ": " + inPython(value, paperNames(m_source));
        Edit edit = editor().setArgument(name, key, code, m_time);
        const Py::Node function = Py::expression(code, 0, int(code.size()));
        const Py::Node *root = chainRoot(m_scene.definition(name, m_time)->node);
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
                edit.pieces << editor().setArgument(name, "x_range", range, m_time).pieces;
            else if (!range.isEmpty())
                edit = editor().setArgument(name, key, code + ", x_range=" + range, m_time);
        }
        if (function.kind != Py::Node::Lambda || !takesFunction(edit)) {
            emit said(tr("%1 isn't a function of x the canvas can draw").arg(value));
            return false;
        }
        return apply(editor().withFollowers(edit));
    }
    if (key == "x_range" || key == "y_range") {
        // 2pi is as good as 2 * np.pi here, too.
        QStringList parts = value.split(',');
        for (QString &part : parts)
            part = inPython(part.trimmed(), paperNames(m_source)).trimmed();
        code = '[' + parts.join(", ") + ']';
        const Py::Node list = Py::expression(code, 0, int(code.size()));
        const Edit edit = editor().setArgument(name, key, code, m_time);
        if (list.kind != Py::Node::List || list.children.size() < 2 || list.children.size() > 3 || !takesFunction(edit)) {
            emit said(tr("A range is from, to and step, such as -5, 5, 1"));
            return false;
        }
        return apply(editor().withFollowers(edit));
    }
    if (key == "text" || key == "math_expression") {
        if (value.trimmed().isEmpty()) {
            emit said(tr("It can't be empty. Press Delete on the canvas to remove it."));
            return false;
        }
        const auto fits = [this, &name] {
            // As written: the canvas may show what is being typed already.
            const QRectF box = m_scene.at(m_time).objects.value(name).bounds();
            return std::abs(box.left()) <= frameWidth / 2 && std::abs(box.right()) <= frameWidth / 2;
        };
        const bool fitted = fits();
        if (!apply(editor().withFollowers(editor().setArgument(name, key, Py::quoted(value), m_time))))
            return false;
        // Longer now, it stays in the frame, if it has room there.
        const QRectF box = m_world.objects.value(name).bounds();
        const double room = frameWidth / 2 - 0.25 - box.width() / 2;
        if (!m_drafting && !m_animating && fitted && !fits() && room > 0 && !m_world.updaters.contains(name))
            moveTo({qMakePair(name, QPointF(std::clamp(box.center().x(), -room, room), box.center().y()))}, true);
        return true;
    } else {
        // Typed with the user's decimal comma or a point.
        double number = typed(value);
        const bool atLeastZero = key == "fill_opacity" || key == "stroke_width";
        if (!std::isfinite(number) || number > 10000 || number < 0 || (number == 0 && !atLeastZero)) {
            emit said(tr("%1 isn't a size").arg(value));
            return false;
        }
        if (key == "fill_opacity")
            number = std::min(1.0, number);
        if (key == "n")
            number = std::clamp(std::round(number), 5.0, 100.0);
        // With Animate on it changes from here, not from the start.
        if (isSize(key)) {
            const Py::Node *node = constructorArgument(*chainRoot(m_scene.definition(name, m_time)->node), key);
            const QString kind = m_world.objects.value(name).kind;
            const double made = node && node->kind == Py::Node::Number ? node->number : usualSize(kind, key);
            if (m_animating) {
                settle(m_selection);
                const double factor = number / (made * editor().scaled(name, m_time, key));
                const Edit edit = isSide(key) ? editor().stretch(name, factor, key == "height", m_time) : editor().resize(name, factor, factor, m_time, true, true);
                return apply(editor().withFollowers(edit));
            }
            const double by = editor().scaled(name, m_time, key);
            return apply(editor().withFollowers(editor().setArgument(name, key, Editor::exactly(number / by, by), m_time)));
        } else if (key == "fill_opacity" || key == "stroke_width") {
            settle(m_selection);
            const bool fill = key == "fill_opacity";
            return apply(editor().style(name, fill ? "set_fill" : "set_stroke", fill ? "opacity" : "width", number, m_time, m_animating));
        }
        code = Editor::number(number);
    }
    return apply(editor().withFollowers(editor().setArgument(name, key, code, m_time)));
}

void Backend::draft(const QString &key, const QString &value) {
    if (key != "text" && key != "math_expression" && key != "function")
        return;
    // Half a word is no mistake to speak of.
    const bool quiet = blockSignals(true);
    m_drafting = m_typing = true;
    setProperty(key, value);
    m_drafting = false;
    blockSignals(quiet);
    if (!m_draft.isEmpty())
        emit stageChanged();
}

void Backend::endDraft() {
    m_typing = false;
    if (std::exchange(m_late, false))
        emit Equations::instance().changed();
    else if (!m_draft.isEmpty())
        refreshWorld();
}

void Backend::bringIn(const QString &name) {
    if (editable())
        apply(editor().bringIn(name, m_time));
}

void Backend::takeAway() {
    if (!editable())
        return;
    if (m_selection.isEmpty()) {
        emit said(tr("Pick what should go away"));
        return;
    }
    settle(m_selection);
    QStringList names;
    for (const QString &name : std::as_const(m_selection))
        if (m_world.shown.contains(name))
            names << name;
    if (!names.isEmpty() && apply(editor().takeAway(names, m_time)))
        select({});
}

void Backend::removeSelected() {
    if (!editable())
        return;
    if (m_selectedStep >= 0) {
        if (apply(editor().removeStep(m_selectedStep)))
            selectStep(-1);
    } else if (!m_selection.isEmpty()) {
        // A graph can't be without its axes.
        QStringList names = m_selection;
        for (const QString &name : std::as_const(m_selection))
            names << graphsOn(name);
        names.removeDuplicates();
        apply(editor().removeObjects(names, m_time));
    }
}

bool Backend::setStepDuration(int step, double seconds, bool follows) {
    // An hour is more than any step means to take.
    return editable() && step >= 0 && step < m_scene.steps.size() && m_scene.steps[step].timed() && std::isfinite(seconds)
        && apply(editor().setDuration(step, std::min(seconds, 3600.0)), follows);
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
    // It is found again by its place among the timed ones.
    int place = 0;
    for (int i = 0; i < here; ++i)
        place += m_scene.steps[i].timed();
    if (!apply(editor().moveStep(here, direction)))
        return;
    place += direction;
    for (int i = 0; i < m_scene.steps.size(); ++i)
        if (m_scene.steps[i].timed() && place-- == 0) {
            selectStep(i);
            setTime(m_scene.steps[i].begin);
            return;
        }
}

void Backend::dropStep(int step, int places) {
    if (!editable() || step < 0 || step >= m_scene.steps.size() || !m_scene.steps[step].timed() || places == 0)
        return;
    const int direction = places < 0 ? -1 : 1;
    int place = 0;
    for (int i = 0; i < step; ++i)
        place += m_scene.steps[i].timed();
    const auto find = [](const Scene &scene, int nth) {
        for (int i = 0; i < scene.steps.size(); ++i)
            if (scene.steps[i].timed() && nth-- == 0)
                return i;
        return -1;
    };
    // Past one at a time, and all of the way or not at all.
    QString text = m_source;
    Scene scene = m_scene;
    for (int moved = 0; moved != places; moved += direction) {
        const Edit edit = Editor(text, scene).moveStep(find(scene, place), direction);
        if (!edit.error.isEmpty()) {
            emit said(edit.error);
            return;
        }
        text = edit.applied(text);
        scene = Scene::read(text, m_scene.name, m_scene.which);
        place += direction;
    }
    selectStep(step);
    if (!apply(Editor::between(m_source, text)))
        return;
    selectStep(find(m_scene, place));
    if (m_selectedStep >= 0)
        setTime(m_scene.steps[m_selectedStep].begin);
}

void Backend::setStepPace(int step, const QString &easing) {
    if (editable() && step >= 0 && step < m_scene.steps.size() && m_scene.steps[step].kind == Step::Play)
        apply(editor().setPace(step, easing));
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

void Backend::goTo(const Place &place) {
    if (place.scene != m_scene.name && m_scene.names.contains(place.scene))
        setSceneName(place.scene);
    m_selection.clear();
    for (const QString &name : place.selection)
        if (m_scene.definition(name))
            m_selection << name;
    m_selectedStep = place.step < m_scene.steps.size() ? place.step : -1;
    m_time = std::clamp(place.time, 0.0, m_scene.duration);
    refreshWorld();
    emit selectionChanged();
}

void Backend::undo() {
    if (m_playing)
        togglePlaying();
    // One in the middle of a drag ends it.
    endDrag();
    Place now = here();
    const int from = m_document->availableUndoSteps();
    m_applying = true;
    m_document->undo();
    m_applying = false;
    m_nudged = -1;
    if (m_undoSteps == from)
        return;
    const auto place = m_before.constFind(m_undoSteps);
    // Done again, it is seen where it was done.
    if (place != m_before.constEnd() && place->scene != now.scene)
        now = *place;
    m_after.insert(from, now);
    if (place != m_before.constEnd())
        goTo(*place);
    else
        selectStep(-1);
}

void Backend::redo() {
    if (m_playing)
        togglePlaying();
    endDrag();
    const int from = m_document->availableUndoSteps();
    m_applying = true;
    m_document->redo();
    m_applying = false;
    if (m_undoSteps == from)
        return;
    if (const auto place = m_after.constFind(m_undoSteps); place != m_after.constEnd())
        goTo(*place);
    else
        selectStep(-1);
}

void Backend::renderTo(const QString &output, const QString &format, const QString &quality) {
    if (!output.isEmpty() && !m_path.isEmpty() && sameFile(output, m_path)) {
        emit said(tr("Can't write to %1").arg(QFileInfo(output).fileName()));
        return;
    }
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
    // Another file's scenes aren't these with other names.
    m_scene = {};
    // Read even when it is what was there: the file it belongs to isn't.
    m_source.clear();
    // An empty file is somewhere to begin.
    m_document->setPlainText(text.trimmed().isEmpty() ? Editor::starter() : text);
    read();
    emit undoChanged();
}

void Backend::rememberDisk(const QByteArray &bytes) {
    m_onDisk = bytes;
    m_savedSource = QString::fromUtf8(bytes).replace("\r\n", "\n");
    m_conflict = false;
}

void Backend::load(const QString &path, const QByteArray &bytes) {
    m_path = path;
    rememberDisk(bytes);
    setText(m_savedSource);
    watch();
    emit fileChanged();
}

QByteArray Backend::sourceBytes() const {
    if (m_source == m_savedSource)
        return m_onDisk;
    QByteArray bytes = m_source.toUtf8();
    if (m_onDisk.contains("\r\n"))
        bytes.replace("\n", "\r\n");
    // QString::fromUtf8 consumes a leading byte order mark.
    if (m_onDisk.startsWith("\xef\xbb\xbf"))
        bytes.prepend("\xef\xbb\xbf");
    return bytes;
}

// A replacement from another editor needs the same checks as the first open.
bool Backend::readScene(const QString &path, QByteArray *bytes, bool reportError) {
    const bool read = readFile(path, bytes);
    if (read && bytes->isValidUtf8())
        return true;
    if (reportError)
        emit said((read ? tr("%1 isn't UTF-8 text") : tr("Can't open %1")).arg(QFileInfo(path).fileName()));
    return false;
}

void Backend::open(const QString &path) {
    const QString absolute = QFileInfo(path).absoluteFilePath();
    QByteArray bytes;
    if (!readScene(absolute, &bytes))
        return;
    load(absolute, bytes);
    arrive();
}

void Backend::openDialog() { m_picker->openScene(m_path.isEmpty() ? QDir::homePath() : QFileInfo(m_path).absolutePath()); }

void Backend::newFile() {
    m_path.clear();
    rememberDisk(Editor::starter().toUtf8());
    setText(m_savedSource);
    watch();
    emit fileChanged();
    arrive();
}

void Backend::save() {
    if (m_path.isEmpty()) {
        saveAs();
    } else if (m_conflict && QFileInfo::exists(m_path)) {
        emit said(tr("The file changed on disk. Pick a version first."));
        // Reopen the question after "Decide later".
        emit fileChanged();
        emit saveDismissed();
    } else if (!write(m_path)) {
        emit saveDismissed();
    }
}

void Backend::saveAs() {
    m_saving = Saving::Scene;
    m_picker->save(m_path.isEmpty() ? QDir::homePath() + "/scene.py" : m_path, tr("Save scene"));
}

bool Backend::write(const QString &path, bool replaceConfirmed) {
    // Through a link, to the file it stands for.
    const QFileInfo info(path);
    const QString target = info.exists() ? info.canonicalFilePath() : path;
    // The disk may have changed a moment ago, before the watcher said so.
    if (path == m_path && info.exists()) {
        QByteArray now;
        // The portal can authorize replacing a file we can't read. When we
        // can compare versions, even Save As must respect external changes.
        const bool canReplace = replaceConfirmed && info.isFile();
        if (!readScene(target, &now, !canReplace)) {
            if (!canReplace)
                return false;
        } else if (now != m_onDisk) {
            reconcile(now);
            return false;
        }
    }
    const QByteArray bytes = sourceBytes();
    QSaveFile file(target);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(bytes) != bytes.size() || !file.commit()) {
        emit said(tr("Can't write to %1").arg(QFileInfo(path).fileName()));
        return false;
    }
    m_path = path;
    rememberDisk(bytes);
    // Neither arrow-key moves nor typing should merge across a save.
    m_nudged = -1;
    m_document->setModified(false);
    m_dirty = false;
    watch();
    emit fileChanged();
    emit saved();
    return true;
}

void Backend::watch() {
    const QStringList before = m_watcher.files() + m_watcher.directories();
    if (!before.isEmpty())
        m_watcher.removePaths(before);
    // The folder also catches replacements when the file can't be watched.
    if (!m_path.isEmpty()) {
        const QFileInfo info(m_path);
        m_watcher.addPath(info.absolutePath());
        if (info.isReadable())
            m_watcher.addPath(m_path);
    }
}

void Backend::diskChanged() {
    if (m_path.isEmpty())
        return;
    const QFileInfo info(m_path);
    if (!info.exists()) {
        if (std::exchange(m_conflict, false)) {
            m_dirty = true;
            emit fileChanged();
        }
        return;
    }
    if (info.isReadable() && !m_watcher.files().contains(m_path))
        m_watcher.addPath(m_path);
    QByteArray bytes;
    if (readScene(m_path, &bytes))
        reconcile(bytes);
}

void Backend::reconcile(const QByteArray &bytes) {
    if (bytes == m_onDisk) {
        if (std::exchange(m_conflict, false))
            emit fileChanged();
        return;
    }
    emit beforeReload();
    if (m_dirty) {
        m_conflict = true;
        emit fileChanged();
        return;
    }
    replaceText(bytes);
}

// Takes the disk's version, as a change that can be undone.
void Backend::reload() {
    QByteArray bytes;
    if (readScene(m_path, &bytes))
        replaceText(bytes);
}

void Backend::replaceText(const QByteArray &bytes) {
    rememberDisk(bytes);
    QTextCursor cursor(m_document);
    cursor.beginEditBlock();
    cursor.select(QTextCursor::Document);
    cursor.insertText(m_savedSource);
    cursor.endEditBlock();
    m_dirty = m_source != m_savedSource;
    emit fileChanged();
}

// Keeps what is here; the next save replaces what is on disk.
void Backend::keepMine() {
    if (QFileInfo::exists(m_path)) {
        QByteArray bytes;
        if (!readScene(m_path, &bytes)) {
            // Only the portal can confirm replacing a file we couldn't check.
            saveAs();
            return;
        }
        rememberDisk(bytes);
        m_dirty = m_source != m_savedSource;
    } else {
        // There is no other version left. Save will recreate the file.
        m_conflict = false;
        m_dirty = true;
    }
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
