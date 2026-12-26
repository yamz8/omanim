#include <QTemporaryDir>
#include <QtTest>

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
        app.backend.save();
        QVERIFY(app.backend.conflict());
        QCOMPARE(read(path), theirs);
        app.backend.save();
        QCOMPARE(read(path), theirs);
        app.backend.keepMine();
        app.backend.save();
        QCOMPARE(read(path), app.backend.source().toUtf8());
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
        QVERIFY(!app.backend.properties().contains("ends"));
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
        // The circle's edge, a unit right of the middle, in Manim's red.
        QCOMPARE(image.pixelColor(960 + 135, 540), QColor("#FC6255"));
        QCOMPARE(image.pixelColor(960, 540), QColor(Qt::black));
    }
};

QTEST_MAIN(BackendTests)
#include "backend_tests.moc"
