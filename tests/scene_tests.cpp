#include <QtTest>

#include "colors.h"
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
        QVERIFY(!s.at(0).shown.contains("circle"));
        QVERIFY(s.at(0.1).shown.contains("circle"));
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
        for (const char *graph : {"np.sqrt(x), x_range=[0, 5]", "np.log(x), x_range=[0.01, 5]", "1 / x, x_range=[0.05, 5]", "np.tan(x)"})
            QVERIFY2(Scene::read(scene(QString("a = Axes(x_range=[-5, 5])\ng = a.plot(lambda x: %1)").arg(graph))).steps[1].understood, graph);
        QVERIFY(!Scene::read(scene("d = Axes(x_range=[0, 1e9, 1e-9])")).steps[0].understood);
    }

    void boundsTicksAndSamplesAtTheChosenSpacing() {
        const Scene tiny = Scene::read(scene("a = Axes(x_range=[0, 1e-10, 1e-11], tips=False)\nb = Axes(x_range=[0, 10, 1], tips=False)"));
        const World world = tiny.at(0);
        QCOMPARE(world.objects.value("a").parts.size(), world.objects.value("b").parts.size());
        QCOMPARE(world.objects.value("a").bounds().width(), world.objects.value("b").bounds().width());

        // With no spacing of its own, the wider plot inherits the fine ticks.
        const Scene plots = Scene::read(scene("a = Axes(x_range=[0, 1, 0.01])\ng = a.plot(lambda x: x, x_range=[0, 11])\n"
                                              "h = a.plot(lambda x: x, x_range=[0, 11, 0.1])"));
        QVERIFY(!plots.steps[1].understood);
        QVERIFY(plots.steps[2].understood);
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

    void followsAfterAnUnreadLine() {
        const Scene s = Scene::read(scene("dot = Dot()\nline = Line([-1, 0, 0], [1, 0, 0])\n"
                                          "slope = DecimalNumber(0)\n"
                                          "line.add_updater(lambda m: m.move_to(dot.get_center()), call_updater=True)\n"
                                          "self.add(dot, line)\n"
                                          "self.play(dot.animate.move_to([2, 0, 0]))"));
        QVERIFY(s.problem.message.isEmpty());
        QVERIFY(!s.steps[2].understood);
        QCOMPARE(s.steps[2].why, QString("unknown call DecimalNumber"));
        // Check already called the walk on-canvas. The picture has to agree.
        QVERIFY(s.steps.last().understood);
        QVERIFY(near(center(s, "dot", s.duration), {2, 0}));
        QVERIFY(near(center(s, "line", s.duration), {2, 0}));
    }

    void doesNotTrustAPlayOfAnUnreadObject() {
        const Scene s = Scene::read(scene("axes = Axes(axis_config={\"include_numbers\": True})\nself.play(Create(axes))"));
        QVERIFY(!s.steps[0].understood);
        QCOMPARE(s.steps[0].why, QString("unknown keyword axis_config"));
        QVERIFY(!s.steps[1].understood);
        QCOMPARE(s.steps[1].why, QString("axes was built by code the canvas can't read"));
        QVERIFY(s.at(s.duration).shown.contains("axes"));
    }

    void saysWhenABlockHidesTime() {
        const Scene s = Scene::read(scene("self.play(Create(Circle()), run_time=4)\nfor i in range(3):\n    self.play(Create(Dot()), run_time=1)\n"));
        QCOMPARE(s.duration, 4.0);
        QVERIFY(!s.durationComplete);
        QVERIFY(s.steps.last().hidesTime);
        QCOMPARE(s.steps.last().why, QString("a block; the plays inside are not timed"));
        const Scene plain = Scene::read(scene("a = Circle()\nif False:\n    a.set_color(RED)\nself.add(a)"));
        QVERIFY(plain.durationComplete);
        QVERIFY(!plain.steps[1].hidesTime);
        QCOMPARE(plain.steps[1].why, QString("a block the canvas doesn't run"));
    }

    void namesWhatItCouldNotRead() {
        const Scene graph = Scene::read(scene("a = Axes()\ng = a.plot(lambda x: math.factorial(2) + x)"));
        QVERIFY(!graph.steps[1].understood);
        QCOMPARE(graph.steps[1].why, QString("unknown function factorial"));
        QVERIFY(!graph.at(0).objects.contains("g"));
        const Scene lagged = Scene::read(scene("d = Dot()\nself.play(FadeIn(d), lag_ratio=0.2)"));
        QVERIFY(!lagged.steps.last().understood);
        QCOMPARE(lagged.steps.last().why, QString("unknown keyword lag_ratio"));
    }

    void doesNotAddListsAsPoints() {
        const Scene bad = Scene::read(scene("d = Dot().move_to([1, 0, 0] + [0, 1, 0])"));
        QVERIFY(!bad.steps[0].understood);
        const Scene good = Scene::read(scene("d = Dot().move_to(np.array([1, 0, 0]) + np.array([0, 1, 0]))"));
        QVERIFY(good.steps[0].understood);
        QVERIFY(near(center(good, "d", 0), {1, 1}));
        // A point plus a list is what Manim runs, and what the skill shows.
        const Scene label = Scene::read(scene("d = Dot([1, 0, 0])\nl = Dot().move_to(d.get_center() + [0, 1, 0])"));
        QVERIFY(label.understoodSteps() == label.steps.size());
        QVERIFY(near(center(label, "l", 0), {1, 1}));
    }

    void doesNotTrustAListAsAFadeShift() {
        const Scene s = Scene::read(scene("a = Square()\nself.play(FadeIn(a, shift=[0.28, 0.21, 0]))"));
        QVERIFY(!s.steps.last().understood);
        const Scene ok = Scene::read(scene("a = Square()\nself.play(FadeIn(a, shift=UP))"));
        QVERIFY(ok.steps.last().understood);
    }

    void samplesAGraphAsManimDoes() {
        const Scene s = Scene::read(scene("a = Axes(x_range=[-1, 1, 1])\ng = a.plot(lambda x: x ** 2)"));
        QVERIFY(s.steps[1].understood);
        // 0.01 over [-1, 1] is 200 intervals. The old tick/10 spacing was 20.
        QVERIFY(s.at(0).objects.value("g").parts[0].path.elementCount() > 100);
    }

    void aJoiningLineMayHaveNoLength() {
        const Scene s = Scene::read(scene("a = Dot()\nb = Dot()\nline = Line()\n"
                                          "line.add_updater(lambda m: m.put_start_and_end_on(a.get_center(), b.get_center()), call_updater=True)\n"
                                          "self.add(a, b, line)\n"
                                          "self.play(a.animate.move_to([1, 0, 0]))"));
        QVERIFY(s.steps.last().understood);
        QVERIFY(near(center(s, "a", s.duration), {1, 0}));
    }

    void colorsAxesAndEndsAnArrowAtItsTip() {
        const Scene axes = Scene::read(scene("a = Axes(color=BLUE)"));
        QVERIFY(axes.steps[0].understood);
        QCOMPARE(axes.at(0).objects.value("a").parts[0].stroke, manimColor("BLUE"));
        const Scene arrow = Scene::read(scene("a = Arrow([0, 0, 0], [2, 0, 0], buff=0)\nd = Dot(a.get_end())"));
        QVERIFY(arrow.understoodSteps() == arrow.steps.size());
        QVERIFY(near(center(arrow, "d", 0), {2, 0}));
    }

    void scalesAnArrowAboutAPointAndTurnsAboutItsCenter() {
        const Scene scaled = Scene::read(scene("a = Arrow(ORIGIN, RIGHT, buff=0)\nself.play(a.animate.scale(2, about_point=ORIGIN))"));
        QVERIFY(scaled.steps.last().understood);
        const Object grown = scaled.at(scaled.duration).objects.value("a");
        QVERIFY(grown.parts.size() == 2);
        QVERIFY(near(QPointF(grown.parts[0].path.elementAt(0)), {0, 0}));
        QVERIFY(near(QPointF(grown.parts[1].path.elementAt(0)), {2, 0}));
        const Scene turned = Scene::read(scene("l = Line([0, 0, 0], [2, 0, 0])\nl.set_angle(PI / 2)"));
        const QPainterPath path = turned.at(0).objects.value("l").parts[0].path;
        const QPointF start = path.elementAt(0), end = path.elementAt(1);
        QVERIFY(near((start + end) / 2, {1, 0}));
        QVERIFY(qAbs(start.x() - end.x()) < 0.02);
    }

    void seeksBackWithoutReplayingFromTheStart() {
        const Scene s = Scene::read(moving);
        const QPointF end = center(s, "circle", 4);
        const QPointF mid = center(s, "circle", 1.5);
        QVERIFY(near(center(s, "circle", 4), end));
        QVERIFY(near(center(s, "circle", 1.5), mid));
        QVERIFY(near(center(s, "circle", 0.1), center(Scene::read(moving), "circle", 0.1)));
        QVERIFY(!s.at(0).shown.contains("circle"));
    }

    void drawsAPolygonAnArcAndAVector() {
        const Scene triangle = Scene::read(scene("t = Polygon([0, 0, 0], [3, 0, 0], [0, 4, 0], fill_opacity=0.5, color=BLUE)"));
        QVERIFY(triangle.steps[0].understood);
        const QRectF box = triangle.at(0).objects.value("t").bounds();
        QVERIFY(qAbs(box.width() - 3) < 0.01);
        QVERIFY(qAbs(box.height() - 4) < 0.01);
        QCOMPARE(triangle.at(0).objects.value("t").parts[0].fill, manimColor("BLUE"));
        QVERIFY(!Scene::read(scene("t = Polygon([0, 0, 0], [1, 0, 0])")).steps[0].understood);

        const Scene arc = Scene::read(scene("a = Arc(radius=1, start_angle=0, angle=PI / 2)\nd = Dot(a.get_start())\nself.play(MoveAlongPath(d, a))"));
        QVERIFY(arc.understoodSteps() == arc.steps.size());
        const QPainterPath path = arc.at(0).objects.value("a").parts[0].path;
        QVERIFY(near(QPointF(path.elementAt(0)), {1, 0}));
        QVERIFY(near(path.currentPosition(), {0, 1}));

        const Scene vector = Scene::read(scene("v = Vector([2, 0, 0])\nd = Dot(v.get_end())"));
        QVERIFY(vector.understoodSteps() == vector.steps.size());
        QVERIFY(near(center(vector, "d", 0), {2, 0}));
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
        QVERIFY(editor.setArgument("circle", "fill_opacity", "0.5", 0).applied(moving).contains("color=BLUE, fill_opacity=0.5)"));
    }

    void removesAnObjectAndItsAnimations() {
        const QString text = scene("a = Circle()\nb = Square()\nself.play(Create(a), Create(b), run_time=2)\nself.play(FadeOut(a))\nself.wait(1)");
        const QString after = Editor(text, Scene::read(text)).removeObjects({"a"}).applied(text);
        QCOMPARE(after, scene("b = Square()\nself.play(Create(b), run_time=2)\nself.wait(1)"));
        const QString spaced = scene("a = Circle()\nb = Square()\nself.add (a, b)\nself.play (FadeOut(a), FadeOut(b))");
        QCOMPARE(Editor(spaced, Scene::read(spaced)).removeObjects({"a"}).applied(spaced),
                 scene("b = Square()\nself.add (b)\nself.play (FadeOut(b))"));
        const QString used = scene("a = Circle()\nb = Square().next_to(a, UP)\nself.add(a, b)");
        QVERIFY(Editor(used, Scene::read(used)).removeObjects({"a"}).error.contains("line 7"));
        const QString only = scene("a = Circle()");
        QCOMPARE(Editor(only, Scene::read(only)).removeObjects({"a"}).applied(only), scene("pass"));
    }

    void keepsOtherObjectsWithTheSameName() {
        const QString text = scene("d = Dot()\nshape = Circle()\nself.play(Create(shape), FadeIn(d))\nself.play(FadeOut(shape))\n"
                                   "shape = Square()\nself.play(Create(shape))");
        const Scene before = Scene::read(text);
        const Editor editor(text, before);
        const Edit first = editor.removeObjects({"shape"}, 1);
        QVERIFY(first.error.contains("line 10"));
        QCOMPARE(first.applied(text), text);
        // Refuse the entire selection, even if some names are unambiguous.
        const Edit last = editor.removeObjects({"d", "shape"}, 3);
        QVERIFY(last.error.contains("line 7"));
        QCOMPARE(last.applied(text), text);
        QCOMPARE(editor.removeObjects({"d"}, 3).applied(text).count("Create(shape)"), 2);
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
        QCOMPARE(edit.applied(text), scene("a = Circle()\nb = Square()\nself.play(Create(a), FadeIn(b, run_time=2))"));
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

    void keepsLabelsAttached() {
        const QString text = scene("ring = Circle(radius=2)\ndot = Dot().move_to([2, 0, 0])\ntag = Text(\"P\").move_to([2.5, 0.5, 0])\nself.add(ring, dot, tag)\nself.wait()");
        const Scene before = Scene::read(text);
        const QString held = Editor(text, before).attach("tag", "dot", 1).applied(text) + "        self.play(MoveAlongPath(dot, ring))\n";
        QVERIFY2(held.contains("tag.add_updater(lambda m: m.move_to(dot.get_center() + [0.5, 0.5, 0]))"), qPrintable(held));
        const Scene s = Scene::read(held);
        QCOMPARE(s.understoodSteps(), int(s.steps.size()));
        QVERIFY(near(center(s, "tag", 1.5), {-1.5, 0.5}));
        QCOMPARE(attachedTo(s.at(1.5), "tag"), QString("dot"));
        const Editor editor(held, s);
        // Dragged by itself it sits elsewhere beside it.
        const QString moved = editor.place("tag", {2, 1}, 1, false).applied(held);
        QVERIFY2(moved.contains("dot.get_center() + [0, 1, 0]"), qPrintable(moved));
        QVERIFY(!editor.place("tag", {2, 1}, 1, true).error.isEmpty());
        QVERIFY(!editor.follow("tag", "ring", 1).error.isEmpty());
        QVERIFY(!editor.attach("dot", "tag", 1).error.isEmpty());
        // Let go at once it never was; later it stays from there on.
        QVERIFY(!editor.detach("tag", 1).applied(held).contains("updater"));
        const QString freed = editor.detach("tag", 2).applied(held) + "        self.play(dot.animate.move_to([0, 0, 0]))\n";
        QVERIFY(near(center(Scene::read(freed), "tag", 3), {2.5, 0.5}));
        // Without the dot the label stays.
        const QString alone = editor.removeObjects({"dot"}).applied(held);
        QVERIFY(!alone.contains("dot") && alone.contains("tag = "));
        QCOMPARE(Scene::read(alone).understoodSteps(), int(Scene::read(alone).steps.size()));
        // What Manim does in another way is left to it.
        QVERIFY(!Scene::read(held + "        self.play(Rotate(tag, PI))\n").steps.last().understood);
    }

    void readsArgumentsBeforeAnythingMoves() {
        const Scene s = Scene::read(scene("c = Circle()\nd = Dot().move_to([5, 0, 0])\nself.add(c, d)\nself.play(c.animate.move_to([3, 0, 0]), d.animate.move_to(c.get_start()))"));
        QVERIFY(near(center(s, "d", 1), {1, 0}));
        // But a ride is on its path wherever that is by then.
        const Scene r = Scene::read(scene("c = Circle()\nd = Dot()\nself.add(c, d)\nself.play(MoveAlongPath(d, c), c.animate.move_to([3, 0, 0]))"));
        QVERIFY(near(center(r, "d", 1), {4, 0}));
    }

    void leavesEasingsItCantShow() {
        for (const char *play : {"MoveAlongPath(d, c, rate_func=lambda t: 5 * t * (1 - t))", "Indicate(c), rate_func=linear", "Write(c), rate_func=smooth"})
            QVERIFY2(!Scene::read(scene(QString("c = Circle()\nd = Dot()\nself.play(%1)").arg(play))).steps.last().understood, play);
    }

    void setsThePace() {
        const QString text = scene("c = Circle(radius=2)\nd = Dot().move_to([0, 2, 0])\nself.add(c, d)\nself.play(MoveAlongPath(d, c, rate_func=lambda t: (0.25 + smooth(t)) % 1), c.animate.scale(2), run_time=2)");
        const Scene before = Scene::read(text);
        const Editor editor(text, before);
        QCOMPARE(editor.pace(3), QString("smooth"));
        const QString even = editor.setPace(3, "linear").applied(text);
        QVERIFY2(even.contains("(0.25 + linear(t)) % 1), c.animate(rate_func=linear).scale(2), run_time=2"), qPrintable(even));
        const Scene after = Scene::read(even);
        QCOMPARE(Editor(even, after).pace(3), QString("linear"));
        QCOMPARE(Editor(even, after).setPace(3, "smooth").applied(even).count("smooth"), 2);
        QCOMPARE(after.understoodSteps(), int(after.steps.size()));
    }

    void correctsARideKeepingTheRest() {
        const QString text = scene("r = Circle(radius=2)\nd = Dot().move_to([2, 0, 0])\nself.add(r, d)\nself.play(MoveAlongPath(d, r, rate_func=linear, run_time=3))");
        const Scene before = Scene::read(text);
        const QString half = Editor(text, before).place("d", {-2, 0}, 3, false).applied(text);
        QVERIFY2(half.contains("MoveAlongPath(d, r, run_time=3, rate_func=lambda t: (0.5 * linear(t)) % 1)"), qPrintable(half));
        // Off the ring, with Animate on, is the next move and leaves the ride.
        const QString on = Editor(text, before).place("d", {5, 0}, 3, true).applied(text);
        QVERIFY(on.contains("run_time=3))\n        self.play(d.animate.move_to([5, 0, 0]))"));
        // play()'s own easing would undo what is written into the ride.
        const QString whole = scene("r = Circle(radius=2)\nd = Dot().move_to([2, 0, 0])\nself.add(r, d)\nself.play(d.animate.move_to([0, 2, 0]), rate_func=linear)");
        QVERIFY(Editor(whole, Scene::read(whole)).bend("d", "r", 1).pieces.isEmpty());
    }

    void changesSeveralWithoutMixingThemUp() {
        const QString text = scene("a = Circle()\nb = Square().move_to([0, 3, 0])\nself.add(a, b)\nself.play(a.animate.scale(2))");
        const Scene before = Scene::read(text);
        const Editor editor(text, before);
        const QString both = editor.together({editor.place("a", {1, 0}, 1, true), editor.place("b", {1, 3}, 1, true)}, 1).applied(text);
        QVERIFY2(both.contains("self.play(a.animate.scale(2).move_to([1, 0, 0]), b.animate.move_to([1, 3, 0]))"), qPrintable(both));
        // Nor in a step from before there was such an object.
        const QString late = scene("a = Circle()\nself.add(a)\nself.play(a.animate.scale(2))\nb = Square()\nself.add(b)");
        const Scene lateScene = Scene::read(late);
        const Editor other(late, lateScene);
        const Scene after = Scene::read(other.together({other.paint("a", "RED", 1, true), other.paint("b", "RED", 1, true)}, 1).applied(late));
        QCOMPARE(after.understoodSteps(), int(after.steps.size()));
    }

    void neverMovesOneThingTwiceAtOnce() {
        const QString text = scene("r = Circle(radius=2)\nd = Dot().move_to([2, 0, 0])\ns = Square()\nself.add(r, d, s)\nself.play(MoveAlongPath(d, r), s.animate.scale(2))");
        const Scene before = Scene::read(text);
        const Editor editor(text, before);
        const QString both = editor.together({editor.place("d", {5, 0}, 1, true), editor.place("s", {1, 0}, 1, true)}, 1).applied(text);
        QCOMPARE(both.count("self.play"), 2);
        QCOMPARE(Scene::read(both).understoodSteps(), 6);
        QVERIFY(!Scene::read(scene("a = Dot()\nself.play(a.animate.shift(UP), a.animate.shift(LEFT))")).steps.last().understood);
    }

    void refusesWhatWouldChaseItself() {
        const QString text = scene("t = Triangle()\nd = Dot().move_to([3, 0, 0])\nself.add(t, d)\nt.add_updater(lambda m: m.move_to(d.get_center() + [1, 0, 0]))");
        QVERIFY(!Editor(text, Scene::read(text)).follow("d", "t", 0).error.isEmpty());
        QVERIFY(!Scene::read(text + "        self.play(MoveAlongPath(d, t))\n").steps.last().understood);
        const Scene ring = Scene::read(text + "        d.add_updater(lambda m: m.move_to(t.get_center()))\n");
        QCOMPARE(carriedBy(ring.at(0), "t").size(), 2);
    }

    void bringsNothingInThereAndBack() {
        const QString text = scene("c = Circle()\nself.play(Create(c))\nself.play(Rotate(c, PI))");
        const Scene before = Scene::read(text);
        const Editor editor(text, before);
        QVERIFY(editor.setPace(1, "there_and_back").pieces.isEmpty());
        QVERIFY(editor.setPace(2, "there_and_back").applied(text).contains("Rotate(c, PI, rate_func=there_and_back)"));
        QVERIFY(!Scene::read(scene("c = Circle()\nself.play(Create(c, rate_func=there_and_back))")).steps.last().understood);
    }

    void movesAStepBeforeAPauseAlone() {
        // What stands before the pause wasn't written for it.
        const QString text = scene("a = Circle()\nself.add(a)\nself.wait()\nb = Square()\nself.play(Create(b), a.animate.shift(UP))");
        const QString moved = Editor(text, Scene::read(text)).moveStep(4, -1).applied(text);
        QVERIFY2(moved.contains("self.add(a)\n        b = Square()\n        self.play(Create(b), a.animate.shift(UP))\n        self.wait()"), qPrintable(moved));
        // Nor does what both need go away with the first.
        const QString two = scene("a = Circle()\nself.play(a.animate.scale(2))\nself.play(a.animate.shift(UP))");
        const QString swapped = Editor(two, Scene::read(two)).moveStep(2, -1).applied(two);
        QVERIFY2(swapped.contains("a = Circle()\n        self.play(a.animate.shift(UP))\n        self.play(a.animate.scale(2))"), qPrintable(swapped));
    }

    void drawsWhatIsAttachedInItsPlace() {
        const QString text = scene("d = Dot()\nr = Rectangle(width=3, height=1).move_to([2, 1, 0])\nr.add_updater(lambda m: m.move_to(d.get_center() + [2, 1, 0]))\nself.add(d)\nself.play(Create(r, rate_func=linear))");
        // As far as Manim has it by then: along the top, from the right.
        const QRectF box = Scene::read(text).at(0.125).objects.value("r").bounds();
        QVERIFY(near(box.center(), {2.75, 1.5}));
        QVERIFY(qAbs(box.width() - 1.5) < 0.01);
    }

    void leavesAnObjectWhoseEntranceIsDeleted() {
        const QString text = scene("a = Circle()\nself.play(Create(a))\nself.wait()");
        QVERIFY(Editor(text, Scene::read(text)).removeStep(1).applied(text).contains("self.add(a)\n        self.wait()"));
    }

    void duplicatesWhatWasTurned() {
        const QString text = scene("a = Rectangle()\nnp2 = Dot()\nself.add(a, np2)\nself.play(Rotate(a, PI / 2))\nself.play(Transform(np2, a))");
        const Scene s = Scene::read(text);
        QStringList made;
        QVERIFY(Editor(text, s).duplicate({"a"}, 1, &made).applied(text).contains("a2 = Rectangle().rotate(PI / 2).move_to("));
        QVERIFY(!Editor(text, s).duplicate({"np2"}, 2, &made).error.isEmpty());
        made.clear();
        Editor(text, s).duplicate({"np2"}, 1, &made);
        QVERIFY(made != QStringList{"np"});
    }

    void tellsOneUseOfANameFromAnother() {
        // Defined again, it is the later one that is changed.
        const QString twice = scene("shape = Circle()\nself.play(Create(shape))\nself.play(FadeOut(shape))\nshape = Square()\nself.play(Create(shape))");
        const Scene both = Scene::read(twice);
        const Editor again(twice, both);
        QVERIFY(again.setArgument("shape", "side_length", "3", 3).applied(twice).contains("Square(side_length=3)"));
        QVERIFY(again.setArgument("shape", "radius", "3", 1).applied(twice).contains("Circle(radius=3)"));
        // What a lambda calls m isn't the object m, nor is a word in a text.
        const QString other = scene("m = Dot()\ndot = Dot()\nlabel = Text(\"dot m\")\nself.add(m, dot, label)\nlabel.add_updater(lambda m: m.move_to(dot.get_center() + [0, 1, 0]))");
        const QString left = Editor(other, Scene::read(other)).removeObjects({"m"}).applied(other);
        QVERIFY2(left.contains("add_updater") && left.contains("self.add(dot, label)") && !left.contains("m = Dot()\n        dot = Dot().."), qPrintable(left));
        QVERIFY(!left.contains("        m = "));
    }

    void showsEachOfSeveralThatFade() {
        const QString text = scene("a = Circle()\nb = Square()\nself.play(FadeIn(a, b, shift=UP))\nself.wait()\nself.play(FadeOut(a, b))");
        const Scene s = Scene::read(text);
        QCOMPARE(s.at(1).shown, (QStringList{"a", "b"}));
        QCOMPARE(s.at(3).shown, QStringList());
        const QString one = Editor(text, s).removeObjects({"a"}).applied(text);
        QVERIFY2(one.contains("FadeIn(b, shift=UP)") && one.contains("FadeOut(b)"), qPrintable(one));
        QCOMPARE(Editor(text, s).setPace(2, "linear").applied(text).count("rate_func"), 1);
        const QString swapped = Editor(text, s).setAnimation(2, 0, "GrowFromCenter").applied(text);
        QVERIFY2(swapped.contains("self.play(GrowFromCenter(a), GrowFromCenter(b))"), qPrintable(swapped));
        QVERIFY(!Scene::read(scene("a = Circle()\nself.play(GrowFromCenter(a, shift=UP))")).steps.last().understood);
    }

    void placesByEdgesAndPoints_data() {
        QTest::addColumn<QString>("made");
        QTest::addColumn<QPointF>("where");
        // As measured in Manim.
        QTest::newRow("aligned") << "Dot().next_to(a, DOWN, aligned_edge=LEFT)" << QPointF(-0.92, -1.33);
        QTest::newRow("rotate") << "Square().rotate(PI / 2, about_point=[3, 0, 0])" << QPointF(3, -3);
        QTest::newRow("scale") << "Dot(RIGHT).scale(2, about_point=ORIGIN)" << QPointF(2, 0);
        QTest::newRow("move_to") << "Square().move_to([1, 0, 0], aligned_edge=LEFT)" << QPointF(2, 0);
    }
    void placesByEdgesAndPoints() {
        QFETCH(QString, made);
        QFETCH(QPointF, where);
        const Scene s = Scene::read(scene("a = Square()\nb = " + made + "\nself.add(a, b)"));
        const QPointF at = center(s, "b", 0);
        QVERIFY2(near(at, where), qPrintable(QString("%1 %2").arg(at.x()).arg(at.y())));
        QCOMPARE(s.understoodSteps(), int(s.steps.size()));
        QVERIFY(!Scene::read(scene("a = Square().rotate(PI, about_edge=LEFT)")).steps[0].understood);
    }

    void correctsOnlyWhatDecides() {
        const auto after = [](const QString &text, auto change) { return change(Editor(text, Scene::read(text))).applied(text); };
        const QString scaled = scene("a = Dot([1, 0, 0])\nself.add(a)\nself.play(a.animate.scale(2, about_point=ORIGIN))");
        QVERIFY(after(scaled, [](const Editor &e) { return e.resize("a", 1.5, 1.5, 1, true); }).contains(".scale(2, about_point=ORIGIN).scale(1.5))"));
        const QString moved = scene("a = Circle()\nself.add(a)\nself.play(a.animate.move_to(ORIGIN).shift(UP))");
        QVERIFY(near(center(Scene::read(after(moved, [](const Editor &e) { return e.place("a", {2, 1}, 1, true); })), "a", 1), {2, 1}));
        const QString filled = scene("a = Circle().set_fill(BLUE, 0.5)\nself.add(a)");
        QVERIFY(after(filled, [](const Editor &e) { return e.style("a", "set_fill", "opacity", 0.8, 0, false); }).contains("set_fill(BLUE, 0.8)"));
        QVERIFY(after(filled, [](const Editor &e) { return e.paint("a", "RED", 0, false); }).contains("set_fill(BLUE, 0.5).set_color(RED)"));
        const QString apart = scene("a = Circle(fill_color=RED, stroke_color=WHITE)\nself.add(a)");
        QVERIFY(after(apart, [](const Editor &e) { return e.paint("a", "GREEN", 0, false); }).contains("stroke_color=WHITE).set_color(GREEN)"));
        const QString bracketed = scene("a = (Circle())\nself.add(a)\nself.wait(frozen_frame=False)");
        QVERIFY(after(bracketed, [](const Editor &e) { return e.paint("a", "GREEN", 0, false); }).contains("a = (Circle(color=GREEN))"));
        QVERIFY(after(bracketed, [](const Editor &e) { return e.setDuration(2, 2); }).contains("self.wait(2, frozen_frame=False)"));
    }

    void keepsALabelBesideWhatIsMoved() {
        const QString text = scene("d = Dot()\nt = Text(\"P\").move_to([0, 1, 0])\nself.add(d, t)\nt.add_updater(lambda m: m.move_to(d.get_center() + [0, 1, 0]))\nself.wait()\nself.play(d.animate.move_to([3, 0, 0]))");
        const Scene before = Scene::read(text);
        const Editor editor(text, before);
        // Manim moves nothing during a wait, so the label must be there before.
        const QString moved = editor.withFollowers(editor.place("d", {-2, 0}, 0, false)).applied(text);
        QVERIFY(near(center(Scene::read(moved), "t", 0.5), {-2, 1}));
        QVERIFY(near(center(Scene::read(moved), "t", 2), {3, 1}));
        const QString aside = editor.place("t", {1, 0}, 0.5, false).applied(text);
        QVERIFY(near(center(Scene::read(aside), "t", 0.5), {1, 0}));
        QVERIFY(near(center(Scene::read(aside), "t", 2), {4, 0}));
    }

    void takesAway() {
        const QString text = scene("a = Circle()\nb = Square()\nself.add(a, b)\nself.wait()");
        const QString gone = Editor(text, Scene::read(text)).takeAway({"a", "b"}, 1).applied(text);
        QVERIFY(gone.contains("self.wait()\n        self.play(FadeOut(a), FadeOut(b))"));
        QCOMPARE(Scene::read(gone).at(2).shown, QStringList());
    }

    void findsTheSceneAmongClasses() {
        const QString text = "class Base(Scene):\n    def helper(self):\n        pass\n\n\nclass A(Base, Scene):\n    def construct(self):\n        self.wait()\n\n\nclass B(Scene):\n    def construct(self):\n        self.wait(2)\n";
        QCOMPARE(Scene::read(text).names, (QStringList{"A", "B"}));
        QCOMPARE(Scene::read(text, "B").duration, 2.0);
        QVERIFY(!Scene::read(scene("a = Text(\"\")\nself.play(GrowArrow(a))")).steps.last().understood);
        QCOMPARE(Scene::read(scene("a = Text(\"\\u2192 \\x41\")")).steps[0].node.children[1].text, QString::fromUtf8("→ A"));
    }

    void swapsAnEffectWithoutLosingWhatItIsFor() {
        const auto swapped = [](const QString &play) {
            const QString text = scene("a = Circle()\nb = Dot()\n" + play);
            const Edit edit = Editor(text, Scene::read(text)).setAnimation(2, 0, "Create");
            return edit.error.isEmpty() ? edit.applied(text) : QString("refused");
        };
        QVERIFY(swapped("self.play(FadeIn(a, VGroup(b)))").contains("self.play(Create(a), Create(VGroup(b)))"));
        QVERIFY(swapped("self.play(FadeIn(Circle()))").contains("self.play(Create(Circle()))"));
        QCOMPARE(swapped("self.play(FadeIn(a, *[Dot(), Square()]))"), QString("refused"));
        // One made earlier has no brackets here to write in.
        const QString named = scene("a = Circle()\nanim = Create(a)\nself.play(anim)");
        const Scene s = Scene::read(named);
        QVERIFY(Editor(named, s).setPace(int(s.steps.size()) - 1, "linear").pieces.isEmpty());
    }

    void addsATurnToOneAboutAPoint() {
        const QString text = scene("a = Square().move_to([1, 0, 0])\nself.add(a)\nself.play(a.animate.rotate(PI / 2, about_point=ORIGIN))");
        const QString turned = Editor(text, Scene::read(text)).turn("a", 15, 1, true).applied(text);
        QVERIFY2(turned.contains("rotate(PI / 2, about_point=ORIGIN).rotate(15 * DEGREES)"), qPrintable(turned));
        const QString again = Editor(turned, Scene::read(turned)).turn("a", 15, 1, true).applied(turned);
        QVERIFY2(again.contains("about_point=ORIGIN).rotate(30 * DEGREES)"), qPrintable(again));
    }

    void leavesAPlaceOfItsOwnAlone() {
        const QString text = scene("dot = Dot()\nlabel = Text(\"hi\").move_to([3, 3, 0])\nself.add(dot, label)\nself.wait(2)\nlabel.add_updater(lambda m: m.move_to(dot.get_center() + [0, 1, 0]))\nself.play(dot.animate.shift(RIGHT))");
        const Scene s = Scene::read(text);
        const Editor editor(text, s);
        QVERIFY(editor.withFollowers(editor.place("dot", {2, 0}, 1, false)).applied(text).contains("move_to([3, 3, 0])"));
    }

    void choosesBetweenScenesOfOneName() {
        const QString text = "class A(Scene):\n    def construct(self):\n        self.wait()\n\n\nclass A(Scene):\n    def construct(self):\n        self.wait(2)\n";
        QCOMPARE(Scene::read(text, "A").duration, 1.0);
        QCOMPARE(Scene::read(text, "A", 1).duration, 2.0);
        QCOMPARE(Scene::read(text, "A", 1).which, 1);
    }

    void carriesALabelOfALabel() {
        // The outer one was there first.
        const Scene s = Scene::read(scene("a = Text(\"a\").move_to([0, 2, 0])\nb = Dot().move_to([0, 1, 0])\nc = Dot()\nself.add(a, b, c)\nb.add_updater(lambda m: m.move_to(c.get_center() + [0, 1, 0]))\n"
                                         "a.add_updater(lambda m: m.move_to(b.get_center() + [0, 1, 0]))\nself.play(c.animate(rate_func=linear).move_to([4, 0, 0]))"));
        QVERIFY(near(center(s, "a", 0.5), {2, 2}));
        QVERIFY(near(center(s, "a", 1), {4, 2}));
        QVERIFY(near(center(Scene::read(scene("line = Line(start=[-1, 0, 0], end=[1, 0, 0])\nt = Dot().move_to([0, 1, 0])\nself.add(line, t)\nt.add_updater(lambda m: m.move_to(line.get_center() + [0, 1, 0]))\nself.wait()")), "t", 0.5), {0, 1}));
    }

    // Side by side, each still does what it did alone.
    void joinsWithoutChangingEither() {
        const QStringList firsts{"a.animate.shift(UP)", "a.animate(rate_func=linear).shift(UP)", "a.animate.shift(UP), rate_func=rush_into", "a.animate.shift(UP), run_time=2", "a.animate(run_time=3).shift(UP), rate_func=linear, run_time=2"};
        const QStringList seconds{"b.animate.shift(UP)", "FadeIn(b)", "Create(b, run_time=2)", "b.animate.shift(UP), rate_func=linear", "b.animate.shift(UP), rate_func=rush_into", "b.animate.shift(UP), run_time=3, rate_func=rush_from",
                                  "MoveAlongPath(b, c), run_time=2, rate_func=linear", "b.animate(rate_func=linear).shift(UP), c.animate.shift(RIGHT), run_time=0.5"};
        for (const QString &one : firsts)
            for (const QString &two : seconds) {
                const QString text = scene("a = Circle()\nb = Square()\nc = Circle(radius=2)\nself.add(a, b, c)\nself.play(" + one + ")\nself.play(" + two + ")");
                const Scene apart = Scene::read(text);
                const Edit edit = Editor(text, apart).joinPrevious(5);
                QVERIFY2(edit.error.isEmpty(), qPrintable(one + " | " + two));
                const Scene joined = Scene::read(edit.applied(text));
                QCOMPARE(joined.duration, std::max(apart.steps[4].duration, apart.steps[5].duration));
                for (double time = 0; time < 3; time += 0.2) {
                    if (time < apart.steps[4].duration)
                        QVERIFY2(near(center(joined, "a", time), center(apart, "a", time)), qPrintable(edit.applied(text)));
                    if (time < apart.steps[5].duration)
                        QVERIFY2(near(center(joined, "b", time), center(apart, "b", apart.steps[5].begin + time)), qPrintable(edit.applied(text)));
                }
            }
    }

    void joinsNothingThatWouldEndElsewhere() {
        const QString text = scene("axes = Axes()\nself.add(axes)\nself.play(axes.animate.move_to([1, 1, 0]))\ng = axes.plot(lambda x: x)\nself.play(Create(g))");
        QVERIFY(!Editor(text, Scene::read(text)).joinPrevious(4).error.isEmpty());
    }

    void movesALabelThatCameAlongAPath() {
        const QString text = scene("d = Dot().move_to([0, 2, 0])\nc = Circle()\nl = Dot()\nself.add(c, d, l)\nself.play(l.animate.move_to(c.get_start()))\nself.play(MoveAlongPath(l, c, rate_func=lambda t: smooth(t) * 0.5))\nl.add_updater(lambda m: m.move_to(d.get_center() + [-1, -2, 0]))");
        const Scene s = Scene::read(text);
        const Scene moved = Scene::read(Editor(text, s).place("l", {3, 1}, 2, false).applied(text));
        QVERIFY(near(center(moved, "l", 2), {3, 1}));
        QVERIFY(near(center(moved, "l", 1), center(s, "l", 1)));
    }

    void movesALabelOnACorner() {
        for (const QString at : {"get_corner(UR)", "get_top()", "get_center()", "get_right()"}) {
            const QString text = scene("d = Square()\nl = Dot().move_to(d." + at + " + [0.5, 0.5, 0])\nself.add(d, l)\nl.add_updater(lambda m: m.move_to(d." + at + " + [0.5, 0.5, 0]))\nself.play(d.animate.shift(RIGHT))");
            const Scene s = Scene::read(text);
            for (const double time : {0.0, 1.0}) {
                const QPointF to = center(s, "l", time) + QPointF(0.1, -0.3);
                const Scene moved = Scene::read(Editor(text, s).place("l", to, time, false).applied(text));
                QVERIFY2(near(center(moved, "l", time), to), qPrintable(at));
            }
            // And it goes along with the square, corner or not.
            const QString along = Editor(text, s).withFollowers(Editor(text, s).place("d", {-2, 0}, 0, false)).applied(text);
            QVERIFY2(near(center(Scene::read(along), "l", 0), center(s, "l", 0) + QPointF(-2, 0)), qPrintable(at));
        }
    }

    void stretchesOneWay() {
        const Scene s = Scene::read(scene("a = Rectangle(width=2, height=1)\nself.add(a)\nself.play(a.animate.stretch(2, 0))\nself.play(a.animate.stretch(3, 1))"));
        QCOMPARE(s.understoodSteps(), int(s.steps.size()));
        const QRectF box = s.at(2).objects.value("a").bounds();
        QVERIFY(std::abs(box.width() - 4) < 0.01 && std::abs(box.height() - 3) < 0.01);
    }

    // Letters bend into letters, and a shape comes apart into as many as there
    // are, all but one of them out of nothing, as in Manim.
    void lettersBendIntoOthers() {
        const auto halfway = [](const QString &a, const QString &b) {
            const Scene scene = Scene::read("from manim import *\nclass A(Scene):\n    def construct(self):\n        a = " + a + "\n        b = " + b
                                            + "\n        self.add(a)\n        self.play(ReplacementTransform(a, b))\n");
            Q_ASSERT(scene.steps.size() == 4);
            return scene.at(0.5).objects.value("a").parts;
        };
        const QList<Part> words = halfway("Text(\"ab\")", "Text(\"cdef\", color=RED)");
        QCOMPARE(words.size(), 4);
        QCOMPARE(words[0].fillOpacity, 1.0);
        QCOMPARE(words[1].fillOpacity, 0.5);
        QCOMPARE(words[2].fillOpacity, 1.0);
        const QList<Part> shape = halfway("Circle(fill_opacity=1)", "Text(\"abc\")");
        QCOMPARE(shape.size(), 3);
        QCOMPARE(shape[0].fillOpacity, 1.0);
        QCOMPARE(shape[2].fillOpacity, 0.5);
        // An open line has no edge back to where it began.
        const QList<Part> line = halfway("Square()", "Line(start=[-1, 0, 0], end=[1, 0, 0])");
        QCOMPARE(line.size(), 1);
        const QPainterPath path = line[0].path;
        QVERIFY(QLineF(path.elementAt(0), path.currentPosition()).length() > 0.5);
    }
};

QTEST_MAIN(SceneTests)
#include "scene_tests.moc"
