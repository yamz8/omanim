#include <QtTest>

#include "edits.h"
#include "equations.h"
#include "scene.h"

namespace {

QString scene(const QString &body) {
    QString text = "from manim import *\n\n\nclass Demo(Scene):\n    def construct(self):\n";
    for (const QString &line : body.split('\n'))
        text += line.isEmpty() ? "\n" : "        " + line + '\n';
    return text;
}

QPointF center(const Scene &scene, const QString &name, double time) { return scene.at(time).objects.value(name).center(); }

bool near(QPointF a, QPointF b) { return qAbs(a.x() - b.x()) < 0.01 && qAbs(a.y() - b.y()) < 0.01; }

const QString moving = scene("circle = Circle(radius=1, color=BLUE).move_to([-3, 0, 0])\n"
                             "self.play(Create(circle))\n"
                             "self.play(circle.animate.move_to([3, 0, 0]), run_time=2)\n"
                             "self.wait(1)");

} // namespace

class SceneTests : public QObject {
    Q_OBJECT

private slots:
    void readsStatementsOverLines() {
        const Scene s = Scene::read(scene("a = Text(\n    \"one ) # two\",  # a comment )\n    font_size=30,\n)\nself.play(\n    Write(a),\n    run_time=3,\n)"));
        QVERIFY(s.problem.message.isEmpty());
        QCOMPARE(s.steps.size(), 2);
        QCOMPARE(s.duration, 3.0);
        QCOMPARE(s.understoodSteps(), 2);
    }

    void saysWhereABracketIsOpen() {
        const Scene s = Scene::read(scene("a = Circle(\nb = Square()"));
        QCOMPARE(s.problem.line, 6);
    }

    void survivesOddText() {
        // Whatever is typed, reading it ends and does not crash.
        const QStringList odd{"", "class A(Scene):", "class A(Scene):\n def construct(self):\n  a = (((", "'''", "\\", "a = f(,)", "x = 1e+",
                              scene("self.play()"), scene("self.play(1, *a, **b)"), scene("a = -"), scene("a = [1, 2"), scene("circle.animate"),
                              scene("a = Star(n=2)\nb = Line([0,0,0],[0,0,0])\nc = Arrow([1,1,0],[1,1,0])\nd = Text('')\nself.add(a,b,c,d)"),
                              scene("a = " + QString(5000, '(') + QString(5000, ')')), scene("a = " + QString(5000, '-') + '1')};
        for (const QString &text : odd)
            Scene::read(text).at(0.5);
        for (int i = 0; i < moving.size(); ++i)
            Scene::read(moving.left(i)).at(1);
    }

    void movesAsManimDoes() {
        const Scene s = Scene::read(moving);
        QCOMPARE(s.duration, 4.0);
        QVERIFY(near(center(s, "circle", 1), {-3, 0}));
        QVERIFY(near(center(s, "circle", 2), {0, 0}));
        // Manim's smooth(0.25) is 0.0702.
        QVERIFY(near(center(s, "circle", 1.5), {-3 + 6 * 0.0701, 0}));
        QVERIFY(near(center(s, "circle", 4), {3, 0}));
        QVERIFY(s.at(0).shown.contains("circle"));
    }

    void placesBesideAndAtEdges() {
        const Scene s = Scene::read(scene("a = Circle()\nb = Square().next_to(a, RIGHT)\nc = Square().to_edge(UP)\nd = Square().to_corner(UL)\n"
                                          "e = Dot(a.get_top())\nr = 2\nf = Dot().shift(UP * r + LEFT)"));
        QCOMPARE(s.understoodSteps(), 7);
        QVERIFY(near(center(s, "b", 0), {2.25, 0}));
        QVERIFY(near(center(s, "c", 0), {0, 2.5}));
        QVERIFY(near(center(s, "d", 0), {-5.611, 2.5}));
        QVERIFY(near(center(s, "e", 0), {0, 1}));
        QVERIFY(near(center(s, "f", 0), {-1, 2}));
    }

    void showsAndHides() {
        const Scene s = Scene::read(scene("a = Circle()\nb = Square()\nself.add(a)\nself.play(ReplacementTransform(a, b))\nself.play(FadeOut(b))"));
        QCOMPARE(s.at(0.5).shown, QStringList{"a"});
        QCOMPARE(s.at(1).shown, QStringList{"b"});
        QCOMPARE(s.at(2).shown, QStringList());
    }

