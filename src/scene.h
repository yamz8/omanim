#pragma once

#include <QColor>
#include <QHash>
#include <QMap>
#include <QPainterPath>
#include <QSet>
#include <QStringList>
#include <QTransform>

#include <optional>

#include "pysource.h"

// A Manim scene, read from its source and played without Manim. Positions are
// Manim's: units from the middle of a frame 8 high, y upward.

constexpr double frameHeight = 8;
constexpr double frameWidth = frameHeight * 16 / 9;

// One outline with its paint. A circle is one, a word is one per letter.
struct Part {
    QPainterPath path;
    QColor stroke = Qt::white;
    QColor fill = Qt::white;
    double strokeOpacity = 1;
    double fillOpacity = 0;
    double strokeWidth = 4;
};

struct Object {
    QString name;
    QString kind;
    QList<Part> parts;
    // From the numbers on its axes to the frame, for Axes and NumberPlane.
    QTransform coordinates;
    // What a graph is of, and the axes it is on.
    Py::Node function;
    QString on;
    // How thick an arrow is when it is long enough.
    double arrowWidth = 6;
    QPointF range, heights;
    double step = 1;
    QRectF bounds() const;
    QPointF center() const { return bounds().center(); }
    void transform(const QTransform &transform);
    void moveTo(QPointF point);
};

// What is on stage at one moment.
struct World {
    QMap<QString, Object> objects;
    // The names on screen, back to front.
    QStringList shown;
    QHash<QString, QPointF> points;
    QHash<QString, double> numbers;
    QHash<QString, QColor> colors;
    // What keeps an object in its place beside another: the lambda given to
    // its add_updater().
    QHash<QString, Py::Node> updaters;
    // Those of them that can't be read, and leave it wherever it is.
    QSet<QString> unread;
    // Built by a constructor that was not fully read. Drawn as far as it was,
    // and a later play of it is not claimed to be on the canvas.
    QSet<QString> partial;
    QColor background = Qt::black;

    void show(const QString &name);
};

struct Animation {
    // The class (Create, FadeIn), or "animate" for `name.animate…`.
    QString kind;
    QString target;
    Py::Node node;
};

struct Step {
    enum Kind { Define, Change, Add, Remove, Play, Wait, Background, Ignored, Code };
    Kind kind = Code;
    int start = 0;
    int end = 0;
    int line = 1;
    // The object a Define makes or a Change changes.
    QString name;
    // What is assigned or called.
    Py::Node node;
    QList<Animation> animations;
    double begin = 0;
    double duration = 0;
    // Everything in it shows on the canvas as Manim would draw it.
    bool understood = true;
    // It does so but for an updater from before it that can't be read.
    bool sound = true;
    // Why it is not, for a person or an agent. Empty when it is.
    QString why;
    // A block that contains plays or waits the clock did not count.
    bool hidesTime = false;

    bool timed() const { return kind == Play || kind == Wait; }
    double finish() const { return begin + duration; }
};

class Scene {
public:
    // Reads the scene called name, or the first when there is none.
    // Of two with the wanted name it is the one at `place` among them all.
    static Scene read(const QString &source, const QString &name = {}, int place = -1);
    int which = -1;

    // Every class in the file that is a scene.
    QStringList names;
    QString name;
    QList<Step> steps;
    // Set when the text can't be read at all; then there are no steps.
    Py::Problem problem;
    double duration = 0;
    // False when a block hides plays, so duration is only a lower bound.
    bool durationComplete = true;
    // Where a first statement goes, and the indentation it needs.
    int bodyStart = -1;
    QString indent;

    World at(double time) const;
    // What makes this object as it is at `time`, the last of several.
    const Step *definition(const QString &object, double time = 1e300) const;
    int understoodSteps() const;
    // Steps that can't be read themselves, whatever goes on beside them.
    int brokenSteps() const;

private:
    // The picture after each step has been played through, so a later frame
    // starts there instead of playing the scene from the beginning again.
    struct Played {
        World world;
        bool unknown = false;
        bool stale = false;
    };
    void playAll() const;
    mutable QList<Played> m_played;
};

// What each kind of object calls its arguments when they are given in order.
QStringList positionalNames(const QString &kind);
bool isKnownKind(const QString &kind);
bool isPlot(const Py::Node &node);
bool isGrid(const QString &kind);
// What another object can move along: an outline, a line or a graph.
bool isPath(const QString &kind);
// Whether it ends where it begins.
bool isLoop(const QString &kind);
// The object an updater reads its place from, as in
// `label.add_updater(lambda m: m.move_to(dot.get_center() + [0, 1, 0]))`.
QString attachedTo(const World &world, const QString &name);
// Everything its updater names.
QStringList followed(const World &world, const QString &name);
// What it is attached to, what that is attached to, and so on.
QStringList carriedBy(const World &world, const QString &name);
// Whether this animation is of something that is there before and after it, so
// that it can go there and back.
bool canReturn(const Animation &animation);
// The easing of an animation: its name, or for a lambda the one it calls.
const Py::Node *easingOf(const Animation &animation);
// Whether it leaves the object as it was: it went there and back.
bool returns(const Step &step, const Animation &animation);
// Where a point written in the code is at this moment.
std::optional<QPointF> pointIn(World world, const Py::Node &node);
// Manim's point_from_proportion(), and the proportion nearest to a point.
QPointF pointAlong(const QPainterPath &path, double proportion);
double nearestAlong(const QPainterPath &path, QPointF point);
// Where a path is this far across, the nearest to a point if it is more than once.
std::optional<QPointF> pointAcross(const QPainterPath &path, double x, QPointF near);
// The places on a graph or a line worth stopping at: its ends, and of a graph
// where it is zero and its crests.
QList<QPointF> landmarks(const World &world, const Object &object);
// The longest stretch of these axes, or what of it isn't far off them, where a
// function has values. Manim draws nothing of a graph that has none somewhere.
std::optional<QPointF> stretchOf(const Py::Node &function, const Object &axes);
// An argument of a constructor, by name or by place, or null.
const Py::Node *constructorArgument(const Py::Node &constructor, const QString &name);
// The constructor under a chain of methods: Circle(…) in Circle(…).shift(UP).
// A graph's is axes.plot(…), whose kind goes by "plot".
const Py::Node *chainRoot(const Py::Node &node);
// The method calls of a chain, first to last.
QList<const Py::Node *> chainCalls(const Py::Node &node);
