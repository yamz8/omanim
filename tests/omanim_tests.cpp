#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalServer>
#include <QLocalSocket>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickItem>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QRegularExpression>
#include <QTemporaryDir>
#include <QtTest>

#include "backend.h"
#include "manim.h"
#include "stage.h"
#include "theme.h"
#include "translator.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

int lines(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll().count('\n') : 0;
}

// The window's item with this objectName. What a Repeater, ListView or Loader
// makes isn't a QObject child of the window, so findChild never finds it; walk
// the items instead. Popups aren't items: find those with findChild.
QQuickItem *item(QQuickItem *from, const QString &name) {
    for (auto *child : from->childItems()) {
        if (child->objectName() == name)
            return child;
        if (auto *found = item(child, name))
            return found;
    }
    return nullptr;
}

// A hyprctl that answers with response.json beside it and counts its calls.
QString fakeHyprctl(const QString &directory) {
    const QString command = directory + "/hyprctl";
    // Counted once it has its answer, so that a test which waits for the count
    // can change the answer for the next.
    write(command, "#!/bin/bash\ncat '" + directory.toUtf8() + "/response.json'\necho >> '" + directory.toUtf8() + "/calls'\n");
    QFile::setPermissions(command, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return command;
}

QJsonObject readCatalog(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

// The placeholders in a text, sorted: %1 to %99, and the count (%n, %Ln).
QStringList placeholders(const QString &text) {
    static const QRegularExpression placeholder("%L?(?:[1-9][0-9]?|n)");
    QStringList found;
    for (auto it = placeholder.globalMatch(text); it.hasNext();)
        found << it.next().captured();
    found.sort();
    return found;
}

// Every text the sources hand to qsTr() or tr(), and whether a call passes it
// a count. It walks the code a token at a time, so a string never hides a
// comment or the other way round, C++'s adjacent literals join, and QML's
// single quotes count. A text that isn't a literal can't be in a catalog.
QMap<QString, bool> translatables(const QString &folder, QStringList *problems) {
    QMap<QString, bool> found;
    for (const QFileInfo &info : QDir(folder).entryInfoList({"*.qml", "*.js", "*.cpp", "*.h"}, QDir::Files)) {
        QFile file(info.filePath());
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QString code = QString::fromUtf8(file.readAll());
        qsizetype i = 0;
        auto literal = [&](QString *text) {
            const QChar quote = code[i++];
            for (; i < code.size() && code[i] != quote; ++i) {
                if (code[i] == '\\' && i + 1 < code.size()) {
                    const QChar escaped = code[++i];
                    const int digits = escaped == 'u' ? 4 : escaped == 'x' ? 2 : 0;
                    bool hex = false;
                    const ushort unit = code.mid(i + 1, digits).toUShort(&hex, 16);
                    if (digits && hex) {
                        *text += QChar(unit);
                        i += digits;
                    } else {
                        *text += escaped == 'n' ? QChar('\n') : escaped == 't' ? QChar('\t') : escaped;
                    }
                } else {
                    *text += code[i];
                }
            }
            ++i;
        };
        auto skipSpace = [&] {
            while (i < code.size() && code[i].isSpace())
                ++i;
        };
        while (i < code.size()) {
            const QChar c = code[i];
            if (code.mid(i, 2) == "//") {
                i = code.indexOf('\n', i);
                if (i < 0)
                    break;
            } else if (code.mid(i, 2) == "/*") {
                i = code.indexOf("*/", i + 2);
                if (i < 0)
                    break;
                i += 2;
            } else if (c == '"' || c == '\'') {
                QString skipped;
                literal(&skipped);
            } else if (c.isLetter() || c == '_') {
                const qsizetype start = i;
                while (i < code.size() && (code[i].isLetterOrNumber() || code[i] == '_'))
                    ++i;
                const QString word = code.mid(start, i - start);
                skipSpace();
                if ((word != "qsTr" && word != "tr") || i >= code.size() || code[i] != '(')
                    continue;
                ++i;
                skipSpace();
                if (i >= code.size() || (code[i] != '"' && code[i] != '\'')) {
                    *problems << info.fileName() + ": not a literal: " + code.mid(start, 40);
                    continue;
                }
                QString text;
                do {
                    literal(&text);
                    skipSpace();
                } while (i < code.size() && code[i] == '"');
                // The arguments after the text, to the call's closing parenthesis.
                int depth = 0, commas = 0;
                while (i < code.size()) {
                    const QChar d = code[i];
                    if (d == '"' || d == '\'') {
                        QString skipped;
                        literal(&skipped);
                        continue;
                    }
                    if (d == '(' || d == '[' || d == '{')
                        ++depth;
                    else if ((d == ')' || d == ']' || d == '}') && depth-- == 0)
                        break;
                    else if (d == ',' && depth == 0)
                        ++commas;
                    ++i;
                }
                found[text] = found.value(text) || commas >= 2;
            } else {
                ++i;
            }
        }
    }
    return found;
}

} // namespace

void type(QWindow *window, const char *text) {
    for (; *text; ++text)
        QTest::keyClick(window, *text);
}

// Dialogs that only note they were asked for.
class NoPicker : public FilePicker {
public:
    void openScene(const QString &) override { ++opens; }
    void save(const QString &path, const QString &) override { ++saves; suggested = path; }
    int opens = 0, saves = 0;
    QString suggested;
};

// The real window, with a temp language and theme, so no test depends on the
// desktop's.
struct Opened {
    QTemporaryDir dir;
    Translator translator{dir.path() + "/language"};
    Theme theme{dir.path()};
    NoPicker picker;
    Manim manim{nullptr, "/nowhere/manim", dir.path() + "/cache"};
    Backend backend{&theme, &picker, &manim};
    QStringList warnings;
    QQmlApplicationEngine engine;
    QQuickWindow *window = nullptr;
    Stage *stage = nullptr;

    Opened() {
        QCoreApplication::installTranslator(&translator);
        qmlRegisterType<Stage>("Omanim", 1, 0, "Stage");
        QObject::connect(&engine, &QQmlEngine::warnings, &engine, [this](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        if (engine.rootObjects().isEmpty())
            return;
        window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        if (!window || !QTest::qWaitForWindowExposed(window))
            return;
        window->requestActivate();
        if (QTest::qWaitForWindowActive(window))
            stage = qobject_cast<Stage *>(item(window->contentItem(), "stage"));
    }
    ~Opened() { QCoreApplication::removeTranslator(&translator); }

    // Where a point of the scene is in the window.
    QPoint at(double x, double y) const {
        const QRectF frame = stage->frame();
        return stage->mapToScene(frame.center() + QPointF(x, -y) * (frame.height() / 8)).toPoint();
    }
};

class OmanimTests : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { QQuickStyle::setStyle("Material"); }

    void themeFallsBack() {
        QTemporaryDir dir;
        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#FFD60A"));
        QCOMPARE(theme.accentForeground(), QColor("black"));
        QVERIFY(!theme.light());
        QCOMPARE(theme.radius(), 0);
    }

    void themeReadsThePalette() {
        QTemporaryDir dir;
        QVERIFY(QDir(dir.path()).mkpath("theme"));
        QVERIFY(write(dir.path() + "/theme/colors.toml", "mode = \"light\"\n"
                                                         "theme_type = \"dark\"\n"
                                                         "accent = \"#112233\"\n"
                                                         "bg = #fafafa # paper\n"
                                                         "foreground = '#202020'\n"
                                                         "color1 = \"#aa0000\"\n"));

        Theme theme(dir.path());
        QCOMPARE(theme.accent(), QColor("#112233"));
        QCOMPARE(theme.accentForeground(), QColor("white"));
        QCOMPARE(theme.background(), QColor("#fafafa"));
        QCOMPARE(theme.foreground(), QColor("#202020"));
        QCOMPARE(theme.colors().value("red").value<QColor>(), QColor("#aa0000"));
        QVERIFY(theme.light());
    }

    void themeAsksHyprlandAgainOnlyWhenItReloads() {
        // The fake Hyprland lives outside the theme directory, whose changes
        // the Theme also follows.
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));

        // Once on start, and once more when the event socket connects.
        Theme theme(dir.path(), nullptr, command, events.fullServerName());
        QTRY_VERIFY(events.hasPendingConnections());
        QLocalSocket *hyprland = events.nextPendingConnection();
        QTRY_COMPARE(lines(hypr.filePath("calls")), 2);
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":10}"));
        QTest::qWait(300);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        // Events arrive in pieces; only a whole configreloaded line counts.
        hyprland->write("activewindow>>kitty,~\nconfigrel");
        hyprland->flush();
        QTest::qWait(100);
        QCOMPARE(lines(hypr.filePath("calls")), 2);
        hyprland->write("oaded>>\n");
        QTRY_COMPARE(theme.radius(), 10);
        QCOMPARE(lines(hypr.filePath("calls")), 3);
    }

    void themeReachesHyprlandOnceItListens() {
        QTemporaryDir dir, hypr;
        const QString command = fakeHyprctl(hypr.path());
        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":4}"));
        Theme theme(dir.path(), nullptr, command, hypr.filePath("events.sock"));
        QTRY_COMPARE(theme.radius(), 4);

        QVERIFY(write(hypr.filePath("response.json"), "{\"int\":8}"));
        QLocalServer events;
        QVERIFY(events.listen(hypr.filePath("events.sock")));
        QTRY_VERIFY_WITH_TIMEOUT(events.hasPendingConnections(), 5000);
        QTRY_COMPARE(theme.radius(), 8);
    }

    void translatorFallsBackToEnglish() {
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("en"));
        QVERIFY(translator.translate("Main", "Save").isNull());
    }

    void translatorFollowsTheLanguageFile() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "pt-BR\n"));
        QVERIFY(write(dir.path() + "/pt.json", R"({"Save": "Guardar", "Open": "Abrir"})"));
        QVERIFY(write(dir.path() + "/pt-BR.json", R"({"Save": "Salvar"})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.language(), QString("pt-BR"));
        QCOMPARE(translator.translate("Main", "Save"), QString("Salvar"));
        QCOMPARE(translator.translate("Main", "Open"), QString("Abrir"));
        QVERIFY(translator.translate("Main", "Quit").isNull());
    }

    void translatorSeesAFirstPick() {
        // Before the first pick there is no ~/.config/omarchy to watch.
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/da.json", R"({"Save": "Gem"})"));
        Translator translator(dir.path() + "/omarchy/language", dir.path());
        QVERIFY(QDir(dir.path()).mkpath("omarchy"));
        QVERIFY(write(dir.path() + "/omarchy/language", "da\n"));
        QTRY_COMPARE(translator.translate("Main", "Save"), QString("Gem"));
    }

    void translatorPicksPluralForms() {
        QTemporaryDir dir;
        QVERIFY(write(dir.path() + "/language", "ru\n"));
        QVERIFY(write(dir.path() + "/en.json", R"({"%n clips": {"one": "%n clip", "other": "%n clips"},
                                                   "%n files": {"one": "%n file", "other": "%n files"}})"));
        QVERIFY(write(dir.path() + "/ru.json", R"({"%n clips": {"one": "%n клип", "few": "%n клипа", "many": "%n клипов", "other": "%n клипа"}})"));

        Translator translator(dir.path() + "/language", dir.path());
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 21), QString("%n клип"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 22), QString("%n клипа"));
        QCOMPARE(translator.translate("Main", "%n clips", nullptr, 25), QString("%n клипов"));
        // An untranslated counted string falls back to English, with English rules.
        QCOMPARE(translator.translate("Main", "%n files", nullptr, 21), QString("%n files"));
    }

    void englishCatalogListsEveryString() {
        // en.json is what translators work from: every text the sources
        // translate is in it, as itself or, when counted, as its English
        // plural forms, and nothing else is.
        const QString sources = QFileInfo(QFINDTESTDATA("../src/Main.qml")).absolutePath();
        QStringList problems;
        const QMap<QString, bool> used = translatables(sources, &problems);
        const QJsonObject english = readCatalog(sources + "/i18n/en.json");
        for (auto it = used.begin(); it != used.end(); ++it) {
            const QJsonValue value = english.value(it.key());
            if (value.isUndefined())
                problems << "missing from en.json: " + it.key();
            else if (it.value() && (value.toObject().keys() != QStringList{"one", "other"}
                                    || value.toObject().value("other").toString() != it.key()))
                problems << "counted, so needs its one and other forms: " + it.key();
            else if (!it.value() && value.toString() != it.key())
                problems << "should be itself: " + it.key();
        }
        for (const QString &key : english.keys())
            if (!used.contains(key))
                problems << "in en.json but no source translates it: " + key;
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void catalogsMatchTheEnglishOne() {
        // A catalog may lack a string (it shows in English meanwhile), but what
        // it has translates something in en.json, with the same placeholders,
        // and a counted string has every form its language uses.
        const QString folder = QFileInfo(QFINDTESTDATA("../src/i18n/en.json")).absolutePath();
        const QJsonObject english = readCatalog(folder + "/en.json");
        QStringList problems;
        for (const QFileInfo &file : QDir(folder).entryInfoList({"*.json"}, QDir::Files)) {
            const QString code = file.completeBaseName();
            const QJsonObject catalog = readCatalog(file.filePath());
            if (catalog.isEmpty())
                problems << code + ": not a JSON object, or empty";
            // Some languages reach a form only at a million ("many" in French).
            QSet<QString> categories{"other", Translator::pluralCategory(code, 1000000)};
            for (long long n = 0; n <= 1000; ++n)
                categories << Translator::pluralCategory(code, n);
            for (auto it = catalog.begin(); it != catalog.end(); ++it) {
                const QString where = code + ": " + it.key() + ": ";
                const QJsonValue source = english.value(it.key());
                if (source.isUndefined()) {
                    problems << where + "not in en.json";
                } else if (source.isString()) {
                    if (!it.value().isString() || it.value().toString().isEmpty())
                        problems << where + "needs a translation";
                    else if (placeholders(it.value().toString()) != placeholders(it.key()))
                        problems << where + "has other placeholders than the English";
                } else {
                    const QJsonObject forms = it.value().toObject();
                    const QStringList wanted = placeholders(source.toObject().value("other").toString());
                    for (const QString &category : categories)
                        if (forms.value(category).toString().isEmpty())
                            problems << where + "needs its " + category + " form";
                    // A form other than "other" may say its number in words.
                    for (auto form = forms.begin(); form != forms.end(); ++form) {
                        const QStringList has = placeholders(form.value().toString());
                        QStringList needed = wanted;
                        if (form.key() != "other")
                            needed.removeIf([&](const QString &p) { return p.endsWith('n') && !has.contains(p); });
                        if (has != needed)
                            problems << where + form.key() + " has other placeholders than the English";
                    }
                }
            }
        }
        QVERIFY2(problems.isEmpty(), qPrintable(problems.join('\n')));
    }

    void windowBuildsASceneFromTheKeyboardAndMouse() {
        Opened app;
        QVERIFY(app.window);
        QQuickWindow *window = app.window;
        Backend &backend = app.backend;
        Stage *stage = app.stage;
        QVERIFY(stage);
        auto at = [&](double x, double y) { return app.at(x, y); };

        // 1 adds a circle under the mouse and selects it.
        QTest::mouseMove(window, at(0, 0));
        QTest::keyClick(window, '1');
        QCOMPARE(backend.selected(), QString("circle"));
        QVERIFY(backend.source().contains("self.play(Create(circle))"));

        // Dragging it changes where it is made, as one change to undo.
        const QString before = backend.source();
        const QPointF from = backend.world().objects.value("circle").center();
        QTest::mousePress(window, Qt::LeftButton, {}, at(from.x(), from.y()));
        for (int i = 1; i <= 4; ++i)
            QTest::mouseMove(window, at(from.x() + i * 0.5, from.y() + i * 0.25));
        QTest::mouseRelease(window, Qt::LeftButton, {}, at(from.x() + 2, from.y() + 1));
        QVERIFY(qAbs(backend.world().objects.value("circle").center().x() - from.x() - 2) < 0.05);
        QVERIFY(!backend.source().contains("animate"));
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(backend.source(), before);

        // With Animate on, the same drag makes it move, in one step.
        QTest::mouseClick(window, Qt::LeftButton, {}, at(from.x(), from.y()));
        QTest::keyClick(window, 'a');
        QVERIFY(backend.animating());
        QTest::mousePress(window, Qt::LeftButton, {}, at(from.x(), from.y()));
        for (int i = 1; i <= 4; ++i)
            QTest::mouseMove(window, at(from.x() + i * 0.5, from.y()));
        QTest::mouseRelease(window, Qt::LeftButton, {}, at(from.x() + 2, from.y()));
        QCOMPARE(backend.source().count("circle.animate.move_to"), 1);

        // Keys typed into the code go into the code, not to the canvas.
        QTest::keyClick(window, Qt::Key_E, Qt::ControlModifier);
        auto *editor = item(window->contentItem(), "editor");
        QTRY_VERIFY(editor->hasActiveFocus());
        const int steps = backend.timeline().size();
        QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
        type(window, "#1q");
        QVERIFY(backend.source().endsWith("#1q"));
        QCOMPARE(backend.timeline().size(), steps);
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!editor->hasActiveFocus());
        QTest::keyClick(window, 'c');

        // A text is typed right after T, and Return takes it.
        QTest::keyClick(window, 't');
        QCOMPARE(backend.selected(), QString("text"));
        QTRY_VERIFY(window->activeFocusItem()->property("cursorPosition").isValid());
        type(window, "Hi 1");
        QTest::keyClick(window, Qt::Key_Return);
        QVERIFY2(backend.source().contains("Text(\"Hi 1\""), qPrintable(backend.source()));

        // Space plays and pauses.
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(backend.playing());
        const double time = backend.time();
        QTRY_VERIFY(backend.time() != time);
        QTest::keyClick(window, Qt::Key_Space);
        QVERIFY(!backend.playing());

        // Dragging a step's right edge makes it longer.
        auto *grip = item(window->contentItem(), "grip");
        const double long_ = backend.duration();
        const double first = backend.timeline()[0].toMap()["duration"].toDouble();
        const double scale = grip->parentItem()->parentItem()->parentItem()->property("scale_").toDouble();
        const QPointF edge = grip->mapToScene({16 + first * scale - 3, 20});
        QTest::mousePress(window, Qt::LeftButton, {}, edge.toPoint());
        QTest::mouseMove(window, (edge + QPointF(scale / 2, 0)).toPoint());
        QTest::mouseMove(window, (edge + QPointF(scale, 0)).toPoint());
        QTest::mouseRelease(window, Qt::LeftButton, {}, (edge + QPointF(scale, 0)).toPoint());
        QVERIFY2(backend.duration() > long_ + 0.7, qPrintable(QString::number(backend.duration())));

        // A corner sizes the circle, as one change to undo.
        backend.setTime(1);
        backend.setAnimating(false);
        backend.select("circle");
        const QString sized = backend.source();
        QQuickItem *corner = nullptr;
        for (QQuickItem *each : item(window->contentItem(), "marks")->childItems())
            if (each->objectName() == "corner11")
                corner = each;
        QVERIFY(corner && corner->isVisible());
        const QPoint grab = corner->mapToScene({5, 5}).toPoint();
        const double wide = backend.world().objects.value("circle").bounds().width();
        QTest::mousePress(window, Qt::LeftButton, {}, grab);
        for (int i = 1; i <= 5; ++i)
            QTest::mouseMove(window, grab + QPoint(6 * i, 6 * i));
        QTest::mouseRelease(window, Qt::LeftButton, {}, grab + QPoint(30, 30));
        const double wider = backend.world().objects.value("circle").bounds().width();
        QVERIFY2(qAbs(wider - wide - 60 / (stage->frame().height() / 8)) < 0.06, qPrintable(QString::number(wider)));
        backend.undo();
        QCOMPARE(backend.source(), sized);

        // A dot is dragged by its middle, not sized by a corner, though its
        // corners are close by.
        const QString plain = backend.source();
        auto drag = [&](QPoint from, QPoint by) {
            QTest::mousePress(window, Qt::LeftButton, {}, from);
            for (int i = 1; i <= 4; ++i)
                QTest::mouseMove(window, from + by * i / 4);
            QTest::mouseRelease(window, Qt::LeftButton, {}, from + by);
        };
        auto center = [&](const QString &name) { return backend.world().objects.value(name).center(); };
        backend.addObject("Dot", {-5, 3});
        QCOMPARE(backend.selected(), QString("dot"));
        drag(at(-5, 3), {60, 40});
        QVERIFY(center("dot").x() > -4.5);
        QVERIFY(backend.world().objects.value("dot").bounds().width() < 0.21);
        QCOMPARE(corner->isVisible(), true);

        // What is picked can be dragged from under a line that crosses it.
        backend.addObject("Square", {4, -2});
        backend.addObject("Line", {4, -2});
        backend.select("square");
        drag(at(4, -2), {-50, 0});
        QVERIFY(center("square").x() < 3.7);
        QCOMPARE(center("line"), QPointF(4, -2));
        // A click there picks the line, which is on top.
        QTest::mouseClick(window, Qt::LeftButton, {}, at(4, -2));
        QCOMPARE(backend.selected(), QString("line"));
        // Shift takes the arrows further.
        QTest::keyClick(window, Qt::Key_Up, Qt::ShiftModifier);
        QCOMPARE(center("line"), QPointF(4, -1));

        // In half a screen the panel goes under the canvas, which keeps its size.
        const double wideFrame = stage->frame().width();
        window->resize(580, 700);
        QTRY_VERIFY(window->property("stacked").toBool());
        QTRY_VERIFY(stage->frame().width() > 500);
        window->resize(1200, 780);
        QTRY_COMPARE(stage->frame().width(), wideFrame);
        while (backend.source() != plain && backend.canUndo())
            backend.undo();
        QCOMPARE(backend.source(), plain);
        backend.setTime(backend.duration());

        // A band round everything picks it all, and Shift takes one out.
        QTest::mousePress(window, Qt::LeftButton, {}, at(-6.9, -3.9));
        QTest::mouseMove(window, at(0, 0));
        QTest::mouseMove(window, at(6.9, 3.9));
        QTest::mouseRelease(window, Qt::LeftButton, {}, at(6.9, 3.9));
        QCOMPARE(backend.selection(), backend.world().shown);
        const qsizetype all = backend.selection().size();
        QVERIFY(all > 0);
        const QPointF middle = backend.world().objects.value("circle").center();
        QTest::mouseClick(window, Qt::LeftButton, Qt::ShiftModifier, at(middle.x(), middle.y()));
        QCOMPARE(backend.selection().size(), all - 1);

        // Without Manim, R says how to get it.
        QTest::keyClick(window, 'r');
        auto *setup = window->findChild<QObject *>("setup");
        QTRY_VERIFY(setup->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!setup->property("visible").toBool());

        auto *help = window->findChild<QObject *>("help");
        QTest::keyClick(window, '?');
        QTRY_VERIFY(help->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!help->property("visible").toBool());

        // Quitting with unsaved work asks, and Escape stays.
        QTest::keyClick(window, 'q');
        auto *leave = window->findChild<QObject *>("leave");
        QTRY_VERIFY(leave->property("opened").toBool());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(!leave->property("visible").toBool());
        QVERIFY(window->isVisible());
        QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier);
        QCOMPARE(app.picker.saves, 1);

        QVERIFY2(app.warnings.isEmpty(), qPrintable(app.warnings.join('\n')));
    }

    void windowAttachesReordersAndPaces() {
        Opened app;
        QVERIFY(app.window && app.stage);
        QQuickWindow *window = app.window;
        Backend &backend = app.backend;
        QFile file(app.dir.filePath("orbit.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("from manim import *\n\n\nclass Orbit(Scene):\n    def construct(self):\n        ring = Circle(radius=2)\n"
                   "        dot = Dot().move_to([2, 0, 0])\n        tag = Text(\"P\").move_to([2.8, 0.6, 0])\n        self.add(ring, dot, tag)\n"
                   "        self.wait(1)\n        self.play(ring.animate.set_color(RED), run_time=2)\n");
        file.close();
        backend.open(file.fileName());
        backend.setTime(0.5);
        auto part = [&](const char *name) { return item(window->contentItem(), name); };
        auto click = [&](QQuickItem *on) { QTest::mouseClick(window, Qt::LeftButton, {}, on->mapToScene({on->width() / 2, on->height() / 2}).toPoint()); };

        // Two picked: L keeps the label beside the dot, and again lets it go.
        QTest::mouseClick(window, Qt::LeftButton, {}, app.at(2, 0));
        QCOMPARE(backend.selected(), QString("dot"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::ShiftModifier, app.at(2.8, 0.6));
        QCOMPARE(backend.selection().size(), 2);
        QTRY_VERIFY(part("attach") && part("attach")->isVisible());
        QTest::keyClick(window, 'l');
        QVERIFY(backend.source().contains("tag.add_updater("));
        backend.select("tag");
        QTRY_VERIFY(part("detach") && part("detach")->isVisible());
        QTest::keyClick(window, 'l');
        QVERIFY(!backend.source().contains("add_updater"));

        // A place that is none stays there, to be put right, and can be left.
        backend.select("ring");
        QTRY_VERIFY(part("field-radius"));
        QQuickItem *input = item(part("field-radius"), "input");
        input->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        type(window, "wide");
        const QString before = backend.source();
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(backend.source(), before);
        QCOMPARE(input->property("text").toString(), QString("wide"));
        QVERIFY(input->hasActiveFocus());
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_COMPARE(input->property("text").toString(), QString("2"));

        // The pace of a step, and the step to another place, by hand.
        const int last = backend.timeline().last().toMap().value("step").toInt();
        backend.selectStep(last);
        QTRY_VERIFY(part("pace-linear") && part("pace-linear")->isVisible());
        QTest::qWait(50);
        click(part("pace-linear"));
        QVERIFY2(backend.source().contains("ring.animate(rate_func=linear).set_color(RED)"), qPrintable(backend.source()));
        // Every change makes the blocks anew.
        QTest::qWait(50);
        QQuickItem *block = part(qPrintable(QString("step-%1").arg(last)));
        QVERIFY(block);
        const QPoint from = block->mapToScene({30, 30}).toPoint(), to = block->mapToScene({-block->width() / 2 + 2, 30}).toPoint();
        QTest::mousePress(window, Qt::LeftButton, {}, from);
        for (int i = 1; i <= 5; ++i)
            QTest::mouseMove(window, from + (to - from) * i / 5);
        QTest::mouseRelease(window, Qt::LeftButton, {}, to);
        QVERIFY2(backend.source().indexOf("animate") < backend.source().indexOf("self.wait"), qPrintable(backend.source()));
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QVERIFY(backend.source().indexOf("animate") > backend.source().indexOf("self.wait"));

        // Clicking again goes to what lies under, but not in a double click.
        backend.setTime(backend.duration());
        backend.setAnimating(false);
        backend.addObject("Square", {-4, 2});
        backend.addObject("Square", {-4, 2});
        QTest::mouseClick(window, Qt::LeftButton, {}, app.at(-4, 2));
        const QString top = backend.selected();
        QTest::qWait(700);
        QTest::mouseClick(window, Qt::LeftButton, {}, app.at(-4, 2));
        QVERIFY(backend.selected() != top && backend.selected().startsWith("square"));

        // A window with little height keeps the shapes in reach and readable.
        window->resize(900, 420);
        QTRY_VERIFY(window->property("shelves").toInt() > 1);
        QTRY_VERIFY(app.stage->frame().height() > 200);
        QVERIFY2(app.warnings.isEmpty(), qPrintable(app.warnings.join('\n')));
    }

    void windowKeepsHoldOfWhatIsMeant() {
        Opened app;
        QVERIFY(app.window && app.stage);
        QQuickWindow *window = app.window;
        Backend &backend = app.backend;
        QFile file(app.dir.filePath("long.py"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write("from manim import *\n\n\nclass Long(Scene):\n    def construct(self):\n        ring = Circle(radius=2)\n        dot = Dot()\n"
                   "        self.add(ring, dot)\n        self.wait(30)\n        self.play(ring.animate.scale(1.2), run_time=2)\n        self.wait(2)\n");
        file.close();
        backend.open(file.fileName());
        auto part = [&](const char *name) { return item(window->contentItem(), name); };

        // What is typed for one object isn't given to the next one picked.
        backend.select("ring");
        QTRY_VERIFY(part("field-x"));
        QQuickItem *input = item(part("field-x"), "input");
        input->forceActiveFocus();
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        type(window, "3");
        const QString before = backend.source();
        backend.select("dot");
        app.stage->forceActiveFocus();
        QTest::qWait(50);
        QCOMPARE(backend.source(), before);

        // The edge of a step stays under the hand, however long the film.
        backend.setTime(backend.duration());
        QTest::qWait(100);
        QQuickItem *steps = part("strip"), *grip = part("grip");
        QVERIFY(steps && grip);
        const auto play = backend.timeline().at(backend.timeline().size() - 2).toMap();
        const int step = play.value("step").toInt();
        QQuickItem *block = part(qPrintable(QString("step-%1").arg(step)));
        QVERIFY(block);
        const double wide = block->width();
        const QPoint edge = block->mapToScene({block->width() - 2, 40}).toPoint();
        QVERIFY(steps->property("contentX").toDouble() > 0);
        const double scrolled = steps->property("contentX").toDouble();
        QTest::mousePress(window, Qt::LeftButton, {}, edge);
        for (int i = 1; i <= 6; ++i)
            QTest::mouseMove(window, edge + QPoint(6 * i, 0));
        QCOMPARE(steps->property("contentX").toDouble(), scrolled);
        QTest::mouseRelease(window, Qt::LeftButton, {}, edge + QPoint(36, 0));
        const double now = backend.timeline().at(backend.timeline().size() - 2).toMap().value("duration").toDouble();
        QVERIFY2(std::abs(now - 2 * (wide + 36) / wide) < 0.11, qPrintable(QString::number(now)));

        // Ctrl and the wheel take all of it into view, and closer.
        const QPointF over = part("timeline")->mapToScene({300, 50});
        const auto wheel = [&](int by) {
            QWheelEvent event(over, window->mapToGlobal(over), {}, {0, by}, Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(window, &event);
        };
        const double far = steps->property("contentWidth").toDouble();
        for (int i = 0; i < 12; ++i)
            wheel(-120);
        QTRY_VERIFY(steps->property("contentWidth").toDouble() <= steps->width() + 1);
        for (int i = 0; i < 20; ++i)
            wheel(120);
        QTRY_VERIFY(steps->property("contentWidth").toDouble() > far);

        // A key adds under the mouse, but not on top of another.
        app.stage->forceActiveFocus();
        QTest::mouseMove(window, app.at(0, 0));
        QTest::keyClick(window, '2');
        QVERIFY(QLineF(backend.world().objects.value("square").center(), {0, 0}).length() > 0.5);
        // X fades out what is picked.
        QVERIFY(backend.world().shown.contains("square"));
        QTest::keyClick(window, 'x');
        QVERIFY2(backend.source().contains("FadeOut(square)"), qPrintable(backend.source()));
        QVERIFY(!backend.world().shown.contains("square"));
        QVERIFY2(app.warnings.isEmpty(), qPrintable(app.warnings.join('\n')));
    }

    void windowKeepsOneTypingWhenSaving() {
        Opened opened;
        QVERIFY(opened.stage);
        auto *window = opened.window;
        Backend &backend = opened.backend;
        // Shown to be read, the same key hides it. Return begins typing.
        const QString untouched = backend.source();
        QTest::keyClick(window, Qt::Key_C);
        auto *editor = item(window->contentItem(), "editor");
        QVERIFY(editor);
        QTRY_VERIFY(editor->isVisible());
        QTest::keyClick(window, Qt::Key_C);
        QTRY_VERIFY(!editor->isVisible());
        QCOMPARE(backend.source(), untouched);
        QTest::keyClick(window, Qt::Key_C);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(editor->hasActiveFocus());
        // Saved in the middle of typing, the rest still goes into the code:
        // on the canvas these letters would each do something.
        for (const Qt::KeyboardModifiers with : {Qt::KeyboardModifiers(Qt::ControlModifier), Qt::ControlModifier | Qt::ShiftModifier}) {
            QTest::keyClick(window, Qt::Key_S, with);
            QVERIFY(editor->hasActiveFocus());
        }
        QTest::keyClick(window, Qt::Key_End, Qt::ControlModifier);
        const int steps = int(backend.timeline().size());
        for (const char key : {'w', 'x', 't'})
            QTest::keyClick(window, key);
        QVERIFY2(backend.source().trimmed().endsWith("wxt"), qPrintable(backend.source()));
        QVERIFY(backend.timeline().size() <= steps + 1);
        for (int i = 0; i < 3; ++i)
            QTest::keyClick(window, Qt::Key_Backspace);
        // Opened again it is at the start of the lines.
        QTest::keyClick(window, Qt::Key_Return);
        for (int i = 0; i < 140; ++i)
            QTest::keyClick(window, i ? 'a' : '#');
        auto *strip = editor->parentItem()->parentItem();
        QTRY_VERIFY(strip->property("contentX").toReal() > 0);
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::keyClick(window, Qt::Key_C);
        QTRY_VERIFY(!editor->isVisible());
        QTest::keyClick(window, Qt::Key_C);
        QTRY_VERIFY(editor->isVisible());
        QTest::qWait(50);
        QCOMPARE(strip->property("contentX").toReal(), 0.0);
        QVERIFY2(opened.warnings.isEmpty(), qPrintable(opened.warnings.join('\n')));
    }

    void windowPicksAnEffectFromTheKeyboard() {
        Opened opened;
        QVERIFY(opened.stage);
        auto *window = opened.window;
        Backend &backend = opened.backend;
        QTest::keyClick(window, '1');
        for (const QVariant &each : backend.timeline())
            if (each.toMap().value("type") == "play")
                backend.selectStep(each.toMap().value("step").toInt());
        QCOMPARE(backend.properties().value("type").toString(), QString("play"));
        QTRY_VERIFY(item(window->contentItem(), "effect"));
        const auto open = [&] {
            auto *effect = item(window->contentItem(), "effect");
            QTest::qWait(50);
            QTest::mouseClick(window, Qt::LeftButton, {}, effect->mapToScene({20, 10}).toPoint());
            QTRY_VERIFY(effect->hasActiveFocus());
        };
        // Escape leaves the list, and the keys do what they did.
        const QString before = backend.source();
        open();
        QTest::keyClick(window, Qt::Key_Escape);
        QTRY_VERIFY(opened.stage->hasActiveFocus());
        QCOMPARE(backend.source(), before);
        QTest::keyClick(window, 'a');
        QVERIFY(backend.animating());
        QTest::keyClick(window, 'a');
        // The arrows and Return pick from it.
        open();
        QTest::keyClick(window, Qt::Key_Down);
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(opened.stage->hasActiveFocus());
        QVERIFY2(backend.source().contains("Write(circle)"), qPrintable(backend.source()));
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(backend.source(), before);
        QVERIFY2(opened.warnings.isEmpty(), qPrintable(opened.warnings.join('\n')));
    }

    void windowOpensWhereTheWorkIs() {
        Opened opened;
        QVERIFY(opened.stage);
        auto *window = opened.window;
        Backend &backend = opened.backend;
        // The starter has nothing to show yet. Its pause follows the first shape.
        QCOMPARE(backend.time(), 0.0);
        QTest::keyClick(window, Qt::Key_End);
        QCOMPARE(backend.time(), 1.0);
        QTest::keyClick(window, Qt::Key_N, Qt::ControlModifier);
        QCOMPARE(backend.time(), 0.0);
        QTest::keyClick(window, Qt::Key_1);
        QVERIFY(backend.source().contains("self.play(Create(circle))\n        self.wait(1)"));

        const auto scene = [&](const char *name, const QByteArray &body) {
            const QString path = opened.dir.path() + '/' + name;
            if (!write(path, "from manim import *\n\n\nclass S(Scene):\n    def construct(self):\n        c = Circle()\n        self.play(Create(c))\n" + body))
                qFatal("no file");
            backend.open(path);
        };
        scene("a.py", "        self.wait(1)\n");
        QCOMPARE(backend.time(), 2.0);
        // Where all of it leaves at the end, just before it does.
        scene("b.py", "        self.wait(1)\n        self.play(FadeOut(c))\n        self.wait(1)\n");
        QCOMPARE(backend.time(), 2.0);
        QVERIFY(!backend.world().shown.isEmpty());

        // The line beside the code moves with the hand, and back on its own.
        window->resize(1200, 780);
        QTest::keyClick(window, Qt::Key_C);
        auto *divider = item(window->contentItem(), "divider");
        QVERIFY(divider);
        QTRY_VERIFY(divider->isVisible() && window->width() == 1200);
        QTest::qWait(50);
        const auto edge = [&] { return divider->mapToScene({4, 300}).toPoint(); };
        const QPoint from = edge();
        QTest::mousePress(window, Qt::LeftButton, {}, from);
        QTest::mouseMove(window, from - QPoint(60, 0));
        QTest::mouseMove(window, from - QPoint(120, 0));
        QTest::mouseRelease(window, Qt::LeftButton, {}, from - QPoint(120, 0));
        QTRY_VERIFY2(std::abs(edge().x() - (from.x() - 120)) <= 2, qPrintable(QString::number(edge().x() - from.x())));
        QTest::mouseDClick(window, Qt::LeftButton, {}, edge());
        QTRY_COMPARE(edge(), from);
        QVERIFY2(opened.warnings.isEmpty(), qPrintable(opened.warnings.join('\n')));
    }

    void windowGoesOnTypingAfterASave() {
        Opened opened;
        QVERIFY(opened.stage);
        auto *window = opened.window;
        Backend &backend = opened.backend;
        const QString path = opened.dir.path() + "/t.py";
        QVERIFY(write(path, "from manim import *\n\n\nclass S(Scene):\n    def construct(self):\n        t = Text(\"a\")\n        self.add(t)\n        self.wait(2)\n"));
        backend.open(path);
        backend.select("t");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(window->activeFocusItem() && window->activeFocusItem()->property("cursorPosition").isValid());
        const auto wide = [&] { return backend.world().objects.value("t").bounds().width(); };
        const double before = wide();
        for (const char key : QByteArray("one"))
            QTest::keyClick(window, key);
        // It is seen while it is typed, and written only when it counts.
        QVERIFY(wide() > before * 1.5);
        QVERIFY(backend.source().contains("\"a\""));
        QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier);
        QVERIFY(backend.source().contains("\"one\""));
        QVERIFY(!backend.dirty());
        for (const char key : QByteArray("5t"))
            QTest::keyClick(window, key);
        QTest::keyClick(window, Qt::Key_Return);
        QVERIFY2(backend.source().contains("\"one5t\""), qPrintable(backend.source()));
        QCOMPARE(backend.world().shown.size(), 1);
        // Given up, the canvas shows what is written again.
        const double meant = wide();
        QTest::keyClick(window, Qt::Key_Return);
        QTest::keyClick(window, 'x');
        QVERIFY(wide() < meant);
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(wide(), meant);
        // So long that it would reach out of the frame, it is moved in.
        backend.setProperty("x", "4.5");
        QTest::keyClick(window, Qt::Key_Return);
        for (const char key : QByteArray("a much longer line of words"))
            QTest::keyClick(window, key);
        QTest::keyClick(window, Qt::Key_Return);
        QVERIFY(std::abs(backend.world().objects.value("t").bounds().right()) < 64.0 / 9);
        backend.undo();
        QVERIFY(backend.source().contains("\"one5t\""));
        // A press on a shape doesn't lose it, either.
        QTest::keyClick(window, Qt::Key_Return);
        for (const char key : QByteArray("kept"))
            QTest::keyClick(window, key);
        auto *tool = item(window->contentItem(), "tool-Circle");
        QVERIFY(tool);
        QTest::mouseClick(window, Qt::LeftButton, {}, tool->mapToScene({10, 10}).toPoint());
        QVERIFY2(backend.source().contains("\"kept\"") && backend.source().contains("Circle("), qPrintable(backend.source()));
        backend.undo();
        backend.undo();
        QVERIFY(backend.source().contains("\"one5t\""));
        // A step's length, too, and what it says no to is explained.
        backend.selectStep(2);
        auto *seconds = item(item(window->contentItem(), "stepDuration"), "input");
        QVERIFY(seconds);
        QTRY_VERIFY(seconds->isVisible());
        QTest::mouseClick(window, Qt::LeftButton, {}, seconds->mapToScene({20, 12}).toPoint());
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QSignalSpy said(&backend, &Backend::said);
        for (const char key : QByteArray("-5"))
            QTest::keyClick(window, key);
        QTest::keyClick(window, Qt::Key_Return);
        QCOMPARE(said.size(), 1);
        QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
        QTest::keyClick(window, '3');
        QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier);
        QCOMPARE(backend.duration(), 3.0);
        QVERIFY(seconds->hasActiveFocus());
        QVERIFY2(opened.warnings.isEmpty(), qPrintable(opened.warnings.join('\n')));
    }

    void windowChecksPendingEditsBeforeLeaving() {
        Opened app;
        QVERIFY(app.stage);
        auto *window = app.window;
        auto *leave = window->findChild<QObject *>("leave");
        QVERIFY(leave);
        const QString path = app.dir.filePath("label.py");
        QVERIFY(write(path, "from manim import *\n\n\nclass S(Scene):\n    def construct(self):\n        t = Text(\"a\")\n        self.add(t)\n"));
        app.backend.open(path);
        app.backend.select("t");
        for (auto key : {Qt::Key_N, Qt::Key_O, Qt::Key_Q, Qt::Key_Close}) {
            QTest::keyClick(window, Qt::Key_Return);
            QTRY_VERIFY(window->property("typing").toBool());
            type(window, "pending");
            QVERIFY(!app.backend.dirty());
            if (key == Qt::Key_Close)
                window->close();
            else
                QTest::keyClick(window, key, Qt::ControlModifier);
            QVERIFY(window->isVisible());
            QCOMPARE(app.picker.opens, 0);
            QVERIFY(app.backend.source().contains("\"pending\""));
            QTRY_VERIFY(leave->property("opened").toBool());
            QTest::keyClick(window, Qt::Key_Escape);
            QVERIFY(app.backend.dirty());
            // A save during the exit animation must not resume the cancelled action.
            app.backend.save();
            QTRY_VERIFY(!leave->property("visible").toBool());
            QCOMPARE(app.picker.opens, 0);
            QCOMPARE(app.backend.fileName(), QString("label.py"));
            QVERIFY(window->isVisible());
            app.backend.undo();
            app.backend.save();
            QVERIFY(!app.backend.dirty());
        }

        // Invalid input stays available to correct, even across a close request.
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(window->property("typing").toBool());
        QTest::keyClick(window, Qt::Key_Backspace);
        QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier | Qt::ShiftModifier);
        QCOMPARE(app.picker.saves, 0);
        window->close();
        QVERIFY(window->isVisible());
        QVERIFY(window->property("typing").toBool());
        type(window, "corrected");
        QTest::keyClick(window, Qt::Key_S, Qt::ControlModifier);
        QVERIFY(app.backend.source().contains("\"corrected\""));
        QVERIFY(!app.backend.dirty());
        QVERIFY2(app.warnings.isEmpty(), qPrintable(app.warnings.join('\n')));
    }

    void windowChecksPendingEditsBeforeReloading() {
        Opened app;
        QVERIFY(app.stage);
        auto *window = app.window;
        auto *conflict = window->findChild<QObject *>("conflict");
        QVERIFY(conflict);
        const QString path = app.dir.filePath("label.py");
        const QByteArray original = "from manim import *\n\n\nclass S(Scene):\n    def construct(self):\n        t = Text(\"a\")\n        self.add(t)\n";
        QVERIFY(write(path, original));
        app.backend.open(path);
        app.backend.select("t");
        QTest::keyClick(window, Qt::Key_Return);
        QTRY_VERIFY(window->property("typing").toBool());
        type(window, "pending");
        QVERIFY(!app.backend.dirty());
        QVERIFY(write(path, original + "# elsewhere\n"));
        QTRY_VERIFY(conflict->property("opened").toBool());
        QVERIFY(app.backend.source().contains("\"pending\""));
        QVERIFY(app.backend.dirty());
        // The other editor put the original back, so there is no choice to make.
        QVERIFY(write(path, original));
        QTRY_VERIFY(!conflict->property("visible").toBool());
        QVERIFY(app.backend.source().contains("\"pending\""));
        QVERIFY2(app.warnings.isEmpty(), qPrintable(app.warnings.join('\n')));
    }

    void windowLetsGoOnEscape() {
        Opened opened;
        QVERIFY(opened.stage);
        auto *window = opened.window;
        Backend &backend = opened.backend;
        const QString path = opened.dir.path() + "/d.py";
        QVERIFY(write(path, "from manim import *\n\n\nclass S(Scene):\n    def construct(self):\n        s = Square()\n        self.add(s)\n        self.wait(2)\n"));
        backend.open(path);
        const QString before = backend.source();
        const auto drag = [&](QPoint from, QPoint to) {
            QTest::mousePress(window, Qt::LeftButton, {}, from);
            QTest::mouseMove(window, (from + to) / 2);
            QTest::mouseMove(window, to);
        };
        const QPoint at = opened.at(0, 0), to = opened.at(2.2, 1.3);
        drag(at, to);
        QVERIFY(backend.source() != before);
        // What the hand holds isn't deleted under it.
        QTest::keyClick(window, Qt::Key_Delete);
        QVERIFY(backend.source().contains("Square"));
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(backend.source(), before);
        QCOMPARE(backend.selected(), "s");
        QTest::mouseMove(window, to + QPoint(30, 30));
        QTest::mouseRelease(window, Qt::LeftButton, {}, to + QPoint(30, 30));
        QCOMPARE(backend.source(), before);
        QCOMPARE(backend.selected(), "s");
        // So with a corner, by the key that undoes.
        auto *corner = item(window->contentItem(), "corner11");
        QVERIFY(corner && corner->isVisible());
        const QPoint held = corner->mapToScene({6, 6}).toPoint();
        drag(held, held + QPoint(40, 40));
        QVERIFY(backend.source() != before);
        QTest::keyClick(window, Qt::Key_Z, Qt::ControlModifier);
        QCOMPARE(backend.source(), before);
        QTest::mouseMove(window, held + QPoint(60, 60));
        QTest::mouseRelease(window, Qt::LeftButton, {}, held + QPoint(60, 60));
        QCOMPARE(backend.source(), before);
        // And a step's edge.
        auto *grip = item(window->contentItem(), "grip");
        QVERIFY(grip);
        auto *playhead = item(window->contentItem(), "playhead");
        backend.setTime(2);
        const QPoint edge(playhead->mapToScene({1, 0}).toPoint().x() - 3, grip->mapToScene({0, 20}).toPoint().y());
        drag(edge, edge + QPoint(80, 0));
        QVERIFY(backend.duration() > 2);
        QTest::keyClick(window, Qt::Key_Escape);
        QCOMPARE(backend.duration(), 2.0);
        QTest::mouseRelease(window, Qt::LeftButton, {}, edge + QPoint(80, 0));
        QCOMPARE(backend.source(), before);
        // Also where it only wrote down how long it was, away and back.
        QVERIFY(write(path, "from manim import *\n\n\nclass S(Scene):\n    def construct(self):\n        s = Square()\n        self.play(Create(s))\n"));
        backend.open(path);
        const QString plain = backend.source();
        const QPoint end(playhead->mapToScene({1, 0}).toPoint().x() - 3, edge.y());
        drag(end, end + QPoint(60, 0));
        QTest::mouseMove(window, end);
        QTest::keyClick(window, Qt::Key_Escape);
        QTest::mouseRelease(window, Qt::LeftButton, {}, end);
        QCOMPARE(backend.source(), plain);
        QVERIFY(!backend.dirty());
        // The keys work again.
        QTest::keyClick(window, Qt::Key_8);
        QVERIFY(backend.source().contains("Dot"));
        QVERIFY2(opened.warnings.isEmpty(), qPrintable(opened.warnings.join('\n')));
    }

    void windowGivesTheKeyboardWhereItIsAskedFor() {
        Opened opened;
        QVERIFY(opened.stage);
        auto *window = opened.window;
        Backend &backend = opened.backend;
        window->resize(1200, 780);
        const QString path = opened.dir.path() + "/two.py";
        QVERIFY(write(path, "from manim import *\n\n\nclass A(Scene):\n    def construct(self):\n        t = Text(\"Hello\")\n        self.add(t)\n"
                            "        self.wait(1)\n\n\nclass B(Scene):\n    def construct(self):\n        self.wait(1)\n"));
        backend.open(path);
        auto *scenes = item(window->contentItem(), "scenes");
        QVERIFY(scenes);
        QTRY_VERIFY(scenes->isVisible() && window->width() == 1200);

        // Words picked by a double-click are typed in the code while it is there.
        QTest::keyClick(window, Qt::Key_C);
        auto *editor = item(window->contentItem(), "editor");
        QTRY_VERIFY(editor && editor->isVisible());
        QTest::qWait(50);
        QTest::mouseDClick(window, Qt::LeftButton, {}, opened.at(0, 0));
        QVERIFY(editor->hasActiveFocus());
        QVERIFY(backend.source().contains("Hello"));

        // The list open, a click into the code is for the code.
        QTest::mouseClick(window, Qt::LeftButton, {}, scenes->mapToScene({20, 12}).toPoint());
        QTRY_VERIFY(scenes->hasActiveFocus());
        const QPoint into = editor->mapToScene({200, 160}).toPoint();
        QVERIFY(into.x() > scenes->mapToScene({200, 0}).x());
        QTest::mouseClick(window, Qt::LeftButton, {}, into);
        QTRY_VERIFY(editor->hasActiveFocus());
        QTest::qWait(300);
        QVERIFY(editor->hasActiveFocus());

        // Broken code keeps its scene, and the list says which.
        QTest::keyClick(window, Qt::Key_Home, Qt::ControlModifier);
        QTest::keyClick(window, '(');
        QVERIFY(!backend.problem().isEmpty());
        QMetaObject::invokeMethod(scenes, "activated", Q_ARG(int, 1));
        QCOMPARE(backend.sceneName(), "A");
        QCOMPARE(scenes->property("currentIndex").toInt(), 0);
        QVERIFY2(opened.warnings.isEmpty(), qPrintable(opened.warnings.join('\n')));
    }

    void windowKeepsThingsTogether() {
        Opened opened;
        QVERIFY(opened.stage);
        auto *window = opened.window;
        Backend &backend = opened.backend;
        const QString path = opened.dir.path() + "/tied.py";
        QVERIFY(write(path, "from manim import *\n\n\nclass Tied(Scene):\n    def construct(self):\n        axes = Axes(x_range=[0, 8, 1], y_range=[-2, 2, 1])\n"
                            "        g = axes.plot(lambda x: np.sin(x))\n        dot = Dot().move_to(axes.i2gp(2, g))\n        line = Line(start=[-1, 0, 0], end=[1, 0, 0]).move_to(dot)\n"
                            "        self.add(axes, g, dot, line)\n        self.wait(1)\n"));
        backend.open(path);
        backend.setTime(1);
        const QPointF on = backend.world().objects.value("dot").center();
        // The dot is what one means there, though the line lies over it.
        QTest::mouseClick(window, Qt::LeftButton, {}, opened.at(on.x(), on.y()));
        QCOMPARE(backend.selected(), QString("dot"));
        QTest::mouseClick(window, Qt::LeftButton, Qt::ShiftModifier, opened.at(on.x() + 0.7, on.y()));
        QCOMPARE(backend.selection(), QStringList({"dot", "line"}));
        auto *tie = item(window->contentItem(), "tie");
        auto *turn = item(window->contentItem(), "turnInto");
        QVERIFY(tie && tie->isVisible() && turn && turn->isVisible());
        QCOMPARE(tie->property("text").toString(), QString("Keep line touching g"));
        QCOMPARE(turn->property("text").toString(), QString("Turn dot into line"));
        QTest::keyClick(window, Qt::Key_K);
        QVERIFY(backend.source().contains("line.add_updater("));
        backend.undo();
        QTest::keyClick(window, Qt::Key_I);
        QVERIFY(backend.source().contains("ReplacementTransform(dot, line)"));
        QVERIFY2(opened.warnings.isEmpty(), qPrintable(opened.warnings.join('\n')));
    }

    void windowTakesWhatIsTypedBeforeTheTimeline() {
        Opened app;
        QVERIFY(app.window && app.stage);
        QQuickWindow *window = app.window;
        Backend &backend = app.backend;
        auto part = [&](const QString &name) { return item(window->contentItem(), qPrintable(name)); };
        const auto begin = [&](const QByteArray &body) {
            QFile file(app.dir.filePath(QString("s%1.py").arg(qHash(body))));
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write("from manim import *\n\n\nclass S(Scene):\n    def construct(self):\n" + body);
            file.close();
            backend.open(file.fileName());
            QTest::qWait(50);
        };
        const auto typeIn = [&](const char *field, const char *text) {
            QTRY_VERIFY(part(field));
            item(part(field), "input")->forceActiveFocus();
            QTest::keyClick(window, Qt::Key_A, Qt::ControlModifier);
            type(window, text);
        };
        // The place of a time on the strip, a little below the ruler or on it.
        const auto on = [&](double time, double y) {
            QQuickItem *block = part("steps");
            const double scale = part("timeline")->property("scale_").toDouble();
            return block->parentItem()->mapToScene({part("timeline")->property("inset").toDouble() + time * scale, y}).toPoint();
        };
        const QByteArray three = "        c = Circle(radius=1)\n        self.play(Create(c))\n        self.play(c.animate.move_to([3, 0, 0]))\n        self.wait(1)\n";

        // The value belongs to the moment that was, not the one clicked.
        for (const double y : {12.0, 60.0}) {
            begin(three);
            backend.setAnimating(true);
            backend.setTime(1);
            backend.select("c");
            typeIn("field-radius", "2");
            QTest::mouseClick(window, Qt::LeftButton, {}, on(2.5, y));
            const QString source = backend.source();
            QVERIFY2(source.contains("scale(2)") && source.indexOf("scale(2)") < source.indexOf("move_to([3"), qPrintable(source));
            QVERIFY2(std::abs(backend.time() - (y < 20 ? 2.5 : 3.5)) < 0.05, qPrintable(QString::number(backend.time())));
        }

        // The edge is that of the step under the mouse, also when what was
        // typed puts another before it.
        begin("        c = Circle()\n        self.play(Create(c))\n        d = Dot()\n        self.play(FadeIn(d))\n        self.wait(3)\n");
        backend.setTime(1);
        backend.select("c");
        typeIn("field-x", "2");
        const QPoint edge = on(5, 60) - QPoint(3, 0);
        QTest::mousePress(window, Qt::LeftButton, {}, edge);
        QTest::mouseMove(window, edge + QPoint(100, 0));
        QTest::mouseRelease(window, Qt::LeftButton, {}, edge + QPoint(100, 0));
        QVERIFY2(!backend.source().contains("FadeIn(d), run_time") && !backend.source().contains("self.wait(3)"), qPrintable(backend.source()));

        // And so is the step that is carried off.
        begin("        c = Circle()\n        self.play(Create(c))\n        d = Dot()\n        self.play(FadeIn(d))\n        self.wait(1)\n        self.play(Indicate(d))\n");
        backend.setTime(1);
        backend.select("c");
        typeIn("field-x", "2");
        const QPoint from = on(3.5, 60);
        QTest::mousePress(window, Qt::LeftButton, {}, from);
        const double scale = part("timeline")->property("scale_").toDouble();
        for (int i = 1; i <= 5; ++i)
            QTest::mouseMove(window, from - QPoint(int(i * scale * 0.16), 0));
        QTest::mouseRelease(window, Qt::LeftButton, {}, from - QPoint(int(0.8 * scale), 0));
        backend.setAnimating(false);
        QVERIFY2(backend.source().contains("move_to([2, 0, 0])"), qPrintable(backend.source()));
        QVERIFY2(backend.source().indexOf("Indicate") < backend.source().indexOf("self.wait"), qPrintable(backend.source()));

        // The wheel zooms about the time under the mouse, scrolled or not.
        begin("        self.wait(60)\n");
        QQuickItem *strip = part("strip");
        strip->setProperty("contentX", 1000);
        const QPointF over = strip->mapToScene({300, 50});
        const auto under = [&] { return (strip->property("contentX").toDouble() + 300 - part("timeline")->property("inset").toDouble()) / part("timeline")->property("scale_").toDouble(); };
        const double before = under();
        for (int i = 0; i < 3; ++i) {
            QWheelEvent event(over, window->mapToGlobal(over), {}, {0, 120}, Qt::NoButton, Qt::ControlModifier, Qt::NoScrollPhase, false);
            QCoreApplication::sendEvent(window, &event);
        }
        QVERIFY2(std::abs(under() - before) < 0.05, qPrintable(QString("%1 %2").arg(before).arg(under())));
        QVERIFY2(app.warnings.isEmpty(), qPrintable(app.warnings.join('\n')));
    }
};

QTEST_MAIN(OmanimTests)
#include "omanim_tests.moc"