    void turnsIntoAShapeMadeOnTheSpot() {
        const Scene s = Scene::read(scene("a = Circle()\nself.add(a)\nself.play(Transform(a, Square(side_length=4)))"));
        QCOMPARE(s.understoodSteps(), 3);
        QCOMPARE(s.at(1).objects.value("a").bounds().width(), 4.0);
    }

    void marksWhatOnlyManimShows() {
        const Scene s = Scene::read(scene("a = Circle()\nfor i in range(3):\n    self.play(a.animate.shift(UP))\nax = Axes()\nself.play(LaggedStart(Create(a)), run_time=2)\nself.wait()"));
        QCOMPARE(s.steps.size(), 5);
        QCOMPARE(s.understoodSteps(), 2);
        QCOMPARE(s.duration, 3.0);
        QCOMPARE(s.steps[1].line, 7);
    }

    void picksAmongScenes() {
        const QString two = moving + "\n\nclass Other(ThreeDScene):\n    def construct(self):\n        self.wait(5)\n";
        QCOMPARE(Scene::read(two).name, QString("Demo"));
        QCOMPARE(Scene::read(two).names, (QStringList{"Demo", "Other"}));
        QCOMPARE(Scene::read(two, "Other").duration, 5.0);
    }

    void addsAtThePlayhead() {
        const Scene s = Scene::read(moving);
        const Edit edit = Editor(moving, s).addObject("Circle", {1, 2}, 1);
        QCOMPARE(edit.name, QString("circle2"));
        QCOMPARE(edit.time, 2.0);
        const QString text = edit.applied(moving);
        // Everything that was there still is, in its place.
        QVERIFY(text.startsWith(moving.left(moving.indexOf("        self.play(circle.animate"))));
        QVERIFY(text.contains("self.play(Create(circle))\n        circle2 = Circle(radius=1, color=BLUE, fill_opacity=0.5).move_to([1, 2, 0])\n"
                              "        self.play(Create(circle2))\n        self.play(circle.animate"));
        QCOMPARE(Scene::read(text).duration, 5.0);
    }

    void correctsTheLastPlacing() {
        const Scene s = Scene::read(moving);
        const Editor editor(moving, s);
        // Before it moves, where it is made; afterwards, where it went.
        QVERIFY(editor.place("circle", {0, 1}, 1, false).applied(moving).contains("color=BLUE).move_to([0, 1, 0])"));
        QVERIFY(editor.place("circle", {0, 1}, 4, false).applied(moving).contains("animate.move_to([0, 1, 0])"));
    }

    void keepsWhatItReplacesAround() {
        const QString text = scene("a = Circle().shift(UP)  # up\nself.add(a)\nself.wait()");
        const Scene s = Scene::read(text);
        const QString after = Editor(text, s).place("a", {2, 0}, 0, false).applied(text);
        QVERIFY2(after.contains("a = Circle().shift(UP).move_to([2, 0, 0])  # up"), qPrintable(after));
    }

    void animatesInOneStep() {
        const QString text = scene("a = Circle()\nself.add(a)\nself.wait()");
        const Edit first = Editor(text, Scene::read(text)).place("a", {2, 0}, 1, true);
        const QString once = first.applied(text);
        QCOMPARE(first.time, 2.0);
        const QString twice = Editor(once, Scene::read(once)).place("a", {3, 1}, 2, true).applied(once);
        const QString grown = Editor(twice, Scene::read(twice)).resize("a", 2, 2, true).applied(twice);
        QVERIFY2(grown.contains("self.wait()\n        self.play(a.animate.move_to([3, 1, 0]).scale(2))\n"), qPrintable(grown));
        QVERIFY(near(center(Scene::read(grown), "a", 2), {3, 1}));
    }

    void movesALineByItsEnds() {
        const QString text = scene("line = Line(start=[-1, 0, 0], end=[1, 0, 0])\nself.add(line)\nself.wait()");
        const QString after = Editor(text, Scene::read(text)).place("line", {1, 1}, 0, false).applied(text);
        QVERIFY2(after.contains("start=[0, 1, 0], end=[2, 1, 0]"), qPrintable(after));
    }

