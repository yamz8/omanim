#pragma once

#include <QFileSystemWatcher>
#include <QObject>
#include <QTextCursor>
#include <QPointer>
#include <QQuickTextDocument>
#include <QTextDocument>
#include <QTimer>
#include <QHash>
#include <QVariantList>

#include "edits.h"
#include "filepicker.h"
#include "highlighter.h"
#include "manim.h"
#include "scene.h"

// The open file. Its text is the one truth: the canvas, the timeline and the
// properties are read from it, and what they change they change in it, so one
// undo covers them all.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString fileName READ fileName NOTIFY fileChanged)
    Q_PROPERTY(bool untitled READ untitled NOTIFY fileChanged)
    Q_PROPERTY(bool dirty READ dirty NOTIFY fileChanged)
    // The file changed on disk while there is unsaved work here.
    Q_PROPERTY(bool conflict READ conflict NOTIFY fileChanged)
    Q_PROPERTY(QStringList sceneNames READ sceneNames NOTIFY sceneChanged)
    Q_PROPERTY(QString sceneName READ sceneName WRITE setSceneName NOTIFY sceneChanged)
    // Why the canvas can't follow the text just now, or nothing.
    Q_PROPERTY(QString problem READ problem NOTIFY sceneChanged)
    Q_PROPERTY(int problemLine READ problemLine NOTIFY sceneChanged)
    // Steps only Manim can show.
    Q_PROPERTY(int codeSteps READ codeSteps NOTIFY sceneChanged)
    Q_PROPERTY(QVariantList timeline READ timeline NOTIFY sceneChanged)
    Q_PROPERTY(double duration READ duration NOTIFY sceneChanged)
    Q_PROPERTY(double time READ time WRITE setTime NOTIFY stageChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(bool animating READ animating WRITE setAnimating NOTIFY animatingChanged)
    // The object picked last, and all that are picked.
    Q_PROPERTY(QString selected READ selected WRITE select NOTIFY selectionChanged)
    Q_PROPERTY(QStringList selection READ selection NOTIFY selectionChanged)
    // Lines the thing being dragged has snapped to, as {across, at}.
    Q_PROPERTY(QVariantList guides READ guides NOTIFY guidesChanged)
    Q_PROPERTY(int selectedStep READ selectedStep WRITE selectStep NOTIFY selectionChanged)
    Q_PROPERTY(QVariantMap properties READ properties NOTIFY selectionChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY undoChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY undoChanged)
    Q_PROPERTY(Manim *manim READ manim CONSTANT)

public:
    Backend(Theme *theme, FilePicker *picker, Manim *manim, QObject *parent = nullptr);

    QString fileName() const;
    QString path() const { return m_path; }
    bool untitled() const { return m_path.isEmpty(); }
    bool dirty() const { return m_dirty; }
    bool conflict() const { return m_conflict; }
    QStringList sceneNames() const { return m_scene.names; }
    QString sceneName() const { return m_scene.name; }
    void setSceneName(const QString &name);
    QString problem() const { return m_problem.message; }
    int problemLine() const { return m_problem.line; }
    int codeSteps() const { return int(m_scene.steps.size()) - m_scene.understoodSteps(); }
    QVariantList timeline() const;
    double duration() const { return m_scene.duration; }
    double time() const { return m_time; }
    void setTime(double time);
    bool playing() const { return m_playing; }
    bool animating() const { return m_animating; }
    void setAnimating(bool animating);
    QString selected() const { return m_selection.isEmpty() ? QString() : m_selection.last(); }
    QStringList selection() const { return m_selection; }
    QVariantList guides() const { return m_guides; }
    void select(const QString &name);
    int selectedStep() const { return m_selectedStep; }
    void selectStep(int step);
    QVariantMap properties() const;
    bool canUndo() const { return m_document && m_document->isUndoAvailable(); }
    bool canRedo() const { return m_document && m_document->isRedoAvailable(); }
    Manim *manim() const { return m_manim; }

    const World &world() const { return m_world; }
    QString source() const { return m_source; }

    Q_INVOKABLE void attach(QQuickTextDocument *document);
    Q_INVOKABLE void open(const QString &path);
    Q_INVOKABLE void openDialog();
    Q_INVOKABLE void newFile();
    Q_INVOKABLE void save();
    Q_INVOKABLE void saveAs();
    Q_INVOKABLE void reload();
    Q_INVOKABLE void keepMine();

    Q_INVOKABLE void togglePlaying();
    // To the last moment with something on screen: what one would go on from.
    Q_INVOKABLE void showWork();
    // Moves a playing scene on by this many seconds.
    Q_INVOKABLE void advance(double seconds);
    // To the start or end of the step before or after the playhead.
    Q_INVOKABLE void jump(int direction);

    Q_INVOKABLE void addObject(const QString &kind, QPointF at);
    // The same in the clearest place there is, for when the mouse points at none.
    Q_INVOKABLE void addInSpace(const QString &kind);
    // There, or else in free space when it wouldn't fit or would hide another.
    Q_INVOKABLE void addNear(const QString &kind, QPointF at);
    // A number as it is typed: with a decimal comma or a point, or in percent.
    Q_INVOKABLE static double typed(const QString &text);
    Q_INVOKABLE void addWait();
    Q_INVOKABLE void duplicate();
    // Moves the picked object along the other picked one, or along the path it
    // stands on.
    Q_INVOKABLE void follow();
    // Keeps one of two picked beside the other from here on, or lets go of
    // what the picked one is attached to.
    Q_INVOKABLE void attach();
    Q_INVOKABLE void detach();
    // A line touching a graph, points on two graphs in step, or a line between
    // two objects, from here on.
    Q_INVOKABLE void tie();
    // The first of two picked turns into the other.
    Q_INVOKABLE void turnInto();
    // On the axes picked, or the last ones on screen, or new ones.
    Q_INVOKABLE void addGraph();
    Q_INVOKABLE void toggle(const QString &name);
    Q_INVOKABLE void selectAll();
    // Everything this box in the frame touches.
    Q_INVOKABLE void selectIn(QPointF from, QPointF to);

    // A drag of all that is picked is one change to undo. Within `reach` of
    // something to line up with, it snaps; 0 leaves it free.
    Q_INVOKABLE void beginDrag();
    Q_INVOKABLE void dragBy(QPointF delta, double reach);
    Q_INVOKABLE void dragCorner(double across, double up);
    Q_INVOKABLE void dragLineEnd(bool end, QPointF to, double reach);
    Q_INVOKABLE void endDrag();
    // Back to how it was before the drag, still picked.
    Q_INVOKABLE void dropDrag();
    // One after another they are one change to undo.
    Q_INVOKABLE void nudge(double x, double y);
    // The next animated change is a move of its own.
    Q_INVOKABLE void startMove();
    // left, center, right, top, middle or bottom.
    Q_INVOKABLE void align(const QString &where);
    // Equal gaps between the picked, across or up.
    Q_INVOKABLE void spread(bool across);
    Q_INVOKABLE void resize(double factor);
    Q_INVOKABLE void turn(double degrees);
    Q_INVOKABLE void paint(const QString &color);
    Q_INVOKABLE bool setProperty(const QString &key, const QString &value);
    // Shows what is being typed, as far as it can be read, before it counts.
    Q_INVOKABLE void draft(const QString &key, const QString &value);
    Q_INVOKABLE void endDraft();
    Q_INVOKABLE void bringIn(const QString &name);
    // They fade out at the playhead.
    Q_INVOKABLE void takeAway();
    // The selected step, or else the selected object.
    Q_INVOKABLE void removeSelected();
    Q_INVOKABLE void selectNext(int direction);
    Q_INVOKABLE bool setStepDuration(int step, double seconds, bool follows);
    Q_INVOKABLE void setStepAnimation(int step, int animation, const QString &kind);
    Q_INVOKABLE void setStepPace(int step, const QString &easing);
    Q_INVOKABLE void moveStep(int direction);
    // This many places earlier or later, as one change.
    // Which step this one is once something was written before it.
    Q_INVOKABLE void hold(int step);
    Q_INVOKABLE int held() const;
    Q_INVOKABLE void dropStep(int step, int places);
    Q_INVOKABLE void joinPrevious();
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();

    Q_INVOKABLE void preview();
    Q_INVOKABLE void exportDialog(const QString &format, const QString &quality);

    // For the code view.
    Q_INVOKABLE int lineOf(int position) const;
    Q_INVOKABLE int positionOfLine(int line) const;
    Q_INVOKABLE int lineCount() const { return m_document->blockCount(); }
    Q_INVOKABLE int newline(int start, int end);
    Q_INVOKABLE int indent(int start, int end, bool out);

signals:
    void fileChanged();
    void sceneChanged();
    void stageChanged();
    void selectionChanged();
    void playingChanged();
    void animatingChanged();
    void guidesChanged();
    void undoChanged();
    // A word to the user that goes away by itself.
    void said(const QString &message);
    // Another file or scene is here, to be shown where its work is.
    void opened();
    // Give the inspector a chance to commit a field before replacing this text.
    void beforeReload();
    void saved();
    void saveDismissed();

private:
    void follow(QTextDocument *document);
    void read();
    void refreshWorld();
    void arrive();
    bool apply(const Edit &edit, bool follows = false);
    bool editable();
    QByteArray sourceBytes() const;
    void rememberDisk(const QByteArray &bytes);
    bool readScene(const QString &path, QByteArray *bytes, bool reportError = true);
    void load(const QString &path, const QByteArray &bytes);
    void replaceText(const QByteArray &bytes);
    void setText(const QString &text);
    bool write(const QString &path, bool replaceConfirmed = false);
    void watch();
    void diskChanged();
    void reconcile(const QByteArray &bytes);
    // Lands the playhead on a whole step before the objects are changed.
    void settle(const QStringList &names);
    // What to move, size or turn for these: a graph's axes for a graph, and
    // when it is animated, axes with the graphs on them.
    QStringList carriers(const QStringList &names, bool moving);
    QStringList graphsOn(const QString &axes) const;
    bool scale(double across, double up, bool follows);
    // Which picked object could move, and along which path.
    std::optional<QPair<QString, QString>> rider() const;
    // Which of two picked would be attached to which.
    std::optional<QPair<QString, QString>> pair() const;
    // What is attached to something: the one picked, or one of two to the other.
    QString bound() const;
    QPointF landing(const QString &kind, QPointF at) const;
    QTextCursor m_held;
    // The step picked, or else the animation at the playhead.
    int stepHere() const;
    // Whether an animated change would correct a move that ends here.
    bool correcting() const;
    // Where a time in `before` is now: the end of a step stays its end.
    double sameMoment(const Scene &before, double time) const;
    static double sameMoment(const Scene &before, const Scene &after, double time);
    void showDraft();
    bool moveTo(const QList<QPair<QString, QPointF>> &places, bool follows);
    bool takesFunction(const Edit &edit) const;
    void setGuides(const QVariantList &guides);
    Editor editor() const { return Editor(m_source, m_scene, m_anew); }
    void renderTo(const QString &output, const QString &format, const QString &quality);

    FilePicker *m_picker;
    Manim *m_manim;
    Theme *m_theme;
    // The code view's own, once there is one: Qt Quick frees a document it is
    // lent, so it has to be this way round.
    QPointer<QTextDocument> m_document;
    QFileSystemWatcher m_watcher;
    QTimer m_diskSettled;

    QString m_path;
    // Watch the bytes for external changes and compare edits as plain text.
    QByteArray m_onDisk;
    QString m_savedSource;
    bool m_dirty = false;
    bool m_conflict = false;

    QString m_source;
    QString m_wantedScene;
    Scene m_scene;
    Py::Problem m_problem;
    World m_world;
    double m_time = 0;
    bool m_playing = false;
    bool m_animating = false;
    QStringList m_selection;
    QVariantList m_guides;
    // Where everything was when the drag began.
    QHash<QString, QRectF> m_dragged;
    QHash<QString, QRectF> m_still;
    // The paths what is dragged could rest on, and the one it does.
    QList<QPair<QString, QPainterPath>> m_paths;
    QHash<QString, QList<QPointF>> m_landmarks;
    QString m_along;
    // Changes are only shown, not written, while m_drafting. m_draft is the
    // text with the last one, while someone types it.
    bool m_drafting = false;
    bool m_typing = false;
    // An equation was drawn meanwhile.
    bool m_late = false;
    QString m_draft;
    bool m_dragging = false;
    bool m_anew = false;
    // The text's revision after the last nudge, and what it moved.
    int m_nudged = -1;
    QStringList m_nudgedNames;
    double m_nudgedAt = 0;
    int m_selectedStep = -1;
    // A drag that began at the end of a ride, and when: each move of it is
    // made afresh, since it may correct the ride or go on from it.
    double m_rideEnd = -1;

    // Where the user was before each change, and after it when it was undone,
    // by the document's count of what there is to undo.
    struct Place {
        QString scene;
        double time = 0;
        QStringList selection;
        int step = -1;
    };
    Place here() const { return {m_scene.name, m_time, m_selection, m_selectedStep}; }
    void goTo(const Place &place);
    QHash<int, Place> m_before, m_after;
    int m_undoSteps = 0;
    bool m_applying = false;

    enum class Saving { Nothing, Scene, Film };
    Saving m_saving = Saving::Nothing;
    QString m_exportFormat, m_exportQuality;
};
