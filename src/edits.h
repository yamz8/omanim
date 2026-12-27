#pragma once

#include "scene.h"

// What the canvas and the timeline do to a scene, as the smallest change to
// its text: everything the user wrote around it stays as it was.
struct Edit {
    struct Piece {
        int start;
        int length;
        QString text;
    };
    QList<Piece> pieces;
    // Why it can't be done, for the user, and then there are no pieces.
    QString error;
    // Where to put the playhead afterwards, or -1 to leave it.
    double time = -1;
    // The object it made.
    QString name;
    // The animation it would add as a step of its own, for together().
    QString animation;

    // Last in the text first, to be made one by one. Of two at one place, the
    // one listed first ends up in front.
    QList<Piece> ordered() const;
    QString applied(const QString &source) const;
};

class Editor {
public:
    // With `anew`, an animated change starts a move of its own even where one
    // ends, rather than correcting that one.
    Editor(const QString &source, const Scene &scene, bool anew = false) : s(source), m_scene(scene), m_anew(anew) {}

    static QString starter();
    static QString number(double value);
    // Short if `size` times as much comes out right, else as long as it takes.
    static QString exactly(double value, double size = 1);
    // What turns one text into the other, as one change of what differs.
    static Edit between(const QString &before, const QString &after);
    // The opacity or width given to set_fill() or set_stroke(), by name or place.
    static const Py::Node *styleArgument(const Py::Node &call, const QString &key);
    // The one that holds after all of a chain.
    static const Py::Node *lastStyle(const Py::Node &chain, const QString &method, const QString &key);

    Edit addObject(const QString &kind, QPointF at, double time) const;
    Edit addWait(double time) const;

    // Under axes, which it makes when `axes` names none.
    Edit addGraph(const QString &axes, double time) const;

    // These change what the object is from its last change up to `time`; with
    // `animated` they add, or extend, an animation that ends there.
    Edit place(const QString &name, QPointF to, double time, bool animated) const;
    // Across and up; where a shape has one size, or turned, the larger counts.
    // `exact` is for a size that was typed: a drag's is kept short.
    Edit resize(const QString &name, double across, double up, double time, bool animated, bool exact = false) const;
    // Its width (0) or height (1) alone, from here on.
    Edit stretch(const QString &name, double factor, int way, double time) const;
    Edit turn(const QString &name, double degrees, double time, bool animated) const;
    Edit paint(const QString &name, const QString &color, double time, bool animated) const;

    // Moves it along another object's outline, on from where it is on it. When
    // it isn't there yet, it goes to the start first.
    Edit follow(const QString &name, const QString &path, double time) const;
    // The straight move that ends at `time`, along this path instead, or no
    // change when it doesn't both begin and end on it.
    Edit bend(const QString &name, const QString &path, double time) const;

    // Keeps it where it is beside another object, wherever that goes, and
    // lets go of it again.
    Edit attach(const QString &name, const QString &to, double time) const;
    Edit detach(const QString &name, double time) const;

    // What of these can be kept together by more than standing beside each
    // other: a line touching a graph where a point is on it, a point over the
    // same x as another on another graph, or a line between two objects.
    struct Tie {
        enum Kind { Touch, Step, Join };
        Kind kind;
        QString name;
        QStringList to;
        // The graph the last of `to` is on, and the one `name` is on.
        QString graph, own;
    };
    std::optional<Tie> tieOf(const QStringList &names, double time) const;
    Edit tie(const Tie &tie, double time) const;

    // One turns into the other. Where that has only just been brought in, it
    // comes from the one instead.
    bool canTurnInto(const QString &name, const QString &other, double time) const;
    Edit turnInto(const QString &name, const QString &other, double time) const;
    // How far it is turned by then, in degrees, or of a line its direction.
    std::optional<double> angle(const QString &name, double time) const;

    // A constructor's size as the scaling since has made it.
    // How many times the size it was made with it has by then: of the one side
    // of it, for a width or a height.
    double scaled(const QString &name, double time, const QString &key = {}) const;
    bool isTurned(const QString &name, double time) const;
    // Whether `scaled()` can tell: not once it was fitted to a width, or became another.
    bool isMeasured(const QString &name, double time) const;
    // Whether a graph goes where its axes go, with no move of its own by then.
    bool isOnAxes(const QString &graph, double time) const;
    // How filled it is or how thick its outline, as `method` sets it.
    Edit style(const QString &name, const QString &method, const QString &key, double value, double time, bool animated) const;

    // This change, and what is attached to something it moves put beside that
    // again: it follows only from where it is attached.
    Edit withFollowers(const Edit &edit) const;