    void turnsAndSizesAndPaints() {
        const Scene s = Scene::read(moving);
        const Editor editor(moving, s);
        QVERIFY(editor.resize("circle", 1.5, 1, false).applied(moving).contains("radius=1.5"));
        QVERIFY(editor.paint("circle", "RED", 1, false).applied(moving).contains("color=RED"));
        const QString turned = editor.turn("circle", 15, 1, false).applied(moving);
        QVERIFY(turned.contains(".rotate(15 * DEGREES)"));
        QVERIFY(Editor(turned, Scene::read(turned)).turn("circle", 15, 1, false).applied(turned).contains(".rotate(30 * DEGREES)"));
        QVERIFY(editor.setArgument("circle", "fill_opacity", "0.5").applied(moving).contains("color=BLUE, fill_opacity=0.5)"));
    }

    void removesAnObjectAndItsAnimations() {
        const QString text = scene("a = Circle()\nb = Square()\nself.play(Create(a), Create(b), run_time=2)\nself.play(FadeOut(a))\nself.wait(1)");
        const QString after = Editor(text, Scene::read(text)).removeObject("a").applied(text);
        QCOMPARE(after, scene("b = Square()\nself.play(Create(b), run_time=2)\nself.wait(1)"));
        const QString used = scene("a = Circle()\nb = Square().next_to(a, UP)\nself.add(a, b)");
        QVERIFY(Editor(used, Scene::read(used)).removeObject("a").error.contains("line 7"));
        const QString only = scene("a = Circle()");
        QCOMPARE(Editor(only, Scene::read(only)).removeObject("a").applied(only), scene("pass"));
    }

    void timesAndOrdersSteps() {
        const Scene s = Scene::read(moving);
        const Editor editor(moving, s);
        QVERIFY(editor.setDuration(1, 2.5).applied(moving).contains("self.play(Create(circle), run_time=2.5)"));
        QVERIFY(editor.setDuration(3, 0.5).applied(moving).contains("self.wait(0.5)"));
        QVERIFY(editor.setAnimation(1, 0, "FadeIn").applied(moving).contains("self.play(FadeIn(circle))"));
        const QString swapped = editor.moveStep(3, -1).applied(moving);
        QVERIFY(swapped.indexOf("self.wait(1)") < swapped.indexOf("animate"));
        // A play can't come before what it plays is made.
        const QString two = scene("a = Circle()\nself.play(Create(a))\nb = Square()\nself.play(Create(b))\nself.play(ReplacementTransform(a, b))");
        QCOMPARE(Editor(two, Scene::read(two)).moveStep(3, -1).error, QString());
        QVERIFY(!Editor(two, Scene::read(two)).moveStep(3, 1).error.isEmpty());
    }

    void playsTwoTogether() {
        const QString text = scene("a = Circle()\nself.play(Create(a))\nb = Square()\nself.play(FadeIn(b), run_time=2)");
        const Edit edit = Editor(text, Scene::read(text)).joinPrevious(3);
        QCOMPARE(edit.error, QString());
        QCOMPARE(edit.applied(text), scene("a = Circle()\nb = Square()\nself.play(Create(a), FadeIn(b))"));
        QVERIFY(!Editor(moving, Scene::read(moving)).joinPrevious(2).error.isEmpty());
    }

    void quotesForPython() {
        QCOMPARE(Py::quoted("a \"b\""), QString("\"a \\\"b\\\"\""));
        QCOMPARE(Py::quoted("\\frac"), QString("r\"\\frac\""));
        for (const QString &text : {QString("x\\"), QString("\\\"\n"), QString("tab\t'"), QString("\\n")}) {
            const QString code = Py::quoted(text);
            QCOMPARE(Py::expression(code, 0, int(code.size())).text, text);
        }
    }

    void setsEquationsWithTypst() {
        QSignalSpy changed(&Equations::instance(), &Equations::changed);
        QVERIFY(Equations::instance().outlines("a/b").isEmpty());
        QTRY_VERIFY_WITH_TIMEOUT(!changed.isEmpty(), 20000);
        // Two letters and the bar between them.
        QCOMPARE(Equations::instance().outlines("a/b").size(), 3);
        Equations::instance().outlines("frac(1");
        QTRY_VERIFY_WITH_TIMEOUT(!Equations::instance().error("frac(1").isEmpty(), 20000);
    }
};

QTEST_MAIN(SceneTests)
#include "scene_tests.moc"
