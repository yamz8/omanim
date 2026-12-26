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
    write(command, "#!/bin/bash\necho >> '" + directory.toUtf8() + "/calls'\ncat '" + directory.toUtf8()
                       + "/response.json'\n");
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
        // A temp language and theme, so the test never depends on the desktop's.
        QTemporaryDir dir;
        Translator translator(dir.path() + "/language");
        QCoreApplication::installTranslator(&translator);
        Theme theme(dir.path());
        NoPicker picker;
        Manim manim(nullptr, "/nowhere/manim", dir.path() + "/cache");
        Backend backend(&theme, &picker, &manim);
        qmlRegisterType<Stage>("Omanim", 1, 0, "Stage");

        QQmlApplicationEngine engine;
        QStringList warnings;
        connect(&engine, &QQmlEngine::warnings, this, [&](const QList<QQmlError> &errors) {
            for (const auto &error : errors)
                warnings << error.toString();
        });
        engine.rootContext()->setContextProperty("translator", &translator);
        engine.rootContext()->setContextProperty("theme", &theme);
        engine.rootContext()->setContextProperty("backend", &backend);
        engine.load(QUrl("qrc:/Main.qml"));
        QVERIFY(!engine.rootObjects().isEmpty());
        auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().first());
        QVERIFY(window);
        QVERIFY(QTest::qWaitForWindowExposed(window));
        window->requestActivate();
        QVERIFY(QTest::qWaitForWindowActive(window));
        auto *stage = qobject_cast<Stage *>(item(window->contentItem(), "stage"));
        QVERIFY(stage);
        auto at = [&](double x, double y) {
            const QRectF frame = stage->frame();
            const double scale = frame.height() / 8;
            return stage->mapToScene(frame.center() + QPointF(x, -y) * scale).toPoint();
        };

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
        QTest::keyClick(window, 'c');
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
        QCOMPARE(picker.saves, 1);

        QVERIFY2(warnings.isEmpty(), qPrintable(warnings.join('\n')));
        QCoreApplication::removeTranslator(&translator);
    }
};

QTEST_MAIN(OmanimTests)
#include "omanim_tests.moc"
