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

    QString applied(const QString &source) const;
};

class Editor {
public:
    Editor(const QString &source, const Scene &scene) : s(source), m_scene(scene) {}

    static QString starter();
    static QString number(double value);

    Edit addObject(const QString &kind, QPointF at, double time) const;
    Edit addWait(double time) const;

    // These change what the object is from its last change up to `time`; with
    // `animated` they add, or extend, an animation that ends there.
    Edit place(const QString &name, QPointF to, double time, bool animated) const;
    Edit resize(const QString &name, double factor, double time, bool animated) const;
    Edit turn(const QString &name, double degrees, double time, bool animated) const;
    Edit paint(const QString &name, const QString &color, double time, bool animated) const;

    // A constructor's argument, as Python source.
    Edit setArgument(const QString &name, const QString &key, const QString &value) const;
    Edit bringIn(const QString &name, double time) const;
    Edit removeObject(const QString &name) const;

    Edit setDuration(int step, double seconds) const;
    Edit setAnimation(int step, int animation, const QString &kind) const;
    Edit removeStep(int step) const;
    // Swaps a step with the timed one before (-1) or after (1) it.
    Edit moveStep(int step, int direction) const;
    // Plays a step's animations together with the ones before it.
    Edit joinPrevious(int step) const;

private:
    struct Site {
        const Step *step;
        const Py::Node *chain;
    };
    QList<Site> sites(const QString &name, double time) const;
    int insertionStep(const QString &name, double time) const;
    Edit insertAfter(int step, const QStringList &lines) const;
    Edit animated(const QString &name, const QString &method, const QString &value, double time) const;
    Edit refuse(const QString &why) const;
    // The edit, unless it leaves something using what isn't there yet.
    Edit checked(const Edit &edit, const QString &why) const;
    int lineStart(int position) const;
    int lineEnd(int position) const;
    QString argumentList(const QList<const Py::Node *> &arguments) const;
    bool mentions(int start, int end, const QString &name) const;
    int timedBeside(int step, int direction) const;
    int blockStart(int step) const;

    const QString &s;
    const Scene &m_scene;
};