    // The changes of several objects as one: their animations play together.
    Edit together(const QList<Edit> &edits, double time) const;

    // Both ends of a line, where they are what places it.
    std::optional<QPair<QPointF, QPointF>> lineEnds(const QString &name, double time) const;
    Edit setLineEnd(const QString &name, bool end, QPointF to, double time) const;

    // A constructor's argument, as Python source.
    Edit setArgument(const QString &name, const QString &key, const QString &value, double time) const;
    Edit bringIn(const QString &name, double time) const;
    Edit takeAway(const QStringList &names, double time) const;
    // Copies of these as they are at `time`, a little aside. `made` gets the
    // copies' names.
    Edit duplicate(const QStringList &names, double time, QStringList *made) const;
    // What was attached to them, or went along them, stays where it is at `time`.
    Edit removeObjects(const QStringList &names, double time = 1e300) const;

    Edit setDuration(int step, double seconds) const;
    Edit setAnimation(int step, int animation, const QString &kind) const;
    // smooth, linear or there_and_back: how the step's movement goes. Empty
    // when it goes some other way, or in several.
    QString pace(int step) const;
    Edit setPace(int step, const QString &easing) const;
    // Without the step that brings it in, an object is there at once.
    Edit removeStep(int step) const;
    // Swaps a step with the timed one before (-1) or after (1) it.
    Edit moveStep(int step, int direction) const;
    // Plays a step's animations together with the ones before it.
    Edit joinPrevious(int step) const;

    // The graph this stands on, on top of any other.
    QString graphUnder(const QString &name, double time) const;

private:
    struct Site {
        const Step *step;
        const Py::Node *chain;
    };
    QList<Site> sites(const QString &name, double time) const;
    int insertionStep(const QString &name, double time) const;
    Edit insertAfter(int step, const QStringList &lines) const;
    Edit animated(const QString &name, const QString &method, const QString &value, double time) const;
    // Whether this is the step an animated change at `time` corrects.
    bool correctable(const Step &step, double time) const;
    // The last MoveAlongPath that places it, unless something did after it.
    const Animation *ride(const QString &name, double time, const Step **step = nullptr) const;
    // One no graph has yet.
    QString graphColor() const;
    // The ride with its end moved to this place on its path.
    Edit reroute(const QString &name, const Animation &ride, const Step &step, QPointF to) const;
    // What follows this object asks it to go first from here on.
    void wait(Edit *edit, const QString &name) const;
    QString freeName(const QString &base, const QStringList &taken = {}) const;
    static Edit refuse(const QString &why);
    // The edit, unless it leaves something using what isn't there yet.
    Edit checked(const Edit &edit, const QString &why) const;
    int lineStart(int position) const;
    int lineEnd(int position) const;
    QString argumentList(const QList<const Py::Node *> &arguments) const;
    bool mentions(int start, int end, const QString &name) const;
    bool names(const Py::Node &node, const QString &name) const;
    bool uses(const Step &step, const QString &name) const;
    // The object as it would be at `time`, or when the edit's own animation ends.
    Object outcome(const Edit &edit, const QString &name, double time) const;
    // One more call on whatever changed it last, which nothing undoes.
    Edit append(const QString &name, const QString &call, double time) const;
    // place() and so on, going by the code alone: what comes later in it can
    // still move the object on, or change it back.
    Edit placed(const QString &name, QPointF to, double time, bool animated) const;
    Edit resized(const QString &name, double across, double up, double time, bool animated, bool exact) const;
    Edit turned(const QString &name, double degrees, double time, bool animated) const;
    Edit painted(const QString &name, const QString &color, double time) const;
    // This turn, about the object's own middle rather than that of the box
    // round it, which is elsewhere for a triangle, a star or a word.
    Edit steadied(const Edit &edit, const QString &name, double time, bool animated) const;
    // Its own middle, which stays put however it is turned.
    QPointF pivot(const Object &object, double time) const;
    // Graphs that moved together with their axes, put back on them.
    Edit withGraphs(const Edit &edit) const;
    // An argument of one animation in a play(), which there would be for all.
    static Edit::Piece given(const Animation &animation, const QString &key, const QString &value);
    // Corrects whatever placed it last.
    Edit settle(const QString &name, QPointF to, double time) const;
    int timedBeside(int step, int direction) const;
    int blockStart(int step, bool all) const;
    // Whatever this step makes appear.
    QStringList broughtIn(const Step &step) const;

    const QString &s;
    const Scene &m_scene;
    const bool m_anew;
};
