#include <QJsonDocument>
#include <QProcess>
#include <QTemporaryDir>
#include <QTextCursor>
#include <QTextDocument>
#include <QtTest>
#include <csignal>

#include "backend.h"
#include "cli.h"
#include "theme.h"

namespace {

bool write(const QString &path, const QByteArray &contents) {
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(contents) == contents.size();
}

QByteArray read(const QString &path) {
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? file.readAll() : QByteArray();
}

const QByteArray demo = "from manim import *\n\n\nclass Demo(Scene):\n    def construct(self):\n        a = Circle()\n        self.play(Create(a))\n";

class FakePicker : public FilePicker {
public:
    void openScene(const QString &) override { emit openSelected(QUrl::fromLocalFile(answer)); }
    void save(const QString &path, const QString &) override {
        suggested = path;
        answer.isEmpty() ? emit cancelled() : emit saveSelected(QUrl::fromLocalFile(answer));
    }
    QString answer, suggested;
};

// Stands in for manim: writes a film where Manim would, or fails as it does.
QString fakeManim(const QString &folder, bool works) {
    const QString path = folder + "/manim";
    write(path, works ? "#!/bin/bash\nwhile [ $# -gt 0 ]; do case $1 in --media_dir) m=$2;; --format) f=$2;; -s) f=png;; esac; shift; done\n"
                        "echo 'INFO Animation 0 : Using cached'\nmkdir -p \"$m/videos/scene/480p15\"\nprintf film > \"$m/videos/scene/480p15/film.$f\"\n"
                      : "#!/bin/bash\necho 'Traceback'\necho \"NameError: name 'Circl' is not defined\"\nexit 1\n");
    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
    return path;
}

struct App {
    explicit App(bool works = true)
        : theme(dir.path()), manim(nullptr, fakeManim(dir.path(), works), dir.filePath("cache")), backend(&theme, &picker, &manim),
          said(&backend, &Backend::said) {}
    QTemporaryDir dir;
    Theme theme;
    FakePicker picker;
    Manim manim;
    Backend backend;
    QSignalSpy said;
};

} // namespace

class BackendTests : public QObject {
    Q_OBJECT

private slots:
    void undoIsCleanAgain() {
        App app;
        QVERIFY(!app.backend.dirty());
        app.backend.addObject("Square", {1, 1});
        QVERIFY(app.backend.dirty());
        QCOMPARE(app.backend.selected(), QString("square"));
        app.backend.undo();
        QVERIFY(!app.backend.dirty());
    }

    void savesAndOpens() {
        App app;
        const QString path = app.dir.filePath("work/demo.py");
        QVERIFY(QDir(app.dir.path()).mkpath("work"));
        app.backend.addObject("Text", {});
        QVERIFY(app.backend.setProperty("text", "say \"hi\""));
        app.picker.answer = app.dir.filePath("work/demo");
        app.backend.save();
        QCOMPARE(app.backend.path(), path);
        QVERIFY(read(path).contains("Text(\"say \\\"hi\\\"\""));
        QVERIFY(!app.backend.dirty());
        app.backend.newFile();
        QVERIFY(app.backend.untitled());
        app.backend.open(path);
        QCOMPARE(app.backend.source().toUtf8(), read(path));
    }

    void keepsLineEndingsAndRefusesOtherText() {
        App app;
        const QString path = app.dir.filePath("dos.py");
        QVERIFY(write(path, QByteArray(demo).replace("\n", "\r\n")));
        app.backend.open(path);
        QVERIFY(!app.backend.dirty());
        app.backend.setTime(1);
        app.backend.addWait();
        app.backend.save();
        QCOMPARE(read(path), QByteArray(demo + "        self.wait(1)\n").replace("\n", "\r\n"));
        const QString latin = app.dir.filePath("latin.py");
        QVERIFY(write(latin, "# caf\xe9\n"));
        app.backend.open(latin);
        QCOMPARE(app.backend.path(), path);
        QCOMPARE(app.said.size(), 1);
    }

    void preservesUtf8MarkAndMixedLineEndings() {
        App app;
        const QString path = app.dir.filePath("mixed.py");
        const QByteArray mark = "\xef\xbb\xbf";
        const QByteArray mixed = mark + demo + "        self.wait(2)\r\n";
        QVERIFY(write(path, mixed));
        app.backend.open(path);
        QCOMPARE(app.backend.source().toUtf8(), demo + "        self.wait(2)\n");
        QVERIFY(!app.backend.dirty());
        app.backend.addWait();
        QVERIFY(app.backend.dirty());
        app.backend.undo();
        QVERIFY(!app.backend.dirty());
        app.backend.save();
        QCOMPARE(read(path), mixed);

        // Other editors can change the encoding signature between saves.
        QVERIFY(write(path, demo + "        self.wait(4)\r\n"));
        QTRY_COMPARE(app.backend.duration(), 5.0);
        QVERIFY(!app.backend.dirty());
        QVERIFY(write(path, mark + demo));
        QTRY_COMPARE(app.backend.duration(), 1.0);
        QVERIFY(!app.backend.conflict());
        app.backend.addWait();
        app.backend.save();
        QCOMPARE(read(path), mark + app.backend.source().toUtf8());
        app.backend.newFile();
        app.picker.answer = app.dir.filePath("new.py");
        app.backend.save();
        QCOMPARE(read(app.picker.answer), app.backend.source().toUtf8());
    }

    void followsAnotherEditor() {
        App app;
        const QString path = app.dir.filePath("demo.py");
        QVERIFY(write(path, demo));
        app.backend.open(path);
        QVERIFY(write(path, demo + "        self.wait(4)\n"));
        QTRY_COMPARE(app.backend.duration(), 5.0);
        QVERIFY(!app.backend.dirty());

        // With unsaved work here, neither version is lost.
        app.backend.addWait();
        const QByteArray theirs = demo + "        self.wait(9)\n";
        QVERIFY(write(path, theirs));
        QSignalSpy dismissed(&app.backend, &Backend::saveDismissed);
        app.backend.save();
        QVERIFY(app.backend.conflict());
        QCOMPARE(read(path), theirs);
        QCOMPARE(dismissed.size(), 1);
        // Saving after "Decide later" offers the choice again.
        QSignalSpy changed(&app.backend, &Backend::fileChanged);
        app.backend.save();
        QCOMPARE(changed.size(), 1);
        QCOMPARE(dismissed.size(), 2);
        QCOMPARE(read(path), theirs);
        app.backend.keepMine();
        app.backend.save();
        QCOMPARE(read(path), app.backend.source().toUtf8());
    }

    void keepsMineAfterTheOtherFileDisappears() {
        App app;
        const QString path = app.dir.filePath("scene.py");
        QVERIFY(write(path, demo));
        app.backend.open(path);
        app.backend.addWait();
        QVERIFY(write(path, demo + "# changed\n"));
        app.backend.save();
        QVERIFY(app.backend.conflict());
        QVERIFY(QFile::remove(path));
        app.backend.keepMine();
        QVERIFY(!app.backend.conflict());
        QVERIFY(app.backend.dirty());
        app.backend.save();
        QCOMPARE(read(path), app.backend.source().toUtf8());
        QVERIFY(!app.backend.dirty());

        // The watcher can see the deletion before the user makes a choice.
        app.backend.addWait();
        QVERIFY(write(path, demo));
        app.backend.save();
        QVERIFY(app.backend.conflict());
        QVERIFY(QFile::remove(path));
        QTRY_VERIFY(!app.backend.conflict());
        app.backend.save();
        QCOMPARE(read(path), app.backend.source().toUtf8());
    }

