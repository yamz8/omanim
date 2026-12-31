#pragma once

#include <QEventLoopLocker>
#include <QLockFile>
#include <QObject>
#include <QProcess>
#include <QTemporaryDir>
#include <memory>

// Runs the user's Manim, which draws the real film. It runs the Python in the
// file, so only ever when the user asks for a render.
class Manim : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool installed READ installed NOTIFY changed)
    Q_PROPERTY(bool running READ running NOTIFY changed)
    Q_PROPERTY(bool installing READ installing NOTIFY changed)
    Q_PROPERTY(bool canInstall READ canInstall NOTIFY changed)
    // From 0 to 1, by the animations done.
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    // What went wrong last, and all Manim said about it.
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(QString log READ log NOTIFY changed)

public:
    struct Job {
        QString source;
        QString scene;
        // The file's own folder, for its imports and pictures.
        QString folder;
        // mp4, gif, mov or png, and l, m, h or k.
        QString format = "mp4";
        QString quality = "l";
        // 0 keeps the quality's own frame rate.
        int fps = 0;
        // Where the film goes, or nothing for a preview.
        QString output;
        int animations = 1;
    };

    // Tests pass a stand-in for manim, and a cache of their own.
    explicit Manim(QObject *parent = nullptr, const QString &command = {}, const QString &cache = {});
    ~Manim() override;

    bool installed() const { return !m_command.isEmpty(); }
    bool running() const { return m_process && !m_installing; }
    // Not a film someone asked to keep.
    bool previewing() const { return running() && m_job.output.isEmpty(); }
    bool installing() const { return m_installing; }
    bool canInstall() const;
    double progress() const { return m_progress; }
    QString error() const { return m_error; }
    QString log() const { return m_log; }

    void render(const Job &job);
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void install();
    Q_INVOKABLE void look();
    Q_INVOKABLE void clearError();

signals:
    void changed();
    void previewReady(const QString &path);
    void exported(const QString &path);
    void failed();

private:
    void begin(const QString &program, const QStringList &arguments, const QString &folder);
    void read();
    void finished(bool ok);
    void fail(const QString &message);
    QString explain() const;

    QString m_fixed;
    QString m_command;
    QString m_cache;
    // A ready preview still needs its file until the next render.
    std::unique_ptr<QLockFile> m_mediaLock;
    std::unique_ptr<QLockFile> m_runLock;
    std::unique_ptr<QTemporaryDir> m_run;
    QString m_media;
    std::unique_ptr<QProcess> m_process;
    // Closing the window must not cut an export short.
    std::unique_ptr<QEventLoopLocker> m_lock;
    Job m_job;
    bool m_installing = false;
    double m_progress = 0;
    QString m_error;
    QString m_log;
};
