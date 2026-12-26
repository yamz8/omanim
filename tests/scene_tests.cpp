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

    void drawsGraphsOnTheirAxes() {
        const Scene s = Scene::read(scene("axes = Axes(x_range=[0, 4], y_range=[0, 4, 2], x_length=8, y_length=4, tips=False).move_to([1, 1, 0])\n"
                                          "graph = axes.plot(lambda x: x**2 / 4 + np.sin(0), color=RED)\ndot = Dot(axes.c2p(4, 4))\nself.add(axes, graph, dot)"));
        QCOMPARE(s.understoodSteps(), 4);
        const World world = s.at(0);
        const QPainterPath path = world.objects.value("graph").parts[0].path;
        QVERIFY(near(path.currentPosition(), world.objects.value("dot").center()));
        QVERIFY(near(world.objects.value("axes").center(), {1, 1}));
    }

    void leavesGraphsManimCantDrawToIt() {
        // Each of these is blank in Manim's film.
        for (const char *function : {"1 / x", "np.log(x)", "np.sqrt(x)", "x**0.5", "np.arcsin(x)", "open(x)", "missing(x) + 1"})
            QVERIFY2(!Scene::read(scene(QString("a = Axes(x_range=[-5, 5])\ng = a.plot(lambda x: %1)").arg(function))).steps[1].understood, function);
        for (const char *graph : {"np.sqrt(x), x_range=[0, 5]", "np.log(x), x_range=[0.01, 5]", "1 / x, x_range=[-4.55, 5]", "np.tan(x)"})
            QVERIFY2(Scene::read(scene(QString("a = Axes(x_range=[-5, 5])\ng = a.plot(lambda x: %1)").arg(graph))).steps[1].understood, graph);
        QVERIFY(!Scene::read(scene("d = Axes(x_range=[0, 1e9, 1e-9])")).steps[0].understood);
    }

    void addsAGraphWithAxesOrOnThem() {
        const QString text = Editor::starter();
        const QString made = Editor(text, Scene::read(text)).addGraph({}, 0).applied(text);
        const Scene s = Scene::read(made);
        QCOMPARE(s.understoodSteps(), int(s.steps.size()));
        QVERIFY(s.at(2).shown.contains("graph"));
        const Edit second = Editor(made, s).addGraph("axes", 2);
        QCOMPARE(second.name, QString("graph2"));
        QCOMPARE(second.applied(made).count("Axes("), 1);
    }

    void animatesSeveralInOnePlay() {
        const QString text = scene("a = Circle()\nb = Square()\nself.add(a, b)\nself.wait()");
        const Scene before = Scene::read(text);
        const Editor editor(text, before);
        const Edit edit = editor.together({editor.place("a", {1, 0}, 1, true), editor.place("b", {2, 0}, 1, true)}, 1);
        const QString once = edit.applied(text);
        QVERIFY2(once.contains("self.play(a.animate.move_to([1, 0, 0]), b.animate.move_to([2, 0, 0]))"), qPrintable(once));
        QCOMPARE(edit.time, 2.0);
        // One of them alone, then both: still the one play.
        const Scene after = Scene::read(once);
        const Editor again(once, after);
        const QString twice = again.together({again.place("a", {3, 0}, 2, true), again.place("b", {4, 0}, 2, true)}, 2).applied(once);
        QCOMPARE(twice.count("self.play"), 1);
        const QString one = editor.place("a", {1, 0}, 1, true).applied(text);
        const Scene oneScene = Scene::read(one);
        const Editor joining(one, oneScene);
        const QString joined = joining.together({joining.place("a", {5, 0}, 2, true), joining.place("b", {4, 0}, 2, true)}, 2).applied(one);
        QVERIFY2(joined.contains("self.play(a.animate.move_to([5, 0, 0]), b.animate.move_to([4, 0, 0]))"), qPrintable(joined));
    }

    void keepsAnArrowsHeadAsItIsScaled() {
        const Scene s = Scene::read(scene("a = Arrow(start=[-2, 0, 0], end=[2, 0, 0], buff=0)\nb = Arrow(start=[-2, 0, 0], end=[2, 0, 0], buff=0).scale(0.5)\nself.add(a, b)"));
        const World world = s.at(0);
        const Object whole = world.objects.value("a"), half = world.objects.value("b");
        QVERIFY(qAbs(whole.parts[1].path.boundingRect().width() - half.parts[1].path.boundingRect().width()) < 1e-6);
        QVERIFY(qAbs(half.bounds().width() - 2) < 1e-6);
    }

    void sizesAcrossAndUpApart() {
        const QString text = scene("r = Rectangle(width=2, height=1)\nself.add(r)");
        const Scene s = Scene::read(text);
        QVERIFY(Editor(text, s).resize("r", 2, 1, 0, false).applied(text).contains("width=4, height=1)"));
        const QString turned = scene("r = Rectangle(width=2, height=1).rotate(PI / 2)\nself.add(r)");
        const Scene t = Scene::read(turned);
        QVERIFY(Editor(turned, t).resize("r", 2, 1, 0, false).applied(turned).contains("width=4, height=2)"));
    }

    void marksWhatOnlyManimShows() {
        const Scene s = Scene::read(scene("a = Circle()\nfor i in range(3):\n    self.play(a.animate.shift(UP))\nax = ThreeDAxes()\nself.play(LaggedStart(Create(a)), run_time=2)\nself.wait()"));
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
        const QString grown = Editor(twice, Scene::read(twice)).resize("a", 2, 2, 2, true).applied(twice);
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
        QVERIFY(editor.resize("circle", 1.5, 1.5, 1, false).applied(moving).contains("radius=1.5"));
        QVERIFY(editor.paint("circle", "RED", 1, false).applied(moving).contains("color=RED"));
        const QString turned = editor.turn("circle", 15, 1, false).applied(moving);
        QVERIFY(turned.contains(".rotate(15 * DEGREES)"));
        QVERIFY(Editor(turned, Scene::read(turned)).turn("circle", 15, 1, false).applied(turned).contains(".rotate(30 * DEGREES)"));
        QVERIFY(editor.setArgument("circle", "fill_opacity", "0.5").applied(moving).contains("color=BLUE, fill_opacity=0.5)"));
    }

    void removesAnObjectAndItsAnimations() {
        const QString text = scene("a = Circle()\nb = Square()\nself.play(Create(a), Create(b), run_time=2)\nself.play(FadeOut(a))\nself.wait(1)");
        const QString after = Editor(text, Scene::read(text)).removeObjects({"a"}).applied(text);
        QCOMPARE(after, scene("b = Square()\nself.play(Create(b), run_time=2)\nself.wait(1)"));
        const QString used = scene("a = Circle()\nb = Square().next_to(a, UP)\nself.add(a, b)");
        QVERIFY(Editor(used, Scene::read(used)).removeObjects({"a"}).error.contains("line 7"));
        const QString only = scene("a = Circle()");
        QCOMPARE(Editor(only, Scene::read(only)).removeObjects({"a"}).applied(only), scene("pass"));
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

    // The numbers are Manim's own point_from_proportion().
    void divides_data() {
        QTest::addColumn<QString>("shape");
        QTest::addColumn<QList<QPointF>>("at");
        QTest::newRow("square") << "Square(side_length=2)" << QList<QPointF>{{1, 1}, {0.2, 1}, {-1, 0.6}, {-1, -1}, {1, -0.6}};
        QTest::newRow("rectangle") << "Rectangle(width=4, height=2)" << QList<QPointF>{{2, 1}, {0.8, 1}, {-1.6, 1}, {-2, -1}, {1.6, -1}};
        QTest::newRow("triangle") << "Triangle()" << QList<QPointF>{{0, 1}, {-0.26, 0.55}, {-0.779, -0.35}, {0, -0.5}, {0.52, 0.1}};
        QTest::newRow("star") << "Star()" << QList<QPointF>{{0, 1}, {-0.225, 0.309}, {-0.363, -0.118}, {0, -0.382}, {0.951, 0.309}};
        QTest::newRow("line") << "Line([-1, 0, 0], [1, 0, 0])" << QList<QPointF>{{-1, 0}, {-0.8, 0}, {-0.4, 0}, {0, 0}, {0.6, 0}};
        QTest::newRow("ellipse") << "Ellipse(width=4, height=2)" << QList<QPointF>{{2, 0}, {1.412, 0.708}, {-0.518, 0.966}, {-2, 0}, {0.518, -0.966}};
        QTest::newRow("turned circle") << "Circle().rotate(PI / 2)" << QList<QPointF>{{0, 1}, {-0.587, 0.81}, {-0.951, -0.309}, {0, -1}, {0.951, 0.309}};
    }
    void divides() {
        QFETCH(QString, shape);
        QFETCH(QList<QPointF>, at);
        const QPainterPath path = Scene::read(scene("a = " + shape)).at(0).objects.value("a").parts[0].path;
        const double proportions[] = {0, 0.1, 0.3, 0.5, 0.8};
        for (int i = 0; i < 5; ++i) {
            const QPointF here = pointAlong(path, proportions[i]);
            QVERIFY2(near(here, at[i]), qPrintable(QString("%1: %2, %3").arg(proportions[i]).arg(here.x()).arg(here.y())));
            QVERIFY(qAbs(nearestAlong(path, here) - proportions[i]) < 0.001 || proportions[i] == 0);
        }
    }

    void ridesAlongAPath() {
        const Scene s = Scene::read(scene("c = Circle(radius=2)\nd = Dot()\nself.add(c, d)\nself.play(MoveAlongPath(d, c), rate_func=linear)\n"
                                          "self.play(MoveAlongPath(d, c, rate_func=lambda t: (0.9 + 0.2 * smooth(t)) % 1))\nself.play(d.animate.move_to(c.get_start()))"));
        // A rate_func given to play() itself is one the canvas knows, too.
        QCOMPARE(s.understoodSteps(), int(s.steps.size()));
        const QPointF quarter = center(s, "d", 0.25);
        QVERIFY(near(quarter, {0, 2}));
        QVERIFY(near(center(s, "d", 0.9999), {2, 0}));
        QVERIFY(near(center(s, "d", 1.25), {1.716, -1.0273}));
        QVERIFY(near(center(s, "d", 1.5), {2, 0}));
        QVERIFY(near(center(s, "d", 2), {1.6192, 1.174}));
        QVERIFY(near(center(s, "d", 3), {2, 0}));
        // Off the end of the path Manim stops, and through text there is none.
        for (const char *ride : {"MoveAlongPath(d, c, rate_func=lambda t: 2 * t)", "MoveAlongPath(d, t)", "MoveAlongPath(d, c, rate_func=lambda t: other(t))"})
            QVERIFY2(!Scene::read(scene(QString("c = Circle()\nd = Dot()\nt = Text('a')\nself.play(%1)").arg(ride))).steps.last().understood, ride);
    }

    void followsAPath() {
        const QString body = "axes = Axes()\ngraph = axes.plot(lambda x: np.sin(x))\nring = Circle(radius=2)\ndot = Dot().move_to([%1, 0])\nself.add(axes, graph, ring, dot)\nself.wait()";
        const auto after = [&](const QString &at, const QString &path) {
            const QString text = scene(body.arg(at));
            const Scene before = Scene::read(text);
            const Edit edit = Editor(text, before).follow("dot", path, 1);
            const Scene s = Scene::read(edit.applied(text));
            return edit.error + (s.understoodSteps() == s.steps.size() ? "" : "lost ") + edit.applied(text).section("self.wait()", 1).simplified();
        };
        QCOMPARE(after("5, 3", "ring"), QString("self.play(dot.animate.move_to(ring.get_start())) self.play(MoveAlongPath(dot, ring), run_time=2)"));
        QCOMPARE(after("2, 0", "ring"), QString("self.play(MoveAlongPath(dot, ring), run_time=2)"));
        QCOMPARE(after("0, 2", "ring"), QString("self.play(MoveAlongPath(dot, ring, rate_func=lambda t: (0.25 + smooth(t)) % 1), run_time=2)"));
        QCOMPARE(after("0, 0", "graph"), QString("self.play(MoveAlongPath(dot, graph, rate_func=lambda t: 0.5 + 0.5 * smooth(t)), run_time=2)"));
        QVERIFY(!after("0, 0", "axes").contains("play"));
        QVERIFY(!after("0, 0", "dot").contains("play"));
    }

    void bendsAMoveAlongItsPath() {
        const QString text = scene("ring = Circle(radius=2)\ndot = Dot().move_to([2, 0, 0])\nself.add(ring, dot)\nself.play(dot.animate.move_to([0, -2, 0]))");
        const Scene before = Scene::read(text);
        const QString bent = Editor(text, before).bend("dot", "ring", 1).applied(text);
        QVERIFY2(bent.contains("self.play(MoveAlongPath(dot, ring, rate_func=lambda t: (1 - 0.25 * smooth(t)) % 1))") || bent.contains("lambda t: (0 - 0.25 * smooth(t)) % 1"), qPrintable(bent));
        const Scene after = Scene::read(bent);
        QVERIFY(near(center(after, "dot", 0.5), {std::sqrt(2), -std::sqrt(2)}));
        // Dragged again it is corrected: straight, until it is back on the ring.
        const Editor again(bent, after);
        QVERIFY(again.place("dot", {3, 3}, 1, true).applied(bent).contains("self.play(dot.animate.move_to([3, 3, 0]))"));
        QVERIFY(again.place("dot", {0, 2}, 1, false).applied(bent).contains("0.25 * smooth"));
        QVERIFY(!again.place("dot", {3, 3}, 1, false).error.isEmpty());
        // Unless a move of its own was asked for.
        const QString more = Editor(bent, after, true).place("dot", {3, 3}, 1, true).applied(bent);
        QCOMPARE(more.count("self.play"), 2);
    }

    void obeysTheEasingOfPlay() {
        const Scene s = Scene::read(scene("a = Circle()\nself.play(a.animate.move_to([4, 0, 0]), rate_func=linear)\nself.play(a.animate.move_to([0, 0, 0]), lag_ratio=0.5)"));
        QVERIFY(near(center(s, "a", 0.25), {1, 0}));
        QVERIFY(!s.steps.last().understood);
    }

    void neverRidesOffTheEnd() {
        // 0.1234 + 0.8766 and its like must not come to more than 1 in Python.
        const QString text = scene("line = Line([-7, 0, 0], [7, 0, 0])\nself.add(line)\nself.wait()");
        for (int i = 1; i < 140; ++i) {
            const QString with = QString(text).replace("self.wait()", QString("dot = Dot().move_to([%1, 0, 0])\n        self.add(dot)\n        self.wait()").arg(-7 + i / 10.0));
            const Edit edit = Editor(with, Scene::read(with)).follow("dot", "line", 1);
            QVERIFY2(edit.error.isEmpty(), qPrintable(edit.error));
            const QStringList sum = edit.applied(with).section("lambda t: ", 1).section(" * smooth", 0, 0).split(" + ");
            QVERIFY2(sum.size() == 2 && sum[0].toDouble() + sum[1].toDouble() <= 1, qPrintable(edit.applied(with)));
        }
    }

    void duplicatesAsTheyAre() {
        const QString text = scene("circle = Circle(radius=1)\nself.add(circle)\nself.play(circle.animate.move_to([3, 0, 0]).scale(2).set_color(RED))\n"
                                   "line = Line(start=[0, 0, 0], end=[1, 0, 0])\naxes = Axes()\ngraph = axes.plot(lambda x: x)\nself.add(line, axes, graph)");
        QStringList made;
        const Scene before = Scene::read(text);
        const QString twice = Editor(text, before).duplicate({"circle", "line", "axes", "graph"}, 1, &made).applied(text);
        QCOMPARE(made, (QStringList{"circle2", "line2", "axes2", "graph2"}));
        QVERIFY2(twice.contains("circle2 = Circle(radius=1).scale(2).set_color(RED).move_to([3.5, -0.5, 0])"), qPrintable(twice));
        QVERIFY(twice.contains("line2 = Line(start=[0.5, -0.5, 0], end=[1.5, -0.5, 0])\n"));
        QVERIFY(twice.contains("graph2 = axes2.plot(lambda x: x)\n"));
        const Scene after = Scene::read(twice);
        QCOMPARE(after.understoodSteps(), int(after.steps.size()));
        QCOMPARE(after.at(9).objects.value("circle2").bounds().width(), 4.0);
    }

    void givesEachGraphItsOwnColor() {
        const QString text = scene("axes = Axes()\ng = axes.plot(lambda x: x, color=BLUE)\nself.add(axes, g)\nself.wait()");
        QVERIFY(Editor(text, Scene::read(text)).addGraph("axes", 1).applied(text).contains("color=YELLOW"));
    }
};

QTEST_MAIN(SceneTests)
#include "scene_tests.moc"