    void asksBeforeReplacingAnUnreadableConflict() {
        App app;
        const QString path = app.dir.filePath("scene.py");
        QVERIFY(write(path, demo));
        app.backend.open(path);
        app.backend.addWait();
        const QByteArray theirs = demo + "# changed\n";
        QVERIFY(write(path, theirs));
        app.backend.save();
        QVERIFY(app.backend.conflict());
        QVERIFY(QFile::setPermissions(path, QFile::WriteOwner));
        // Dismiss the portal the first time. Nothing should be overwritten.
        app.backend.keepMine();
        QCOMPARE(app.picker.suggested, path);
        QVERIFY(app.backend.conflict());
        QVERIFY(app.backend.dirty());
        QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner));
        QCOMPARE(read(path), theirs);
        QVERIFY(QFile::setPermissions(path, QFile::WriteOwner));
        app.picker.answer = path;
        app.backend.keepMine();
        QVERIFY(!app.backend.conflict());
        QVERIFY(!app.backend.dirty());
        QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner));
        QCOMPARE(read(path), app.backend.source().toUtf8());
    }

    void saveAsCanReplaceAnUnreadableFile_data() {
        QTest::addColumn<QByteArray>("replacement");
        QTest::addColumn<bool>("unreadable");
        QTest::newRow("unreadable") << demo << true;
        QTest::newRow("oversized") << QByteArray((4 << 20) + 1, 'x') << false;
        QTest::newRow("invalid UTF-8") << QByteArray("# caf\xe9\n") << false;
    }

    void saveAsCanReplaceAnUnreadableFile() {
        QFETCH(QByteArray, replacement);
        QFETCH(bool, unreadable);
        App app;
        const QString path = app.dir.filePath("demo.py");
        QVERIFY(write(path, demo));
        app.backend.open(path);
        app.backend.addWait();
        QVERIFY(write(path, replacement));
        if (unreadable)
            QVERIFY(QFile::setPermissions(path, QFile::WriteOwner));
        app.backend.save();
        QVERIFY(app.backend.dirty());
        QVERIFY(!app.backend.conflict());
        if (unreadable)
            QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner));
        QCOMPARE(read(path), replacement);

        if (unreadable)
            QVERIFY(QFile::setPermissions(path, QFile::WriteOwner));
        app.said.clear();
        app.picker.answer = path;
        app.backend.saveAs();
        QVERIFY(!app.backend.dirty());
        QVERIFY(app.said.isEmpty());
        if (unreadable)
            QVERIFY(QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner));
        QCOMPARE(read(path), app.backend.source().toUtf8());
    }

    void saveAsStillChecksReadableChanges() {
        App app;
        const QString path = app.dir.filePath("demo.py");
        QVERIFY(write(path, demo));
        app.backend.open(path);
        app.backend.addWait();
        const QByteArray theirs = demo + "# changed elsewhere\n";
        QVERIFY(write(path, theirs));
        app.picker.answer = path;
        app.backend.saveAs();
        QVERIFY(app.backend.conflict());
        QVERIFY(app.backend.dirty());
        QCOMPARE(read(path), theirs);
    }

    void refusesToOverwriteAnOversizedReplacement() {
        App app;
        const QString path = app.dir.filePath("demo.py");
        QVERIFY(write(path, demo));
        app.backend.open(path);
        app.backend.addWait();
        const QByteArray replacement((4 << 20) + 1, 'x');
        QVERIFY(write(path, replacement));
        QSignalSpy dismissed(&app.backend, &Backend::saveDismissed);
        app.backend.save();
        QCOMPARE(read(path), replacement);
        QVERIFY(app.backend.dirty());
        QCOMPARE(dismissed.size(), 1);
        QCOMPARE(app.said.size(), 1);
    }

    void rejectsInvalidTextOnReloadAndSave() {
        App app;
        const QString path = app.dir.filePath("demo.py");
        QVERIFY(write(path, demo));
        app.backend.open(path);
        const QByteArray replacement = "# caf\xe9\n";
        QVERIFY(write(path, replacement));
        QTRY_VERIFY(!app.said.isEmpty());
        QCOMPARE(app.backend.source().toUtf8(), demo);
        app.backend.addWait();
        const QString mine = app.backend.source();
        app.backend.reload();
        QCOMPARE(app.backend.source(), mine);
        QVERIFY(app.backend.dirty());
        app.backend.save();
        QCOMPARE(read(path), replacement);
        QVERIFY(app.backend.dirty());
    }

    void keepingAfterUndoStillHasWorkToSave() {
        App app;
        const QString path = app.dir.filePath("demo.py");
        QVERIFY(write(path, demo));
        app.backend.open(path);
        app.backend.addWait();
        QVERIFY(write(path, demo + "        self.wait(9)\n"));
        app.backend.save();
        QVERIFY(app.backend.conflict());
        app.backend.undo();
        QCOMPARE(app.backend.source().toUtf8(), demo);
        app.backend.keepMine();
        QVERIFY(!app.backend.conflict());
        QVERIFY(app.backend.dirty());
        app.backend.save();
        QCOMPARE(read(path), demo);
        QVERIFY(!app.backend.dirty());
    }

    void refusesWhileTheTextIsBroken() {
        App app;
        const QString path = app.dir.filePath("broken.py");
        QVERIFY(write(path, demo + "        self.play(\n"));
        app.backend.open(path);
        QCOMPARE(app.backend.problemLine(), 8);
        const QString before = app.backend.source();
        app.backend.addObject("Circle", {});
        QCOMPARE(app.backend.source(), before);
        QCOMPARE(app.said.size(), 1);
    }

    void refusesValuesThatArentSizes() {
        App app;
        app.backend.addObject("Circle", {});
        const QString before = app.backend.source();
        QVERIFY(!app.backend.setProperty("radius", "import os"));
        QVERIFY(!app.backend.setProperty("radius", "-2"));
        QCOMPARE(app.backend.source(), before);
        QVERIFY(app.backend.setProperty("radius", "2.5"));
        QCOMPARE(app.backend.world().objects.value("circle").bounds().width(), 5.0);
    }

    void takesFunctionsAsPeopleWriteThem() {
        App app;
        app.backend.addGraph();
        QCOMPARE(app.backend.selected(), QString("graph"));
        QVERIFY(app.backend.setProperty("function", "x^2/4 - cos(x)*pi"));
        QVERIFY(app.backend.source().contains("axes.plot(lambda x: x**2/4 - np.cos(x)*np.pi, color=BLUE)"));
        const QString before = app.backend.source();
        for (const char *bad : {"", "x +", "__import__('os')", "y", "x, color=RED", "x)"})
            QVERIFY2(!app.backend.setProperty("function", bad), bad);
        app.backend.select("axes");
        QVERIFY(app.backend.setProperty("x_range", "0, 4, 0.5"));
        for (const char *bad : {"4, 0", "1", "0, 1, 0", "a, b", "0, 5], y_range=[1, 2"})
            QVERIFY2(!app.backend.setProperty("x_range", bad), bad);
        QVERIFY(app.backend.source().contains("x_range=[0, 4, 0.5]"));
        QVERIFY(app.backend.source() != before);
    }

    void drawsAFunctionWhereItHasValues() {
        App app;
        app.backend.addGraph();
        for (const auto &[function, code] : {std::pair("sqrt(x)", "lambda x: np.sqrt(x), x_range=[0, 5], color"), std::pair("log(x)", "lambda x: np.log(x), x_range=[0.05, 5]"),
                                             std::pair("1/x", "lambda x: 1/x, x_range=[0.34, 5]"), std::pair("arcsin(x)", "lambda x: np.arcsin(x), x_range=[-1, 1]")}) {
            QVERIFY2(app.backend.setProperty("function", function), function);
            QVERIFY2(app.backend.source().contains(code), qPrintable(app.backend.source()));
        }
        QVERIFY(app.backend.setProperty("function", "sin(x)"));
        QVERIFY(app.backend.source().contains("np.sin(x), x_range=[-5, 5]"));
        // One given by hand stays while the function has values on it.
        QVERIFY(app.backend.setProperty("x_range", "1, 3"));
        QVERIFY(app.backend.setProperty("function", "1/x"));
        QVERIFY(app.backend.source().contains("1/x, x_range=[1, 3]"));
        // Nowhere at all is no graph.
        QVERIFY(!app.backend.setProperty("function", "sqrt(-1 - x^2)"));
        app.backend.undo();
        QVERIFY(app.backend.source().contains("np.sin(x), x_range=[1, 3]"));
    }

    void movesAGraphByItsAxes() {
        App app;
        app.backend.addGraph();
        const QPointF axes = app.backend.world().objects.value("axes").center(), graph = app.backend.world().objects.value("graph").center();
        app.backend.nudge(1, 0.5);
        const QPointF by = app.backend.world().objects.value("axes").center() - axes;
        QVERIFY(qAbs(by.x() - 1) < 0.01 && qAbs(by.y() - 0.5) < 0.01);
        const QPointF moved = app.backend.world().objects.value("graph").center() - graph;
        QVERIFY(qAbs(moved.x() - 1) < 0.01 && qAbs(moved.y() - 0.5) < 0.01);
        // Animated, axes take their graph with them, in one play.
        app.backend.select("axes");
        app.backend.setAnimating(true);
        app.backend.nudge(-1, 0);
        QCOMPARE(app.backend.source().count(".animate"), 2);
        QCOMPARE(app.backend.source().count("self.play"), 3);
        app.backend.resize(2);
        QCOMPARE(app.said.size(), 1);
        // Without its axes there is no graph.
        app.backend.removeSelected();
        QVERIFY(!app.backend.source().contains("plot"));
        QVERIFY(app.backend.problem().isEmpty());
    }

    void snapsAndAligns() {
        App app;
        app.backend.addObject("Circle", {-3, 1});
        app.backend.addObject("Square", {2, -1});
        // Near the circle's height, it takes it; out of reach it doesn't.
        app.backend.beginDrag();
        app.backend.dragBy({0.5, 1.95}, 0.1);
        QCOMPARE(app.backend.guides().size(), 1);
        QCOMPARE(app.backend.world().objects.value("square").center(), QPointF(2.5, 1));
        app.backend.dragBy({0.5, 1.8}, 0.1);
        QCOMPARE(app.backend.guides().size(), 0);
        app.backend.dragBy({0.5, 1.95}, 0);
        QCOMPARE(app.backend.world().objects.value("square").center(), QPointF(2.5, 0.95));
        app.backend.endDrag();
        app.backend.undo();
        QCOMPARE(app.backend.world().objects.value("square").center(), QPointF(2, -1));

        app.backend.addObject("Dot", {4, 3});
        app.backend.selectAll();
        QCOMPARE(app.backend.selection().size(), 3);
        app.backend.align("middle");
        const World &world = app.backend.world();
        QVERIFY(qAbs(world.objects.value("circle").center().y() - world.objects.value("dot").center().y()) < 0.011);
        app.backend.spread(true);
        const QRectF a = world.objects.value("circle").bounds(), b = world.objects.value("square").bounds(), c = world.objects.value("dot").bounds();
        QVERIFY(qAbs((b.left() - a.right()) - (c.left() - b.right())) < 0.03);
        app.backend.selectIn({-6, -4}, {-2.9, 4});
        QCOMPARE(app.backend.selection(), QStringList{"circle"});
        app.backend.selectAll();
        app.backend.removeSelected();
        QVERIFY(app.backend.world().objects.isEmpty());
    }

    void resizesTurnedWords() {
        for (const char *made : {"Text(\"some words\")", "MathTypst(\"x^2\")", "Text(\"tiny\", font_size=4)"}) {
            App app;
            start(app, QByteArray("t = ") + made + ".rotate(-15 * DEGREES)\nself.play(Write(t))");
            app.backend.setTime(app.backend.duration());
            app.backend.select("t");
            QSignalSpy said(&app.backend, &Backend::said);
            const double before = app.backend.world().objects.value("t").bounds().width();
            app.backend.resize(1.1);
            QVERIFY2(said.isEmpty(), made);
            QVERIFY2(app.backend.world().objects.value("t").bounds().width() > before * 1.03, qPrintable(app.backend.source()));
            app.backend.resize(1 / 1.1);
            QVERIFY2(said.isEmpty(), made);
        }
    }

    void turnsALineByItsEnds() {
        App app;
        start(app, "l = Line(start=[-1, 0, 0], end=[1, 0, 0])\nself.add(l)\nself.wait(1)");
        app.backend.select("l");
        app.backend.turn(90);
        QVERIFY2(app.backend.source().contains("start=[0, -1, 0], end=[0, 1, 0]"), qPrintable(app.backend.source()));
        QCOMPARE(app.backend.properties().value("ends").toList().size(), 2);
        for (int i = 0; i < 24; ++i)
            app.backend.turn(15);
        const QRectF box = app.backend.world().objects.value("l").bounds();
        QVERIFY(std::abs(box.height() - 2) < 0.02 && box.width() < 0.02);
    }

    void opensALongFilmAtOnce() {
        QByteArray body;
        for (int i = 0; i < 300; ++i)
            body += "c" + QByteArray::number(i) + " = Circle()\nself.play(Create(c" + QByteArray::number(i) + "))\nself.play(FadeOut(c" + QByteArray::number(i) + "))\n";
        App app;
        start(app, body);
        QElapsedTimer timer;
        timer.start();
        app.backend.showWork();
        // A sixth of a second; asking for every step took ten.
        const qint64 took = timer.elapsed();
        QVERIFY2(took < 6000, qPrintable(QString::number(took)));
        QCOMPARE(app.backend.time(), app.backend.duration() - 1);
    }

    void showsAllThatIsTyped() {
        App app;
        start(app, "t = Text(\"a\")\nself.play(Write(t))");
        app.backend.setTime(app.backend.duration());
        app.backend.select("t");
        // Longer to write than what was there, it is still seen written out.
        app.backend.draft("text", "The slope of a wave");
        const double typed = app.backend.world().objects.value("t").bounds().width();
        QVERIFY(app.backend.setProperty("text", "The slope of a wave"));
        app.backend.setTime(app.backend.duration());
        QCOMPARE(typed, app.backend.world().objects.value("t").bounds().width());
    }

    void showsNoFilmOfAnotherFile() {
        App app;
        start(app, "self.wait(1)");
        QSignalSpy ready(&app.manim, &Manim::previewReady);
        app.backend.preview();
        QVERIFY(app.manim.previewing());
        app.backend.newFile();
        QVERIFY(!app.manim.running());
        QTest::qWait(300);
        QCOMPARE(ready.size(), 0);
        app.backend.preview();
        QTRY_COMPARE(ready.size(), 1);
    }

    void addsWhereItCanBeSeen() {
        App app;
        start(app, "t = Text(\"a sentence as long as this\")\nself.add(t)\nself.wait(1)");
        app.backend.addNear("MathTypst", {0, 0});
        const auto box = [&](const QString &name) { return app.backend.world().objects.value(name).bounds(); };
        QVERIFY2(!box(app.backend.selected()).intersects(box("t")), qPrintable(app.backend.source()));
        // However many there are, none hides another.
        QList<QPointF> at;
        for (int i = 0; i < 14; ++i) {
            app.backend.addInSpace("Circle");
            const QPointF middle = app.backend.world().objects.value(app.backend.selected()).center();
            for (const QPointF &each : std::as_const(at))
                QVERIFY2(QLineF(each, middle).length() > 0.2, qPrintable(QString::number(i)));
            at << middle;
        }
    }

    void tiesALineToAGraphByItsPoint() {
        App app;
        start(app, "axes = Axes()\ngraph = axes.plot(lambda x: x ** 2 / 4)\nline = Line(start=[-1, 0, 0], end=[1, 0, 0])\n"
                   "dot = Dot(axes.i2gp(2, graph))\nself.add(axes, graph, line, dot)\nself.wait(1)");
        app.backend.select("line");
        app.backend.toggle("graph");
        const QString before = app.backend.source();
        app.backend.tie();
        QVERIFY2(app.backend.source() != before && app.backend.world().updaters.contains("line"), qPrintable(app.backend.source()));
    }

    void movesOneEndOfALine() {
        App app;
        app.backend.addObject("Line", {0, 0});
        app.backend.beginDrag();
        app.backend.dragLineEnd(true, {2, 2}, 0.1);
        app.backend.dragLineEnd(true, {3, 0.05}, 0.1);
        app.backend.endDrag();
        QVERIFY(app.backend.source().contains("start=[-1, 0, 0], end=[3, 0, 0]"));
        app.backend.undo();
        QVERIFY(app.backend.source().contains("end=[1, 0, 0]"));
        app.backend.turn(15);
        // Turned, it can still be taken by its ends.
        QVERIFY(app.backend.properties().contains("ends"));
        app.backend.beginDrag();
        app.backend.dragLineEnd(true, {2, 2}, 0.1);
        app.backend.endDrag();
        QVERIFY2(app.backend.source().contains("end=[2, 2, 0]"), qPrintable(app.backend.source()));
    }

    void playsToTheEnd() {
        App app;
        app.backend.togglePlaying();
        app.backend.advance(0.5);
        QCOMPARE(app.backend.time(), 0.5);
        app.backend.advance(5);
        QCOMPARE(app.backend.time(), 1.0);
        QVERIFY(!app.backend.playing());
    }

    void previewsAndExports() {
        App app;
        QSignalSpy ready(&app.manim, &Manim::previewReady), exported(&app.manim, &Manim::exported);
        app.backend.preview();
        QVERIFY(app.manim.running());
        QTRY_COMPARE(ready.size(), 1);
        QCOMPARE(read(ready[0][0].toString()), QByteArray("film"));

        app.picker.answer = app.dir.filePath("out");
        app.backend.exportDialog("gif", "h");
        QVERIFY(app.picker.suggested.endsWith("/MyScene.gif"));
        QTRY_COMPARE(exported.size(), 1);
        QCOMPARE(read(app.dir.filePath("out.gif")), QByteArray("film"));
        // A name with the suffix added is one the dialog never asked about.
        app.backend.exportDialog("gif", "h");
        QVERIFY(!app.manim.running());
        QVERIFY(app.said.last()[0].toString().contains("out.gif"));
    }

    void previewsKeepTheirOwnScriptAndFilm() {
        QTemporaryDir dir;
        const QString command = dir.filePath("manim"), cache = dir.filePath("cache");
        // Stand in for the renderer with a film that identifies its script.
        QVERIFY(write(command, "#!/bin/bash\nset -e\n"
                               "while [[ $1 != --media_dir ]]; do shift; done\n"
                               "mkdir -p \"$2\"\ncp \"${@: -2:1}\" \"$2/film.mp4\"\n"));
        QVERIFY(QFile::setPermissions(command, QFile::ReadOwner | QFile::ExeOwner));
        Manim first(nullptr, command, cache), second(nullptr, command, cache);
        QSignalSpy one(&first, &Manim::previewReady), two(&second, &Manim::previewReady);
        Manim::Job job;
        job.scene = "Demo";
        job.folder = dir.path();
        job.source = "first";
        first.render(job);
        job.source = "other";
        second.render(job);
        QTRY_COMPARE(one.size(), 1);
        QTRY_COMPARE(two.size(), 1);
        const QString preview = one.first().first().toString();
        QCOMPARE(read(preview), QByteArray("first"));
        QCOMPARE(read(two.first().first().toString()), QByteArray("other"));

        // A later export in the second window must leave the first preview playable.
        QSignalSpy exported(&second, &Manim::exported);
        job.output = dir.filePath("out.mp4");
        second.render(job);
        QTRY_COMPARE(exported.size(), 1);
        QCOMPARE(read(job.output), QByteArray("other"));
        QCOMPARE(read(preview), QByteArray("first"));
    }

    void renderNamesTheLineAndDoesNotShadow() {
        QTemporaryDir dir;
        const QString command = dir.filePath("manim"), cache = dir.filePath("cache");
        const QString sceneDir = dir.filePath("my scene");
        QVERIFY(QDir().mkpath(sceneDir));
        QVERIFY(write(command, "#!/bin/bash\nset -e\n"
                               "script=\"${@: -2:1}\"\n"
                               "run=$(dirname \"$script\")\n"
                               "printf '%s' \"$PYTHONPATH\" > \"$(dirname \"$0\")/pythonpath\"\n"
                               "cp \"$run/sitecustomize.py\" \"$(dirname \"$0\")/hook.py\"\n"
                               "echo 'Traceback (most recent call last):'\n"
                               "echo '  File \"/cache/run/scene.py\", line 5, in construct'\n"
                               "echo \"NameError: name 'missing' is not defined\"\n"
                               "exit 1\n"));
        QVERIFY(QFile::setPermissions(command, QFile::ReadOwner | QFile::ExeOwner));
        Manim manim(nullptr, command, cache);
        QSignalSpy failed(&manim, &Manim::failed);
        Manim::Job job;
        job.scene = "Demo";
        job.folder = sceneDir;
        job.source = "from manim import *\n";
        job.output = dir.filePath("out.mp4");
        manim.render(job);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(manim.error(), QString("line 5: NameError: name 'missing' is not defined"));
        QVERIFY(manim.log().contains("Traceback"));
        const QString pythonPath = QString::fromUtf8(read(dir.filePath("pythonpath")));
        QVERIFY2(!pythonPath.split(':').contains(sceneDir), qPrintable(pythonPath));
        const QString hook = QString::fromUtf8(read(dir.filePath("hook.py")));
        QVERIFY(hook.contains("sys.path.append("));
        QVERIFY(hook.contains(sceneDir));
        QVERIFY(hook.contains("\""));
    }

    void renderNamesTheLineInManimsOwnTraceback() {
        // Manim frames its tracebacks, and calls back into a scene.py of its own.
        QTemporaryDir dir;
        const QString command = dir.filePath("manim");
        QVERIFY(write(command, QString::fromUtf8("#!/bin/bash\n"
                               "echo '│ /cache/a5eb/run-omuFym/scene.py:8 in construct      │'\n"
                               "echo '│ /site-packages/manim/scene/scene.py:320 in play     │'\n"
                               "echo \"NameError: name 'nope' is not defined\"\n"
                               "exit 1\n").toUtf8()));
        QVERIFY(QFile::setPermissions(command, QFile::ReadOwner | QFile::ExeOwner));
        Manim manim(nullptr, command, dir.filePath("cache"));
        QSignalSpy failed(&manim, &Manim::failed);
        Manim::Job job;
        job.scene = "Demo";
        job.folder = dir.path();
        job.source = "from manim import *\n";
        job.output = dir.filePath("out.mp4");
        manim.render(job);
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(manim.error(), QString("line 8: NameError: name 'nope' is not defined"));
    }

    void renderPrintsTheTraceback() {
        QTemporaryDir dir;
        const QString fake = dir.filePath("manim");
        QVERIFY(write(fake, "#!/bin/bash\n"
                            "echo 'Traceback (most recent call last):'\n"
                            "echo '  File \"/tmp/run/scene.py\", line 4, in construct'\n"
                            "echo 'ValueError: nope'\n"
                            "exit 1\n"));
        QVERIFY(QFile::setPermissions(fake, QFile::ReadOwner | QFile::ExeOwner));
        QVERIFY(write(dir.filePath("scene.py"), demo));
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("OMANIM_MANIM", fake);
        env.insert("XDG_CACHE_HOME", dir.filePath("cache"));
        QProcess command;
        command.setProcessEnvironment(env);
        command.setProgram(QCoreApplication::applicationDirPath() + "/omanim");
        command.setArguments({"render", dir.filePath("scene.py"), "-o", dir.filePath("out.mp4")});
        command.start();
        QVERIFY(command.waitForFinished(15000));
        QCOMPARE(command.exitCode(), 1);
        const QString err = QString::fromUtf8(command.readAllStandardError());
        QVERIFY2(err.contains("Traceback"), qPrintable(err));
        QVERIFY(err.contains("line 4: ValueError: nope"));
    }

    void passesTheFrameRate() {
        QTemporaryDir dir;
        const QString command = dir.filePath("manim"), cache = dir.filePath("cache");
        QVERIFY(write(command, "#!/bin/bash\nset -e\nprintf '%s\\n' \"$@\" > \"$(dirname \"$0\")/args\"\n"
                               "while [[ $1 != --media_dir ]]; do shift; done\nmkdir -p \"$2\"\nprintf film > \"$2/film.mp4\"\n"));
        QVERIFY(QFile::setPermissions(command, QFile::ReadOwner | QFile::ExeOwner));
        Manim manim(nullptr, command, cache);
        QSignalSpy exported(&manim, &Manim::exported);
        Manim::Job job;
        job.scene = "Demo";
        job.folder = dir.path();
        job.source = "from manim import *\n";
        job.output = dir.filePath("out.mp4");
        job.fps = 30;
        manim.render(job);
        QTRY_COMPARE(exported.size(), 1);
        QVERIFY(QString::fromUtf8(read(dir.filePath("args"))).contains("--fps\n30"));
        QCOMPARE(Cli::run({"render", "x.py", "--fps", "0"}), 1);
    }

    void saysWhatManimSaid() {
        App app(false);
        QSignalSpy failed(&app.manim, &Manim::failed);
        app.backend.preview();
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(app.manim.error(), QString("NameError: name 'Circl' is not defined"));
        QVERIFY(!app.manim.running());
    }

    void commandsNeedNoWindow() {
        QTemporaryDir dir;
        QVERIFY(write(dir.filePath("demo.py"), demo));
        QVERIFY(Cli::handles({"frame", "x"}));
        QVERIFY(!Cli::handles({"demo.py"}));
        QCOMPARE(Cli::run({"check", dir.filePath("demo.py"), "--json"}), 0);
        QCOMPARE(Cli::run({"check", dir.filePath("none.py")}), 1);
        QCOMPARE(Cli::run({"frame", dir.filePath("demo.py"), "--at", "1", "-o", dir.filePath("a.png")}), 0);
        const QImage image(dir.filePath("a.png"));
        QCOMPARE(image.size(), QSize(1920, 1080));
        QCOMPARE(Cli::run({"frame", dir.filePath("demo.py"), "--quality", "l", "--at", "1", "-o", dir.filePath("low.png")}), 0);
        QCOMPARE(QImage(dir.filePath("low.png")).size(), QSize(854, 480));
        // The circle's edge, a unit right of the middle, in Manim's red.
        QCOMPARE(image.pixelColor(960 + 135, 540), QColor("#FC6255"));
        QCOMPARE(image.pixelColor(960, 540), QColor(Qt::black));
    }

    void neverExportsOverTheSource() {
        App app;
        const QString path = app.dir.filePath("scene.py");
        const QString alias = app.dir.filePath("scene.png");
        QVERIFY(write(path, demo));
        QVERIFY(QFile::link(path, alias));
        QCOMPARE(Cli::run({"frame", path, "-o", alias}), 1);
        QCOMPARE(read(path), demo);
        app.backend.open(path);
        app.picker.answer = alias;
        app.backend.exportDialog("png", "h");
        QVERIFY(!app.manim.running());
        QVERIFY(!app.said.isEmpty());
        QCOMPARE(read(path), demo);
    }

    void exportsAfterTheSceneWasMoved() {
        App app;
        const QString path = app.dir.filePath("scene.py");
        QVERIFY(write(path, demo));
        app.backend.open(path);
        QVERIFY(QFile::rename(path, app.dir.filePath("moved.py")));
        QSignalSpy exported(&app.manim, &Manim::exported);
        app.picker.answer = app.dir.filePath("out.mp4");
        app.backend.exportDialog("mp4", "l");
        QTRY_COMPARE(exported.size(), 1);
        QCOMPARE(read(app.picker.answer), QByteArray("film"));
        QVERIFY(!QFileInfo::exists(path));
    }

    void commandsReadPipes() {
        QProcess command;
        command.start(QCoreApplication::applicationDirPath() + "/omanim", {"check", "/dev/stdin", "--json"});
        QVERIFY(command.waitForStarted());
        QCOMPARE(command.write(demo), demo.size());
        command.closeWriteChannel();
        QVERIFY(command.waitForFinished());
        QCOMPARE(command.exitStatus(), QProcess::NormalExit);
        QCOMPARE(command.exitCode(), 0);
        QCOMPARE(QJsonDocument::fromJson(command.readAllStandardOutput())["scene"].toString(), QString("Demo"));
    }

    void interruptedRendersReleaseTheirCache() {
        QTemporaryDir dir;
        const QString path = dir.filePath("scene.py"), tool = dir.filePath("manim");
        QVERIFY(write(path, demo));
        // Wait on the parent's pipe so the renderer exits even after a crash.
        QVERIFY(write(tool, "#!/bin/bash\necho \"${@: -2:1}\" > \"$1.ready\"\nexec cat >/dev/null\n"));
        QVERIFY(QFile::setPermissions(tool, QFile::ReadOwner | QFile::ExeOwner));
        auto env = QProcessEnvironment::systemEnvironment();
        env.insert("XDG_CACHE_HOME", dir.path());
        env.insert("OMANIM_MANIM", tool);
        const QString ready = dir.filePath("render.ready");
        QProcess command;
        command.setProcessEnvironment(env);
        command.setProgram(QCoreApplication::applicationDirPath() + "/omanim");
        command.setArguments({"render", path, "-o", dir.filePath("out.mp4")});
        command.start();
        QTRY_VERIFY(!read(ready).isEmpty());
        const QString abandoned = QFileInfo(QString::fromUtf8(read(ready)).trimmed()).absolutePath();
        QVERIFY(QFile::remove(ready));
        command.kill();
        QVERIFY(command.waitForFinished());
        QVERIFY(QFileInfo::exists(abandoned));

        command.start();
        QTRY_VERIFY(!read(ready).isEmpty());
        const QString active = QFileInfo(QString::fromUtf8(read(ready)).trimmed()).absolutePath();
        QVERIFY(!QFileInfo::exists(abandoned));
        QVERIFY(QFileInfo::exists(active));
        const auto pid = command.processId();
        QVERIFY(pid > 0);
        QCOMPARE(::kill(pid, SIGINT), 0);
        QVERIFY(command.waitForFinished());
        QCOMPARE(command.exitStatus(), QProcess::NormalExit);
        QCOMPARE(command.exitCode(), 1);
        QVERIFY(command.readAllStandardError().contains("render interrupted"));
        QVERIFY(!QFileInfo::exists(active));
        QVERIFY(!QFileInfo::exists(dir.filePath("out.mp4")));
    }

    void anUnknownOptionIsNotASecondFile() {
        QProcess command;
        command.start(QCoreApplication::applicationDirPath() + "/omanim", {"render", "scene.py", "--nope", "30"});
        QVERIFY(command.waitForFinished());
        QCOMPARE(command.exitCode(), 1);
        const QString err = QString::fromUtf8(command.readAllStandardError());
        QVERIFY2(err.contains("unknown option --nope"), qPrintable(err));
        QVERIFY(!err.contains("one file at a time"));
    }

    void checkSaysWhyAndWarnsPastTheEnd() {
        QTemporaryDir dir;
        const QString path = dir.filePath("scene.py");
        QVERIFY(write(path, "from manim import *\n\nclass Demo(Scene):\n    def construct(self):\n        slope = DecimalNumber(0)\n        self.wait(1)\n"));
        QProcess check;
        check.start(QCoreApplication::applicationDirPath() + "/omanim", {"check", path, "--json"});
        QVERIFY(check.waitForFinished());
        QCOMPARE(check.exitCode(), 0);
        const QJsonObject json = QJsonDocument::fromJson(check.readAllStandardOutput()).object();
        QVERIFY(json["durationComplete"].toBool());
        QCOMPARE(json["stepsOnlyManimShows"].toInt(), 1);
        QCOMPARE(json["steps"].toArray().first().toObject()["why"].toString(), QString("unknown call DecimalNumber"));
        const QString png = dir.filePath("frame.png");
        QProcess frame;
        frame.start(QCoreApplication::applicationDirPath() + "/omanim", {"frame", path, "--at", "99", "-o", png});
        QVERIFY(frame.waitForFinished());
        QCOMPARE(frame.exitCode(), 0);
        QVERIFY(QString::fromUtf8(frame.readAllStandardError()).contains("past the end"));
        QVERIFY(QFileInfo(png).size() > 0);
    }

    void commandsRejectInvalidInput() {
        QTemporaryDir dir;
        const QString path = dir.filePath("scene.py"), output = dir.filePath("out.png");
        QVERIFY(write(path, demo + "# caf\xe9\n"));
        QCOMPARE(Cli::run({"check", path}), 1);
        QVERIFY(write(path, demo));
        for (const QString &time : QStringList{"nan", "inf", "-1"})
            QCOMPARE(Cli::run({"frame", path, "--at", time, "-o", output}), 1);
        QVERIFY(!QFileInfo::exists(output));
    }

    // A scene on disk, opened.
    static void start(App &app, const QByteArray &body) {
        QByteArray text = "from manim import *\n\n\nclass Demo(Scene):\n    def construct(self):\n";
        for (const QByteArray &line : body.split('\n'))
            text += "        " + line + '\n';
        QVERIFY(write(app.dir.filePath("scene.py"), text));
        app.backend.open(app.dir.filePath("scene.py"));
    }

    void staysAtTheEndOfAStepThatGrows() {
        App app;
        app.backend.addObject("Text", {0, 0});
        QCOMPARE(app.backend.time(), 1.0);
        // Fifteen letters take Manim's Write two seconds.
        QVERIFY(app.backend.setProperty("text", "A long line of text"));
        QCOMPARE(app.backend.time(), 2.0);
        app.backend.setStepDuration(int(app.backend.timeline().first().toMap().value("step").toInt()), 5, false);
        QCOMPARE(app.backend.time(), 5.0);
    }

    void placesByNumber() {
        App app;
        start(app, "a = Circle().move_to([1, 1, 0])\nself.add(a)\nself.wait()");
        app.backend.select("a");
        QVERIFY(app.backend.setProperty("x", "-2.5"));
        QVERIFY(app.backend.source().contains("move_to([-2.5, 1, 0])"));
        QVERIFY(!app.backend.setProperty("y", "up"));
        QCOMPARE(app.said.size(), 1);
    }

    void nudgesAsOneChange() {
        App app;
        start(app, "a = Circle().move_to([0, 0, 0])\nself.add(a)\nself.wait()");
        app.backend.select("a");
        for (int i = 0; i < 5; ++i)
            app.backend.nudge(0.1, 0);
        QVERIFY(app.backend.source().contains("move_to([0.5, 0, 0])"));
        app.backend.undo();
        QVERIFY(app.backend.source().contains("move_to([0, 0, 0])"));
        app.backend.nudge(1, 0);
        QVERIFY(app.backend.source().contains("move_to([1, 0, 0])"));
        app.backend.undo();
        QVERIFY(!app.backend.canUndo());
    }

    void undoStopsAtTheLastSave() {
        App app;
        start(app, "a = Circle().move_to([0, 0, 0])\nself.add(a)");
        app.backend.select("a");
        app.backend.nudge(1, 0);
        app.backend.save();
        app.backend.nudge(1, 0);
        QVERIFY(app.backend.dirty());
        app.backend.undo();
        QCOMPARE(app.backend.source().toUtf8(), read(app.backend.path()));
        QVERIFY(!app.backend.dirty());

        QTextCursor cursor(app.backend.findChild<QTextDocument *>());
        cursor.movePosition(QTextCursor::End);
        cursor.insertText("# one");
        app.backend.save();
        cursor.insertText(" two");
        QVERIFY(app.backend.dirty());
        app.backend.undo();
        QCOMPARE(app.backend.source().toUtf8(), read(app.backend.path()));
        QVERIFY(!app.backend.dirty());
    }

    void dragsADotAlongACurve() {
        App app;
        start(app, "ring = Circle(radius=2)\ndot = Dot().move_to([1, 1, 0])\nself.add(ring, dot)\nself.wait()");
        app.backend.setTime(1);
        app.backend.select("dot");
        QVERIFY(!app.backend.properties().contains("rider"));
        app.backend.beginDrag();
        app.backend.dragBy({0.9, -0.95}, 0.2);
        app.backend.endDrag();
        const QPointF on = app.backend.world().objects.value("dot").center();
        QVERIFY(qAbs(std::hypot(on.x(), on.y()) - 2) < 0.01);
        QCOMPARE(app.backend.properties().value("path").toString(), QString("ring"));
        app.backend.setAnimating(true);
        app.backend.beginDrag();
        app.backend.dragBy(QPointF(0.05, 1.9) - on, 0.2);
        app.backend.dragBy(QPointF(0, 1.95) - on, 0.2);
        app.backend.endDrag();
        QVERIFY2(app.backend.source().contains("self.play(MoveAlongPath(dot, ring, rate_func=lambda t: "), qPrintable(app.backend.source()));
        QVERIFY(app.backend.properties().value("correcting").toBool());
        // One undo takes all of the drag back.
        const QString rode = app.backend.source();
        app.backend.undo();
        QVERIFY(!app.backend.source().contains("self.play"));
        app.backend.redo();
        QCOMPARE(app.backend.source(), rode);
        app.backend.setTime(app.backend.duration());
        app.backend.startMove();
        app.backend.nudge(1, 0);
        app.backend.nudge(1, 0);
        QCOMPARE(app.backend.source().count("self.play"), 2);
        QVERIFY(app.said.isEmpty());
    }

    void joinsWhatIsAtThePlayhead() {
        App app;
        start(app, "a = Circle()\nb = Square()\nself.add(a, b)\nself.play(a.animate.shift(UP))\nself.play(b.animate.shift(UP), run_time=3)");
        app.backend.setTime(4);
        app.backend.select("b");
        app.backend.joinPrevious();
        QCOMPARE(app.backend.source().count("self.play"), 1);
        QCOMPARE(app.backend.selected(), QString("b"));
        QCOMPARE(app.backend.time(), app.backend.duration());
    }

    void findsRoomForWhatIsAdded() {
        App app;
        app.backend.addInSpace("Circle");
        QVERIFY(app.backend.source().contains("move_to([0, 0, 0])"));
        app.backend.addGraph();
        for (int i = 0; i < 4; ++i)
            app.backend.addInSpace("Text");
        const World &world = app.backend.world();
        for (int i = 1; i < world.shown.size(); ++i)
            for (int j = 0; j < i; ++j) {
                const Object a = world.objects.value(world.shown[i]), b = world.objects.value(world.shown[j]);
                if (a.kind == "Text" && b.kind == "Text")
                    QVERIFY(!a.bounds().intersects(b.bounds()));
            }
    }

    void duplicatesAndPicksTheCopy() {
        App app;
        start(app, "a = Circle().move_to([1, 1, 0])\nself.add(a)\nself.wait()");
        app.backend.select("a");
        app.backend.duplicate();
        QCOMPARE(app.backend.selection(), QStringList{"a2"});
        QVERIFY(app.backend.source().contains("a2 = Circle().move_to([1.5, 0.5, 0])"));
    }

    void undoGoesBackToWhereItWas() {
        App app;
        start(app, "a = Triangle()\nself.play(Create(a))\nb = Square()\nself.play(Create(b))\nself.wait()");
        app.backend.setTime(2);
        app.backend.selectStep(3);
        app.backend.moveStep(-1);
        QCOMPARE(app.backend.time(), 0.0);
        app.backend.undo();
        QCOMPARE(app.backend.selectedStep(), 3);
        QCOMPARE(app.backend.time(), 2.0);
        app.backend.redo();
        QCOMPARE(app.backend.selectedStep(), 1);
        app.backend.undo();
        app.backend.joinPrevious();
        app.backend.undo();
        app.backend.removeSelected();
        // The step that was picked, and what it brought in is there at once.
        QVERIFY2(app.backend.source().contains("self.play(Create(a))") && app.backend.source().contains("self.add(b)"), qPrintable(app.backend.source()));
        // A refused move picks nothing, so Delete still means the object.
        app.backend.setTime(1);
        app.backend.select("a");
        app.backend.moveStep(-1);
        QCOMPARE(app.backend.selectedStep(), -1);
        QCOMPARE(app.backend.selected(), QString("a"));
    }

    void aStepDoesNotMoveAboveWhatItNeeds() {
        // The loop hides that moving the circle's entrance after it breaks the file.
        App app;
        const QString body = "a = Circle().shift(LEFT * 3)\nself.play(Create(a))\nfor k in range(2):\n    self.play(a.animate.shift(UP * 0.5))\nc = Square().shift(RIGHT * 3)\nself.play(Create(c))\nself.wait()";
        start(app, body.toUtf8());
        app.backend.selectStep(1);
        app.backend.moveStep(1);
        // Its entrance may go later, but not the line that makes it.
        const QString source = app.backend.source();
        QVERIFY2(source.indexOf("a = Circle") < source.indexOf("for k"), qPrintable(source));
    }

    void whatItTurnedIntoOutlivesTheTurning() {
        for (const bool step : {false, true}) {
            App app;
            app.backend.addObject("Circle", {-2, 0});
            app.backend.addObject("Square", {2, 0});
            app.backend.select("circle");
            app.backend.toggle("square");
            app.backend.turnInto();
            QVERIFY2(app.backend.source().contains("ReplacementTransform(circle, square)"), qPrintable(app.backend.source()));
            if (step) {
                for (const QVariant &each : app.backend.timeline())
                    if (each.toMap().value("animations").toList().value(0).toMap().value("what").toString().contains("ReplacementTransform"))
                        app.backend.selectStep(each.toMap().value("step").toInt());
                QVERIFY(app.backend.selectedStep() >= 0);
            } else {
                app.backend.setTime(1);
                app.backend.select("circle");
            }
            app.backend.removeSelected();
            const QString source = app.backend.source();
            QVERIFY2(!source.contains("ReplacementTransform"), qPrintable(source));
            QVERIFY2(source.contains(step ? "self.add(square)" : "Create(square)"), qPrintable(source));
        }
    }

    void nothingTurnsIntoALineKeptBetweenTwo() {
        App app;
        app.backend.addObject("Square", {-3, 0});
        app.backend.addObject("Circle", {3, 0});
        app.backend.addObject("Line", {0, 2});
        app.backend.select("line");
        app.backend.toggle("square");
        app.backend.toggle("circle");
        app.backend.tie();
        QVERIFY2(app.backend.source().contains("put_start_and_end_on"), qPrintable(app.backend.source()));
        app.backend.addObject("Text", {0, -2});
        const QString before = app.backend.source();
        app.backend.select("text");
        app.backend.toggle("line");
        app.backend.turnInto();
        QCOMPARE(app.backend.source(), before);
    }

    void theStepPickedStaysPicked() {
        App app;
        start(app, "a = Circle()\nself.play(Create(a))\nself.wait(2)");
        app.backend.selectStep(2);
        app.backend.setTime(0);
        app.backend.addObject("Square", {0, 0});
        const int last = app.backend.timeline().last().toMap().value("step").toInt();
        app.backend.selectStep(last);
        QVERIFY(app.backend.setProperty("x", "1") || app.backend.selectedStep() == last);
        app.backend.setStepDuration(last, 3, false);
        QCOMPARE(app.backend.selectedStep(), last);
        app.backend.removeSelected();
        QVERIFY(!app.backend.source().contains("self.wait"));
        QVERIFY(app.backend.source().contains("a = Circle()"));
    }

    void aRefusedDragIsNoChange() {
        App app;
        start(app, "r = Circle(radius=2)\nd = Dot().move_to([2, 0, 0])\nself.add(r, d)\nself.wait()");
        app.backend.setTime(1);
        app.backend.select("d");
        app.backend.follow();
        const QString rode = app.backend.source();
        app.backend.beginDrag();
        app.backend.dragBy({-2, 0.2}, 0.1);
        app.backend.dragBy({-2, 2}, 0.1);
        app.backend.endDrag();
        QVERIFY(app.backend.source() != rode);
        app.backend.undo();
        QCOMPARE(app.backend.source(), rode);
        app.backend.nudge(1, 0);
        app.backend.setAnimating(true);
        app.backend.nudge(1, 0);
        app.backend.startMove();
        app.backend.nudge(1, 0);
        app.backend.undo();
        QCOMPARE(app.backend.source().count("self.play"), 2);
        app.backend.undo();
        QCOMPARE(app.backend.source(), rode);
    }

    void aDragFromTheEndOfARideGoesOnFromIt() {
        App app;
        start(app, "r = Circle(radius=2)\nd = Dot().move_to([2, 0, 0])\nself.add(r, d)\nself.wait()");
        app.backend.setTime(1);
        app.backend.select("d");
        app.backend.follow();
        const QString rode = app.backend.source();
        app.backend.setAnimating(true);
        // Off the ring and back on it: the ride is corrected, nothing added.
        app.backend.beginDrag();
        app.backend.dragBy({-1, 1}, 0.1);
        app.backend.dragBy({-4, 0}, 0.1);
        app.backend.endDrag();
        QCOMPARE(app.backend.source().count("self.play"), 1);
        QVERIFY2(app.backend.source().contains("0.5 * smooth(t)"), qPrintable(app.backend.source()));
        app.backend.undo();
        QCOMPARE(app.backend.source(), rode);
        // Off it: the next move, and the ride is as it was.
        app.backend.beginDrag();
        app.backend.dragBy({-0.1, 0}, 0.2);
        app.backend.dragBy({3, 1}, 0.1);
        app.backend.endDrag();
        QVERIFY(app.backend.source().startsWith(rode.trimmed()));
        QCOMPARE(app.backend.source().count("self.play"), 2);
        app.backend.undo();
        QCOMPARE(app.backend.source(), rode);
    }

    void takesFunctionsFromPaper_data() {
        QTest::addColumn<QString>("typed");
        QTest::addColumn<QString>("code");
        const QList<QPair<QString, QString>> all{{"2 sin(x)", "2*np.sin(x)"}, {"2sin x", "2*np.sin(x)"}, {"x^2/4 - cos(x)", "x**2/4 - np.cos(x)"},
            {"3x^2 + 2x + 1", "3*x**2 + 2*x + 1"}, {"(x + 1)(x - 1)", "(x + 1)*(x - 1)"}, {"x(x - 1)", "x*(x - 1)"}, {"sin 2x + 1", "np.sin(2*x) + 1"},
            {"1e-1 x", "1e-1 * x"}, {"exp(-x^2)", "np.exp(-x**2)"}, {"2pi", "2*np.pi"}, {"np.sin(x)", "np.sin(x)"}, {"log2(x + 9)", "np.log2(x + 9)"}, {"x sin(x)", "x*np.sin(x)"},
            {"e^x", "np.e**x"}, {"2e^(-x^2)", "2*np.e**(-x**2)"}, {"ln(x + 9)", "np.log(x + 9)"}, {"|x| - 1", "np.abs(x) - 1"}, {"sin^2(x)", "np.sin(x)**2"},
            {"cos 2pi x", "np.cos(2*np.pi*x)"}, {"\u03c0x", "np.pi*x"}, {"sin(\u03c0 x)", "np.sin(np.pi*x)"},
            {"ln|x|", "np.log(np.abs(x))"}, {"x|x|", "x*np.abs(x)"}, {"sin^2 x + 1", "np.sin(x)**2 + 1"},
            {"|x| + |x - 1|", "np.abs(x) + np.abs(x - 1)"}, {"|x + 1| + |x|", "np.abs(x + 1) + np.abs(x)"}, {"||x| - 1|", "np.abs(np.abs(x) - 1)"}, {"2|x||x - 1|", "2*np.abs(x)*np.abs(x - 1)"},
            {"sin(x) / 2x", "np.sin(x) / (2*x)"}, {"1/2 x", "1/2*x"}, {"x^2/4 + 1/2(x + 9)", "x**2/4 + 1/(2*(x + 9))"}, {"1/(x^2 + 1)(x^2 + 2) - 1", "1/((x**2 + 1)*(x**2 + 2)) - 1"},
            {"cos(x)/2\u03c0 + 1", "np.cos(x)/(2*np.pi) + 1"}, {"x/2^2", "x/2**2"}, {"1/2 sin(x)", "1/2*np.sin(x)"}};
        for (const auto &[typed, code] : all)
            QTest::newRow(qPrintable(typed)) << typed << code;
    }
    void takesFunctionsFromPaper() {
        QFETCH(QString, typed);
        QFETCH(QString, code);
        App app;
        app.backend.addGraph();
        app.backend.setProperty("function", typed);
        const QString line = app.backend.source().section("lambda x: ", 1).section(", color", 0, 0);
        if (typed.startsWith("1e"))
            QVERIFY(line == "np.sin(x)" || line.startsWith("1e-1"));
        else
            QCOMPARE(line.section(", x_range", 0, 0), code);
        QVERIFY(!app.backend.properties().value("fields").toList().first().toMap().value("value").toString().contains("np."));
    }

    void changesSizesAsMovement() {
        App app;
        start(app, "a = Circle(radius=1, color=BLUE, fill_opacity=0.5)\nself.add(a)\nself.wait()");
        app.backend.setTime(1);
        app.backend.select("a");
        app.backend.setAnimating(true);
        QVERIFY(app.backend.setProperty("radius", "3"));
        QVERIFY(app.backend.setProperty("fill_opacity", "1"));
        QVERIFY(app.backend.setProperty("fill_opacity", "0.2"));
        QVERIFY2(app.backend.source().contains("self.play(a.animate.scale(3).set_fill(opacity=0.2))"), qPrintable(app.backend.source()));
        const auto value = [&](const QString &key) {
            for (const QVariant &field : app.backend.properties().value("fields").toList())
                if (field.toMap().value("key") == key)
                    return field.toMap().value("value").toString();
            return QString();
        };
        QCOMPARE(value("radius"), QString("3"));
        QCOMPARE(value("fill_opacity"), QString("0.2"));
        app.backend.setAnimating(false);
        QVERIFY(app.backend.setProperty("radius", "6"));
        QVERIFY(app.backend.source().contains("Circle(radius=2,"));
    }

    void dropsAStepElsewhere() {
        App app;
        start(app, "a = Circle()\nself.play(Create(a))\nself.wait(2)\nself.wait(3)\nself.play(FadeOut(a))");
        const QString before = app.backend.source();
        app.backend.dropStep(3, -1);
        QVERIFY(app.backend.source().indexOf("wait(3)") < app.backend.source().indexOf("wait(2)"));
        app.backend.undo();
        QCOMPARE(app.backend.source(), before);
        // It can't go before what it needs, and then it hasn't moved at all.
        app.backend.dropStep(4, -3);
        QCOMPARE(app.backend.source(), before);
        QCOMPARE(app.said.size(), 1);
    }

    void beginsInAnEmptyFile() {
        App app;
        write(app.dir.filePath("empty.py"), "\n");
        app.backend.open(app.dir.filePath("empty.py"));
        QVERIFY(app.backend.problem().isEmpty());
        QVERIFY(app.backend.dirty());
    }

    void survivesANameUsedTwice() {
        App app;
        start(app, "title = \"Hello\"\ntitle = Text(title)\nself.play(Write(title))\na = None\na = Circle()\nself.play(Create(a))");
        app.backend.setTime(2);
        app.backend.select("title");
        QCOMPARE(app.backend.properties().value("kind").toString(), QString("Text"));
        app.backend.select("a");
        QVERIFY(app.backend.setProperty("radius", "1,5"));
        QVERIFY(app.backend.source().contains("Circle(radius=1.5)"));
        QVERIFY(app.backend.setProperty("fill_opacity", "50%"));
        QVERIFY(app.backend.source().contains("fill_opacity=0.5"));
    }

    void refusedStepsLeaveNothingToRedo() {
        App app;
        start(app, "a = Circle()\nself.play(Create(a))\nself.wait(2)\nself.wait(3)\nself.play(FadeOut(a))");
        app.backend.dropStep(4, -3);
        QVERIFY(!app.backend.canUndo() && !app.backend.canRedo());
        app.backend.setStepDuration(2, 1e9, false);
        QVERIFY(app.backend.duration() < 4000);
        const QString before = app.backend.source();
        app.backend.setStepDuration(2, qInf(), false);
        QCOMPARE(app.backend.source(), before);
    }

    void undoInADragEndsIt() {
        App app;
        start(app, "a = Circle()\nself.add(a)\nself.wait()");
        const QString before = app.backend.source();
        app.backend.select("a");
        app.backend.paint("GREEN");
        const QString green = app.backend.source();
        app.backend.beginDrag();
        app.backend.dragBy({1, 0}, 0);
        app.backend.undo();
        QCOMPARE(app.backend.source(), green);
        app.backend.dragBy({2, 0}, 0);
        app.backend.endDrag();
        QCOMPARE(app.backend.source(), green);
        app.backend.undo();
        QCOMPARE(app.backend.source(), before);
    }

    void undoGoesBackToItsScene() {
        App app;
        write(app.dir.filePath("two.py"), "class A(Scene):\n    def construct(self):\n        c = Circle()\n        self.add(c)\n\n\nclass B(Scene):\n    def construct(self):\n        c = Circle()\n        self.add(c)\n");
        app.backend.open(app.dir.filePath("two.py"));
        app.backend.setSceneName("B");
        app.backend.select("c");
        app.backend.nudge(1, 0);
        app.backend.setSceneName("A");
        app.backend.undo();
        QCOMPARE(app.backend.sceneName(), QString("B"));
    }

    void addsWhereThereIsRoom() {
        App app;
        app.backend.addNear("Circle", {0, 0});
        app.backend.addNear("Square", {0, 0});
        QVERIFY(QLineF(app.backend.world().objects.value("square").center(), {0, 0}).length() > 1);
        app.backend.addNear("Star", {-7, 3.9});
        QVERIFY(app.backend.world().objects.value("star").bounds().left() > -7.2);
        app.backend.selectAll();
        app.backend.takeAway();
        QVERIFY(app.backend.world().shown.isEmpty());
    }

    void redoGoesWhereItWasDone() {
        App app;
        write(app.dir.filePath("two.py"), "class A(Scene):\n    def construct(self):\n        self.wait()\n\n\nclass B(Scene):\n    def construct(self):\n        self.wait()\n");
        app.backend.open(app.dir.filePath("two.py"));
        app.backend.addWait();
        app.backend.setSceneName("B");
        app.backend.addWait();
        app.backend.undo();
        app.backend.undo();
        QCOMPARE(app.backend.sceneName(), QString("A"));
        app.backend.redo();
        QCOMPARE(app.backend.sceneName(), QString("A"));
        app.backend.redo();
        QCOMPARE(app.backend.sceneName(), QString("B"));
    }

    void followsASceneThroughAnothersName() {
        App app;
        write(app.dir.filePath("two.py"), "class Intro(Scene):\n    def construct(self):\n        self.wait()\n\n\nclass Intro2(Scene):\n    def construct(self):\n        self.wait(2)\n");
        app.backend.open(app.dir.filePath("two.py"));
        app.backend.setSceneName("Intro2");
        QTextCursor cursor(app.backend.findChild<QTextDocument *>());
        cursor.setPosition(int(app.backend.source().indexOf("Intro2")) + 6);
        cursor.deletePreviousChar();
        QCOMPARE(app.backend.duration(), 2.0);
        cursor.insertText("3");
        QCOMPARE(app.backend.sceneName(), QString("Intro3"));
        QCOMPARE(app.backend.duration(), 2.0);
    }

    void leavesTheFilesOwnNamesAlone() {
        App app;
        start(app, "e = 0.5\nx = 2\naxes = Axes()\na = axes.plot(lambda x: e * x)\nb = axes.plot(lambda t: x * t)\nc = axes.plot(lambda t: np.sin(t))\nself.add(axes, a, b, c)");
        const auto shown = [&](const QString &name) {
            app.backend.select(name);
            for (const QVariant &field : app.backend.properties().value("fields").toList())
                if (field.toMap().value("key") == "function")
                    return field.toMap().value("value").toString();
            return QString();
        };
        QCOMPARE(shown("a"), QString("e * x"));
        app.backend.setProperty("function", "e * x + 1");
        QVERIFY2(app.backend.source().contains("lambda x: e * x + 1"), qPrintable(app.backend.source()));
        QCOMPARE(shown("b"), QString("x * t"));
        app.backend.setProperty("function", "x * t + 1");
        QVERIFY2(app.backend.source().contains("lambda t: x * t + 1"), qPrintable(app.backend.source()));
        QCOMPARE(shown("c"), QString("sin(x)"));
        app.backend.setProperty("function", "2 sin(x)");
        QVERIFY2(app.backend.source().contains("lambda x: 2*np.sin(x)"), qPrintable(app.backend.source()));
    }

    void putsADotWhereItShows() {
        App app;
        start(app, "c = Circle()\nd = Dot().move_to([2, 1, 0])\nself.add(c, d)");
        app.backend.addNear("Dot", {0, 0});
        QCOMPARE(app.backend.world().objects.value(app.backend.selected()).center(), QPointF(0, 0));
        app.backend.addNear("Dot", {2.045, 1.045});
        QVERIFY(QLineF(app.backend.world().objects.value(app.backend.selected()).center(), {2, 1}).length() > 0.1);
    }

    void labelFollowsTheEndOfALine() {
        App app;
        start(app, "line = Line(start=[-1, 0, 0], end=[1, 0, 0])\ntag = Dot().move_to([0, 1, 0])\nself.add(line, tag)\ntag.add_updater(lambda m: m.move_to(line.get_center() + [0, 1, 0]))\nself.wait()");
        app.backend.select("line");
        app.backend.beginDrag();
        app.backend.dragLineEnd(true, {2, 1}, 0);
        app.backend.dragLineEnd(true, {3, 2}, 0);
        app.backend.endDrag();
        QCOMPARE(app.backend.world().objects.value("tag").center(), QPointF(1, 2));
        app.backend.undo();
        QCOMPARE(app.backend.world().objects.value("tag").center(), QPointF(0, 1));
    }

    // Whatever happened to an object before, what is typed is what it has.
    void givesWhatIsTyped_data() {
        QTest::addColumn<QString>("body");
        QTest::addColumn<QString>("key");
        QTest::addColumn<double>("value");
        QTest::addColumn<bool>("animate");
        const QList<QPair<QString, QStringList>> kinds{
            {"Circle(radius=1)", {"radius", "x", "y", "fill_opacity", "stroke_width"}}, {"Circle()", {"radius", "fill_opacity", "stroke_width"}},
            {"Dot(radius=0.08)", {"radius", "x"}}, {"Square()", {"side_length", "stroke_width"}}, {"Rectangle(width=2, height=1)", {"width", "height", "x"}},
            {"Ellipse()", {"width", "height"}}, {"Text(\"a\", font_size=48)", {"font_size", "y"}}, {"Triangle()", {"radius", "x"}},
            {"Circle().set_fill(BLUE, 0.5).set_fill(RED).set_stroke(RED, 2).set_stroke(BLUE)", {"fill_opacity", "stroke_width"}}};
        const QStringList pasts{"", "a.scale(3)", "self.play(a.animate.scale(2))", "self.play(a.animate(rate_func=there_and_back).scale(2))",
            "self.play(a.animate(rate_func=there_and_back).move_to([3, 0, 0]))", "self.play(a.animate.scale(2), rate_func=there_and_back)",
            "self.play(Write(t), a.animate(rate_func=there_and_back).move_to([3, 0, 0]))", "self.play(Write(t), a.animate(rate_func=there_and_back).set_fill(RED, opacity=0.3))",
            "self.play(MoveAlongPath(a, t, rate_func=there_and_back))", "self.play(a.animate.move_to([1, 1, 0]).scale(1.7))"};
        const QHash<QString, QList<double>> values{{"font_size", {50, 13}}, {"fill_opacity", {0.9, 0}}, {"stroke_width", {7, 0}}, {"x", {-2}}, {"y", {1.25}}};
        for (const auto &[made, keys] : kinds)
            for (const QString &past : pasts)
                for (const QString &key : keys)
                    for (const double value : values.value(key, {0.2, 2.35, 0.003}))
                        for (const bool animate : {false, true}) {
                            const QString body = "a = " + made + "\nt = Square()\nself.add(a, t)\nself.wait()" + (past.isEmpty() ? "" : "\n" + past);
                            QTest::newRow(qPrintable(QString("%1 | %2 | %3=%4 %5").arg(made, past, key).arg(value).arg(animate))) << body << key << value << animate;
                        }
    }
    void givesWhatIsTyped() {
        QFETCH(QString, body);
        QFETCH(QString, key);
        QFETCH(double, value);
        QFETCH(bool, animate);
        App app;
        start(app, body.toUtf8());
        app.backend.setTime(app.backend.duration());
        app.backend.select("a");
        app.backend.setAnimating(animate);
        const double before = app.backend.duration();
        const auto shows = [&] {
            const QVariantMap all = app.backend.properties();
            if (key == "x" || key == "y")
                return all.value(key).toDouble();
            for (const QVariant &field : all.value("fields").toList())
                if (field.toMap().value("key") == key)
                    return field.toMap().value("value").toString().toDouble();
            return qQNaN();
        };
        const QRectF was = app.backend.world().objects.value("a").bounds();
        const double had = shows();
        const QString unchanged = app.backend.source();
        app.backend.setProperty(key, QString::number(value));
        // Where such a ride leaves it, only another move can change.
        if (body.contains("MoveAlongPath") && !animate && (key == "x" || key == "y")) {
            QCOMPARE(app.backend.source(), unchanged);
            return;
        }
        const Object object = app.backend.world().objects.value("a");
        const char *source = qstrdup(qPrintable(app.backend.source()));
        QVERIFY2(std::abs(shows() - value) < 0.006, source);
        // As it is drawn, not only as it is told.
        if (key == "x" || key == "y")
            QVERIFY2(std::abs((key == "x" ? object.center().x() : object.center().y()) - value) < 0.01, source);
        else if (key == "fill_opacity")
            QVERIFY2(std::abs(object.parts[0].fillOpacity - value) < 0.01, source);
        else if (key == "stroke_width")
            QVERIFY2(std::abs(object.parts[0].strokeWidth - value) < 0.01, source);
        else if (key == "height")
            QVERIFY2(std::abs(object.bounds().height() / was.height() - value / had) < 0.01 * value / had, source);
        else
            QVERIFY2(std::abs(object.bounds().width() / was.width() - value / had) < (0.01 + 0.005 / had) * std::max(1.0, value / had), source);
        // Only a new step, or a change of the last one, makes it move.
        if (animate)
            QVERIFY2(app.backend.source().contains("a = " + body.section('\n', 0, 0).mid(4)), source);
        else
            QCOMPARE(app.backend.duration(), before);
        delete[] source;
        app.backend.undo();
        QVERIFY(app.backend.source().contains(body.section('\n', -1)));
    }

    void paintsWhatShows() {
        for (const bool animate : {false, true}) {
            App app;
            start(app, "a = Circle()\nself.add(a)\nself.play(a.animate(rate_func=there_and_back).set_color(BLUE))");
            app.backend.setTime(1);
            app.backend.select("a");
            app.backend.setAnimating(animate);
            app.backend.paint("GREEN");
            QCOMPARE(app.backend.world().objects.value("a").parts[0].stroke, QColor("#83C167"));
        }
    }

    void opensAnotherFileOnItsFirstScene() {
        App app;
        const auto two = [&](const QString &name, const QString &second) {
            write(app.dir.filePath(name), "class A(Scene):\n    def construct(self):\n        self.wait()\n\n\nclass " + second.toUtf8() + "(Scene):\n    def construct(self):\n        self.wait(2)\n");
            app.backend.open(app.dir.filePath(name));
        };
        two("one.py", "B");
        app.backend.setSceneName("B");
        two("two.py", "C");
        QCOMPARE(app.backend.sceneName(), QString("A"));
    }

    void labelStaysWithWhatIsSizedOrTurned() {
        for (const bool turned : {false, true}) {
            App app;
            start(app, "a = Triangle()\nl = Dot().move_to([2, 1, 0])\nself.add(a, l)\nl.add_updater(lambda m: m.move_to(a.get_center() + [2, 0.75, 0]))\nself.wait()\nself.play(a.animate.set_color(RED))");
            app.backend.select("a");
            turned ? app.backend.turn(90) : (void)app.backend.setProperty("radius", "2");
            const QPointF aim = app.backend.world().objects.value("a").center() + QPointF(2, 0.75);
            QVERIFY(QLineF(app.backend.world().objects.value("l").center(), aim).length() < 0.02);
        }
    }

    // A drag ends where the mouse did, whatever comes after in the code.
    void landsWhereItIsDragged_data() {
        QTest::addColumn<QString>("body");
        const QStringList bodies{
            "a = Triangle(radius=1).move_to([0, 0, 0]).rotate(45 * DEGREES)\nself.add(a)",
            "a = Star(outer_radius=1).move_to([0, 0, 0])\nself.add(a)\nself.play(a.animate.move_to([1, 1, 0]).rotate(40 * DEGREES))",
            "b = Dot()\na = Text(\"hi\").move_to([-2, 1, 0])\nself.add(a, b)\nself.wait()\na.add_updater(lambda m: m.move_to(b.get_center() + [-2, 1, 0]))\nself.play(b.animate.move_to([2, 0, 0]))\na.clear_updaters()",
            "b = Star().move_to([1.5, -1, 0])\na = Text(\"hi\").move_to([1.5, 1, 0])\nself.add(a, b)\nself.wait()\na.add_updater(lambda m: m.move_to(b.get_center() + [0, 2.5, 0]))",
            "a = Circle().scale(0.5).shift(LEFT)\nself.add(a)\nself.play(a.animate(rate_func=there_and_back).shift(UP))"};
        for (const QString &body : bodies)
            QTest::newRow(qPrintable(body)) << body;
    }
    void landsWhereItIsDragged() {
        QFETCH(QString, body);
        App app;
        start(app, body.toUtf8());
        app.backend.setTime(app.backend.duration());
        app.backend.select("a");
        app.backend.setAnimating(false);
        for (const QPointF by : {QPointF(1, 0.5), QPointF(-0.1, 0), QPointF(-0.1, 0)}) {
            const QPointF was = app.backend.world().objects.value("a").center();
            app.backend.nudge(by.x(), by.y());
            QVERIFY2(QLineF(app.backend.world().objects.value("a").center(), was + by).length() < 0.02, qPrintable(app.backend.source()));
        }
    }

    // What can't be changed from here is refused, not changed somewhere else.
    void refusesWhatWouldNotShow() {
        App app;
        start(app, "a = Circle(radius=1, fill_opacity=0.2)\nself.add(a)\nself.play(Transform(a, Square()))");
        app.backend.setTime(app.backend.duration());
        app.backend.select("a");
        app.backend.setAnimating(false);
        const QString text = app.backend.source();
        app.backend.nudge(1, 0);
        app.backend.resize(1.5);
        app.backend.paint("GREEN");
        app.backend.setProperty("fill_opacity", "0.7");
        QCOMPARE(app.backend.source(), text);
        QCOMPARE(app.said.size(), 4);
        app.backend.setProperty("radius", "3");
        QCOMPARE(app.backend.source(), text);
    }

    void keepsItsShapeWhenTurned() {
        App app;
        start(app, "a = Rectangle(width=2, height=1).move_to([0, 0, 0])\nself.add(a)\nself.play(a.animate.stretch(2, 0))");
        app.backend.setTime(1);
        app.backend.select("a");
        app.backend.setAnimating(false);
        app.backend.turn(90);
        const QRectF box = app.backend.world().objects.value("a").bounds();
        QVERIFY(std::abs(box.width() - 1) < 0.01 && std::abs(box.height() - 4) < 0.01);
    }

    void changesWhatWasSetLast() {
        for (const char *made : {"Circle().set_color(RED).set_fill(BLUE, 0.5)", "Circle(fill_opacity=1, color=RED).set_stroke(BLUE)", "Circle(color=RED, fill_opacity=0.5)"}) {
            App app;
            start(app, "a = " + QByteArray(made) + "\nself.add(a)\nself.play(a.animate.set_opacity(0.5))");
            app.backend.setTime(1);
            app.backend.select("a");
            app.backend.setAnimating(false);
            app.backend.paint("GREEN");
            Part part = app.backend.world().objects.value("a").parts[0];
            QVERIFY2(part.fill == QColor("#83C167") && part.stroke == part.fill, qPrintable(app.backend.source()));
            app.backend.setProperty("fill_opacity", "0.8");
            part = app.backend.world().objects.value("a").parts[0];
            QVERIFY2(std::abs(part.fillOpacity - 0.8) < 0.01 && std::abs(part.strokeOpacity - 0.5) < 0.01, qPrintable(app.backend.source()));
        }
    }

    void sizesSmallDots() {
        App app;
        start(app, "a = Dot(radius=0.04)\nself.add(a)");
        app.backend.select("a");
        app.backend.setAnimating(false);
        for (const double by : {1.1, 1.1, 1 / 1.1}) {
            const double was = app.backend.world().objects.value("a").bounds().width();
            app.backend.resize(by);
            QVERIFY(std::abs(app.backend.world().objects.value("a").bounds().width() / was - by) < 0.02);
        }
    }

    void graphsStayOnTheirAxes() {
        const auto apart = [](App &app) {
            const World world = app.backend.world();
            // Where the numbers of the axes say its lowest point is.
            const Object axes = world.objects.value("axes"), graph = world.objects.value("graph");
            return std::abs(graph.bounds().center().x() - axes.coordinates.map(QPointF(0, 0)).x()) + std::abs(graph.bounds().top() - axes.coordinates.map(QPointF(0, 0)).y());
        };
        App app;
        start(app, "axes = Axes(x_range=[-2, 2, 1], y_range=[0, 5, 1], x_length=6, y_length=4)\ngraph = axes.plot(lambda x: abs(x))\nself.add(axes, graph)\nself.wait()");
        app.backend.setTime(1);
        app.backend.setAnimating(true);
        app.backend.select("axes");
        app.backend.beginDrag();
        app.backend.dragBy({1, 0.5}, 0);
        app.backend.endDrag();
        QVERIFY(apart(app) < 0.03);
        app.backend.setAnimating(false);
        app.backend.select("graph");
        QVERIFY(app.backend.setProperty("function", "x^2"));
        QVERIFY2(apart(app) < 0.03, qPrintable(app.backend.source()));
        app.backend.select("axes");
        app.backend.resize(0.5);
        QVERIFY2(apart(app) < 0.03, qPrintable(app.backend.source()));
        QVERIFY(app.backend.setProperty("y_range", "0, 8, 1"));
        QVERIFY2(apart(app) < 0.03, qPrintable(app.backend.source()));
        app.backend.nudge(-1, 0);
        QVERIFY2(apart(app) < 0.03, qPrintable(app.backend.source()));
        // Sent somewhere by itself, it is the graph that is dragged.
        app.backend.setAnimating(true);
        app.backend.select("graph");
        app.backend.startMove();
        app.backend.nudge(1, 0);
        app.backend.setAnimating(false);
        const QPointF axes = app.backend.world().objects.value("axes").center(), graph = app.backend.world().objects.value("graph").center();
        app.backend.nudge(0, 1);
        QVERIFY(QLineF(app.backend.world().objects.value("axes").center(), axes).length() < 0.01);
        QVERIFY(QLineF(app.backend.world().objects.value("graph").center(), graph + QPointF(0, 1)).length() < 0.02);
    }

    void deletingLeavesTheOthersInPlace() {
        for (const char *rest : {"self.add(a, b)\nb.add_updater(lambda m: m.move_to(a.get_center() + [0, 1, 0]))\nself.play(a.animate.move_to([2, 0, 0]))\nself.wait()",
                                 "self.add(a, b)\nself.play(MoveAlongPath(b, a))\nself.wait()", "self.play(Create(a))\nself.play(FadeIn(b))\nself.play(MoveAlongPath(b, a))"}) {
            App app;
            start(app, "a = Line(start=[-2, 0, 0], end=[2, 0, 0])\nb = Dot().move_to([-2, 1, 0])\n" + QByteArray(rest));
            app.backend.setTime(app.backend.duration());
            const QPointF was = app.backend.world().objects.value("b").center();
            app.backend.select("a");
            app.backend.removeSelected();
            QVERIFY(!app.backend.source().contains("a ="));
            QVERIFY2(QLineF(app.backend.world().objects.value("b").center(), was).length() < 0.02, qPrintable(app.backend.source()));
        }
    }

    void refusesBarsThatCouldBeEither() {
        App app;
        start(app, "axes = Axes()\ng = axes.plot(lambda x: x)\nself.add(axes, g)");
        app.backend.select("g");
        for (const char *either : {"|2|x|-3|", "|x|x|-1|"})
            QVERIFY(!app.backend.setProperty("function", either));
        QVERIFY(app.backend.setProperty("function", "|x|x + |x|"));
    }

    // About its own middle, and back where it was after all the way round.
    void turnsInPlace_data() {
        QTest::addColumn<QString>("made");
        QTest::addColumn<bool>("animate");
        for (const char *made : {"Triangle()", "Triangle(radius=1).move_to([1, 1, 0])", "Triangle().rotate(45 * DEGREES).move_to([1, 1, 0])", "Star(outer_radius=1).move_to([1, 1, 0])",
                                 "Star().shift(UP)", "Text(\"abg\").move_to([1, 1, 0])", "Text(\"abg\").rotate(20 * DEGREES).move_to([1, 1, 0])", "Square().move_to([1, 1, 0])"})
            for (const bool animate : {false, true})
                for (const char *then : {"", "\nself.play(a.animate.move_to([-1, 0, 0]))", "\nself.play(a.animate.shift(LEFT).rotate(20 * DEGREES))"})
                    QTest::newRow(qPrintable(QString(made) + then + (animate ? " animated" : ""))) << "a = " + QString(made) + "\nself.add(a)\nself.wait()" + then << animate;
    }
    void turnsInPlace() {
        QFETCH(QString, made);
        QFETCH(bool, animate);
        App app;
        start(app, made.toUtf8());
        app.backend.setTime(app.backend.duration());
        app.backend.select("a");
        app.backend.setAnimating(animate);
        // The middle of these is where the mean of a turn and its opposites is.
        const auto points = [&] {
            QPolygonF all;
            for (const Part &part : app.backend.world().objects.value("a").parts)
                for (int i = 0; i < part.path.elementCount(); ++i)
                    all << part.path.elementAt(i);
            return all;
        };
        const QPolygonF was = points();
        QList<QPolygonF> seen;
        for (int i = 0; i < 8; ++i) {
            app.backend.turn(45);
            seen << points();
        }
        double drift = 0, around = 0;
        const QPolygonF half = seen[3];
        const QPointF middle = (was[0] + half[0]) / 2;
        for (int i = 0; i < was.size(); ++i) {
            drift = std::max(drift, QLineF(was[i], seen[7][i]).length());
            around = std::max(around, QLineF((was[i] + half[i]) / 2, middle).length());
            // Every turn is about that same point.
            for (const QPolygonF &each : std::as_const(seen))
                around = std::max(around, std::abs(QLineF(each[i], middle).length() - QLineF(was[i], middle).length()));
        }
        QVERIFY2(drift < 0.05 && around < 0.05, qPrintable(QString("%1 %2 ").arg(drift).arg(around) + app.backend.source()));
        if (made.contains("Triangle") || made.contains("Star")) {
            const QPointF center = app.backend.world().objects.value("a").parts[0].path.toFillPolygon().boundingRect().center();
            QVERIFY(QLineF(center, middle).length() < 0.3);
        }
    }

    void labelsOfLabelsAreNeverLate() {
        for (const bool later : {false, true}) {
            App app;
            start(app, "b = Dot().move_to([0, 2, 0])\na = Square().move_to([0, 1, 0])\nd = Dot()\nself.add(b, a, d)\nself.wait()");
            app.backend.setTime(1);
            const auto attach = [&](const QString &name, const QString &to) {
                app.backend.select(name);
                app.backend.toggle(to);
                app.backend.attach();
            };
            // The one picked last goes along, whichever way that is.
            if (later) {
                attach("a", "b");
                attach("d", "a");
            } else {
                attach("d", "a");
                attach("a", "b");
            }
            const QString text = app.backend.source();
            QCOMPARE(text.count("add_updater"), 2);
            QCOMPARE(text.count("a.update().get_center()"), 1);
            QCOMPARE(text.count(".update()"), 1);
            const World world = app.backend.world();
            QCOMPARE(world.updaters.size(), 2);
            QVERIFY(std::any_of(world.updaters.keyBegin(), world.updaters.keyEnd(), [&](const QString &name) { return carriedBy(world, name).size() == 2; }));
            const Scene s = Scene::read(text);
            QCOMPARE(s.understoodSteps(), int(s.steps.size()));
        }
    }

    void copiesAGraphFromWhereItIs() {
        for (const bool own : {true, false}) {
            App app;
            start(app, "axes = Axes()\ng = axes.plot(lambda x: x**2 / 9)\nself.add(axes, g)\nself.play(" + QByteArray(own ? "g.animate.move_to([1, -1, 0]))" : "g.animate.set_color(RED))"));
            app.backend.setTime(1);
            app.backend.select("g");
            const QPointF was = app.backend.world().objects.value("g").center();
            app.backend.duplicate();
            const QPointF is = app.backend.world().objects.value(app.backend.selected()).center();
            QVERIFY(QLineF(is, own ? was + QPointF(0.5, -0.5) : was).length() < 0.02);
            if (!own)
                continue;
            // And it is the copy that is dragged from there, not its axes.
            app.backend.setAnimating(false);
            app.backend.nudge(1, 0);
            QVERIFY(QLineF(app.backend.world().objects.value(app.backend.selected()).center(), is + QPointF(1, 0)).length() < 0.02);
        }
    }

    // Two waves one under the other, a point on each, and a line.
    static QByteArray waves() {
        return "axes = Axes(x_range=[0, 8, 1], y_range=[-1.2, 1.2, 1], x_length=10, y_length=2).move_to([0, 2, 0])\n"
               "axes2 = Axes(x_range=[0, 8, 1], y_range=[-1.2, 1.2, 1], x_length=10, y_length=2).move_to([0, -2, 0])\n"
               "g = axes.plot(lambda x: np.sin(x))\nh = axes2.plot(lambda x: np.cos(x))\n"
               "a = Dot().move_to(axes.i2gp(1, g))\nb = Dot().move_to(axes2.i2gp(3, h))\nl = Line(start=[-1, 0, 0], end=[1, 0, 0])\n"
               "self.add(axes, axes2, g, h, a, b, l)\nself.wait(1)";
    }
    static double slant(const Object &line) {
        const QPointF way = line.parts[0].path.currentPosition() - QPointF(line.parts[0].path.elementAt(0));
        return std::atan2(way.y(), way.x());
    }

    // An updater only Manim can read is no reason to refuse anything else.
    void editsBesideAnUnreadUpdater() {
        const QByteArray body = "a = Dot()\nb = Dot().move_to([2, 0, 0])\nself.add(a, b)\nself.wait(1)\nb.add_updater(lambda m: m.move_to(strange(a)))\nself.play(a.animate.shift(UP))\nc = Circle()\nself.play(Create(c))";
        const auto lets = [&](const char *what, const std::function<void(Backend &)> &act) {
            App app;
            start(app, body);
            app.backend.setTime(app.backend.duration());
            app.backend.select("c");
            const QString before = app.backend.source();
            act(app.backend);
            QVERIFY2(app.backend.source() != before, what);
        };
        lets("fade out", [](Backend &backend) { backend.takeAway(); });
        lets("duplicate", [](Backend &backend) { backend.duplicate(); });
        lets("attach", [](Backend &backend) { backend.toggle("a"); backend.attach(); });
        lets("follow", [](Backend &backend) { backend.select("a"); backend.toggle("c"); backend.follow(); });
        lets("earlier", [](Backend &backend) { backend.select(""); backend.selectStep(int(7)); backend.moveStep(-1); });
        // What it does itself still counts, and the canvas still says so.
        App app;
        start(app, body);
        QVERIFY(app.backend.codeSteps() >= 3);
    }

    void keepsALineTouchingAGraph() {
        App app;
        start(app, waves());
        app.backend.setTime(1);
        app.backend.select("l");
        app.backend.toggle("a");
        QCOMPARE(app.backend.properties().value("tie").toString(), QString("touch"));
        const QString before = app.backend.source();
        app.backend.tie();
        QVERIFY2(app.backend.source().contains("l.add_updater(lambda m: m.set_angle("), qPrintable(app.backend.source()));
        const auto touches = [&](double x) {
            const World &world = app.backend.world();
            const Object line = world.objects.value("l"), axes = world.objects.value("axes");
            const QPointF at = axes.coordinates.map(QPointF(x, std::sin(x)));
            const QPointF way = axes.coordinates.map(QPointF(x + 1, std::sin(x) + std::cos(x))) - at;
            return QLineF(line.center(), at).length() < 0.02 && std::abs(slant(line) - std::atan2(way.y(), way.x())) < 0.01
                && std::abs(QLineF(line.parts[0].path.elementAt(0), line.parts[0].path.currentPosition()).length() - 2) < 1e-6;
        };
        // At once, and all the way as the point goes along.
        QVERIFY(touches(1));
        app.backend.select("a");
        app.backend.follow();
        QCOMPARE(app.backend.codeSteps(), 0);
        for (const double time : {1.5, 2.0, 2.7}) {
            app.backend.setTime(time);
            const World &world = app.backend.world();
            QVERIFY(touches(world.objects.value("axes").coordinates.inverted().map(world.objects.value("a").center()).x()));
        }
        // It can't be dragged off, and says whom it follows.
        app.backend.setTime(app.backend.duration());
        app.backend.select("l");
        QVERIFY(app.backend.properties().value("ends").isNull());
        const QString tied = app.backend.source();
        app.backend.nudge(1, 0);
        QCOMPARE(app.backend.source(), tied);
        QCOMPARE(app.said.takeLast()[0].toString(), QString("l goes where a goes. Detach it to move it by itself."));
        app.backend.turn(30);
        QCOMPARE(app.backend.source(), tied);
        // Copied, let go or left behind, it stays as it is by then.
        const Object was = app.backend.world().objects.value("l");
        app.backend.duplicate();
        const Object copy = app.backend.world().objects.value(app.backend.selected());
        QVERIFY(std::abs(slant(copy) - slant(was)) < 0.01);
        QVERIFY(QLineF(copy.center(), was.center() + QPointF(0.5, -0.5)).length() < 0.02);
        app.backend.undo();
        app.backend.select("l");
        app.backend.detach();
        app.backend.nudge(0, 1);
        const Object free = app.backend.world().objects.value("l");
        QVERIFY(std::abs(slant(free) - slant(was)) < 0.01);
        QVERIFY(QLineF(free.center(), was.center() + QPointF(0, 1)).length() < 0.02);
        app.backend.undo();
        app.backend.undo();
        QCOMPARE(app.backend.source(), tied);
        app.backend.setTime(app.backend.duration());
        app.backend.select("a");
        app.backend.removeSelected();
        const Object left = app.backend.world().objects.value("l");
        QVERIFY2(std::abs(slant(left) - slant(was)) < 0.01, qPrintable(app.backend.source()));
        QVERIFY(QLineF(left.center(), was.center()).length() < 0.02);
        app.backend.undo();
        app.backend.undo();
        app.backend.undo();
        QCOMPARE(app.backend.source(), before);
    }

    void keepsAPointInStep() {
        for (const bool first : {true, false}) {
            App app;
            start(app, waves());
            app.backend.setTime(1);
            app.backend.select(first ? "a" : "b");
            app.backend.toggle(first ? "b" : "a");
            QCOMPARE(app.backend.properties().value("tied").toString(), QString(first ? "b" : "a"));
            app.backend.tie();
            const QString leads = first ? "a" : "b", goes = first ? "b" : "a";
            const auto x = [&](const QString &name) { return app.backend.world().objects.value(name).center().x(); };
            QVERIFY(std::abs(x("a") - x("b")) < 0.01);
            app.backend.select(leads);
            app.backend.follow();
            app.backend.setTime(app.backend.duration() - 0.6);
            QCOMPARE(app.backend.codeSteps(), 0);
            QVERIFY(std::abs(x("a") - x("b")) < 0.01);
            const World &world = app.backend.world();
            const Object axes = world.objects.value(first ? "axes2" : "axes");
            const QPointF at = axes.coordinates.inverted().map(world.objects.value(goes).center());
            QVERIFY(std::abs(at.y() - (first ? std::cos(at.x()) : std::sin(at.x()))) < 0.01);
        }
    }

    void refusesAGraphWithoutValuesThere() {
        App app;
        start(app, "axes = Axes()\ng = axes.plot(lambda x: np.sqrt(x), x_range=[0, 5])\na = Dot().move_to(axes.i2gp(1, g))\nl = Line(start=[-1, 0, 0], end=[1, 0, 0])\nself.add(axes, g, a, l)\nself.wait(1)");
        app.backend.setTime(1);
        app.backend.select("l");
        app.backend.toggle("a");
        const QString before = app.backend.source();
        app.backend.tie();
        QCOMPARE(app.backend.source(), before);
        QCOMPARE(app.said.size(), 1);
    }

    void keepsALineBetweenTwo() {
        App app;
        start(app, "a = Dot().move_to([3, 1, 0])\nb = Square().move_to([-3, 0, 0])\nl = Line(start=[-1, 0, 0], end=[1, 0, 0])\nself.add(a, b, l)\nself.wait(1)");
        app.backend.setTime(1);
        app.backend.select("a");
        app.backend.toggle("b");
        app.backend.toggle("l");
        QCOMPARE(app.backend.properties().value("tie").toString(), QString("join"));
        app.backend.tie();
        // The end that was nearer goes to each.
        QVERIFY2(app.backend.source().contains("l.add_updater(lambda m: m.put_start_and_end_on(b.get_center(), a.get_center()), call_updater=True)"), qPrintable(app.backend.source()));
        app.backend.setAnimating(true);
        app.backend.select("a");
        app.backend.nudge(0, -2);
        const auto joined = [&] {
            const World &world = app.backend.world();
            const QPainterPath path = world.objects.value("l").parts[0].path;
            return QLineF(path.elementAt(0), world.objects.value("b").center()).length() + QLineF(path.currentPosition(), world.objects.value("a").center()).length() < 1e-6;
        };
        QVERIFY(joined());
        app.backend.setTime(1.4);
        QVERIFY(joined());
        QCOMPARE(app.backend.codeSteps(), 0);
        // What it joins goes, and it stays.
        const auto box = app.backend.world().objects.value("l").bounds();
        app.backend.setTime(2);
        const auto now = app.backend.world().objects.value("l").bounds();
        app.backend.select("b");
        app.backend.removeSelected();
        const auto left = app.backend.world().objects.value("l").bounds();
        QVERIFY(std::abs(left.width() - now.width()) + std::abs(left.height() - now.height()) + QLineF(left.center(), now.center()).length() < 0.03);
        QVERIFY(box != now);
    }

    void turnsOneIntoAnother() {
        App app;
        start(app, "a = Square().move_to([-3, 0, 0])\nself.play(Create(a))\nb = Circle().move_to([3, 0, 0])\nself.play(Create(b), run_time=3)\nself.wait(1)");
        // Just drawn, it comes from the other instead.
        app.backend.setTime(4);
        app.backend.select("a");
        app.backend.toggle("b");
        QCOMPARE(app.backend.properties().value("into").toString(), QString("b"));
        const QString before = app.backend.source();
        app.backend.turnInto();
        QVERIFY2(app.backend.source().contains("self.play(ReplacementTransform(a, b), run_time=3)"), qPrintable(app.backend.source()));
        QVERIFY(!app.backend.source().contains("Create(b)"));
        QCOMPARE(app.backend.time(), 4.0);
        QCOMPARE(app.backend.world().shown, QStringList{"b"});
        QCOMPARE(app.backend.selected(), QString("b"));
        app.backend.setTime(1);
        QCOMPARE(app.backend.world().shown, QStringList{"a"});
        app.backend.undo();
        QCOMPARE(app.backend.source(), before);
        // There for a while, it is a step of its own.
        app.backend.setTime(5);
        app.backend.select("a");
        app.backend.toggle("b");
        app.backend.turnInto();
        QVERIFY(app.backend.source().contains("Create(b)"));
        QVERIFY(app.backend.source().endsWith("self.play(ReplacementTransform(a, b))\n") || app.backend.source().endsWith("self.play(ReplacementTransform(a, b))"));
        QCOMPARE(app.backend.world().shown, QStringList{"b"});
        QVERIFY(app.said.isEmpty());
        app.backend.turnInto();
        QCOMPARE(app.said.size(), 1);
    }

    void typesAnAngle_data() {
        QTest::addColumn<QByteArray>("made");
        for (const char *made : {"Square()", "Line(start=[-1, 0, 0], end=[1, 1, 0])", "Text(\"hi\").rotate(20 * DEGREES)", "Arrow(start=[0, 0, 0], end=[1, 2, 0])", "Triangle().rotate(20 * DEGREES).move_to([1, 1, 0])"})
            for (const char *past : {"", "\nself.play(a.animate.rotate(30 * DEGREES))", "\nself.play(Rotate(a, 40 * DEGREES))"})
                QTest::newRow(qPrintable(QString(made) + past)) << QByteArray(made) + "\nself.add(a)\nself.wait()" + past;
    }
    void typesAnAngle() {
        QFETCH(QByteArray, made);
        for (const bool animate : {false, true})
            for (const double angle : {90.0, -35.5}) {
                App app;
                start(app, "a = " + made);
                app.backend.setTime(app.backend.duration());
                app.backend.select("a");
                app.backend.setAnimating(animate);
                const QPointF at = app.backend.world().objects.value("a").center();
                QVERIFY(app.backend.setProperty("angle", QString::number(angle) + (animate ? "" : "°")));
                double shown = 1e9;
                for (const QVariant &field : app.backend.properties().value("fields").toList())
                    if (field.toMap().value("key") == "angle")
                        shown = field.toMap().value("value").toDouble();
                QVERIFY2(std::abs(shown - angle) < 0.02, qPrintable(app.backend.source()));
                // The middle of the box round something uneven goes a little as it turns.
                QVERIFY(QLineF(app.backend.world().objects.value("a").center(), at).length() < 0.55);
                QVERIFY(!app.backend.setProperty("angle", "much"));
            }
    }

    void takesPiInARange() {
        App app;
        start(app, "a = Axes(x_range=[0, 5, 1])\nself.add(a)\nself.wait()");
        app.backend.select("a");
        QVERIFY(app.backend.setProperty("x_range", "0, 2pi, pi/2"));
        QVERIFY2(app.backend.source().contains("x_range=[0, 2*np.pi, np.pi/2]"), qPrintable(app.backend.source()));
        QVERIFY(std::abs(app.backend.world().objects.value("a").range.y() - 2 * M_PI) < 1e-9);
        QVERIFY(app.backend.setProperty("x_range", app.backend.properties().value("fields").toList()[0].toMap().value("value").toString()));
        QVERIFY(std::abs(app.backend.world().objects.value("a").range.y() - 2 * M_PI) < 1e-9);
        QVERIFY(!app.backend.setProperty("x_range", "0, zz"));
    }

    void stopsWhereAGraphDoes() {
        App app;
        start(app, "axes = Axes(x_range=[0, 8, 1], y_range=[-2, 2, 1])\ng = axes.plot(lambda x: np.sin(x))\na = Dot().move_to([0, -3, 0])\nself.add(axes, g, a)\nself.wait()");
        const auto put = [&](double x, double y) {
            const QPointF to = app.backend.world().objects.value("axes").coordinates.map(QPointF(x, y));
            app.backend.select("a");
            app.backend.beginDrag();
            app.backend.dragBy(to - app.backend.world().objects.value("a").center(), 0.2);
            app.backend.endDrag();
            return app.backend.world().objects.value("axes").coordinates.inverted().map(app.backend.world().objects.value("a").center());
        };
        for (const QPointF &want : {QPointF(0, 0), QPointF(M_PI, 0), QPointF(M_PI / 2, 1), QPointF(3 * M_PI / 2, -1)}) {
            const QPointF got = put(want.x() + 0.06, want.y() + 0.03);
            QVERIFY2(QLineF(got, want).length() < 0.02, qPrintable(QString("%1 %2").arg(got.x()).arg(got.y())));
        }
        // Anywhere else it stays where it was put on the graph.
        const QPointF got = put(1, std::sin(1.0));
        QVERIFY(QLineF(got, QPointF(1, std::sin(1.0))).length() < 0.02);
        // And an x that is typed keeps it there, too, moving along.
        app.backend.setAnimating(true);
        QVERIFY(app.backend.setProperty("x", "2"));
        const Object dot = app.backend.world().objects.value("a");
        QVERIFY(std::abs(dot.center().x() - 2) < 0.01);
        const QPointF there = app.backend.world().objects.value("axes").coordinates.inverted().map(dot.center());
        QVERIFY(std::abs(there.y() - std::sin(there.x())) < 0.01);
        QVERIFY2(app.backend.source().contains("MoveAlongPath(a, g"), qPrintable(app.backend.source()));
        app.backend.startMove();
        QVERIFY(app.backend.setProperty("x", "3"));
        QCOMPARE(app.backend.source().count("MoveAlongPath(a, g"), 2);
        QVERIFY(std::abs(app.backend.world().objects.value("a").center().x() - 3) < 0.01);
    }
};

QTEST_MAIN(BackendTests)
#include "backend_tests.moc"
