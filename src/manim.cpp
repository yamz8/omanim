#include "manim.h"

#include <QCryptographicHash>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QRegularExpression>
#include <QSaveFile>
#include <QStandardPaths>

namespace {

// A crash leaves the owner's lock beside the directory. Ignore directories
// without one, including a run another window has only just created.
void removeAbandonedRuns(const QDir &folder) {
    const auto locks = folder.entryInfoList({"run-??????.lock"}, QDir::Files | QDir::NoSymLinks);
    for (const QFileInfo &file : locks) {
        QLockFile owner(file.filePath());
        owner.setStaleLockTime(0);
        if (!owner.tryLock())
            continue;
        const QFileInfo run(folder, file.completeBaseName());
        if (!run.isSymLink() && run.isDir())
            QDir(run.filePath()).removeRecursively();
    }
}

} // namespace

Manim::Manim(QObject *parent, const QString &command, const QString &cache)
    : QObject(parent), m_fixed(command),
      m_cache(cache.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::GenericCacheLocation) + "/omanim" : cache) {
    look();
}

Manim::~Manim() {
    if (m_process) {
        m_process->disconnect(this);
        m_process->terminate();
        if (!m_process->waitForFinished(1000))
            m_process->kill();
        m_process->waitForFinished(1000);
    }
}

void Manim::look() {
    m_command.clear();
    QStringList places{m_fixed, qEnvironmentVariable("OMANIM_MANIM")};
    if (m_fixed.isEmpty())
        places << QStandardPaths::findExecutable("manim") << QDir::homePath() + "/.local/bin/manim";
    for (const QString &place : places)
        if (m_command.isEmpty() && !place.isEmpty() && QFileInfo(place).isExecutable())
            m_command = place;
    emit changed();
}

bool Manim::canInstall() const { return !QStandardPaths::findExecutable("uv").isEmpty(); }

void Manim::clearError() {
    m_error.clear();
    emit changed();
}

void Manim::begin(const QString &program, const QStringList &arguments, const QString &folder) {
    m_error.clear();
    m_log.clear();
    m_progress = 0;
    m_process = std::make_unique<QProcess>();
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    m_process->setWorkingDirectory(folder);
    QProcessEnvironment environment = QProcessEnvironment::systemEnvironment();
    // Wide enough that Manim never breaks a message over lines.
    environment.insert("COLUMNS", "400");
    environment.insert("NO_COLOR", "1");
    environment.insert("PYTHONWARNINGS", "ignore");
    // The run directory holds sitecustomize.py, which appends the scene folder
    // after the standard library. The scene folder itself must not be on
    // PYTHONPATH: that is searched before the standard library, so a bisect.py
    // beside the scene would hide the real one.
    if (m_run && m_run->isValid()) {
        const QString path = environment.value("PYTHONPATH");
        environment.insert("PYTHONPATH", path.isEmpty() ? m_run->path() : m_run->path() + ':' + path);
    }
    m_process->setProcessEnvironment(environment);
    connect(m_process.get(), &QProcess::readyRead, this, &Manim::read);
    connect(m_process.get(), &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        read();
        finished(code == 0 && status == QProcess::NormalExit);
    });
    connect(m_process.get(), &QProcess::errorOccurred, this, [this, program](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart)
            fail(tr("%1 can't be started").arg(program));
    });
    m_process->start(program, arguments);
    emit changed();
}

void Manim::render(const Job &job) {
    if (m_process || !installed())
        return;
    m_job = job;
    // Reuse unchanged animations, but never another window's script or film.
    const QByteArray hash = QCryptographicHash::hash((job.folder + '/' + job.scene).toUtf8(), QCryptographicHash::Sha1).toHex().left(12);
    const QString folder = m_cache + '/' + QString::fromLatin1(hash);
    QDir().mkpath(folder);
    removeAbandonedRuns(folder);
    // A fresh path also keeps Python from loading stale bytecode after a
    // same-length edit in the same second.
    m_run = std::make_unique<QTemporaryDir>(folder + "/run-XXXXXX");
    if (!m_run->isValid()) {
        fail(tr("Can't write to %1").arg(folder));
        return;
    }
    m_runLock = std::make_unique<QLockFile>(m_run->path() + ".lock");
    if (!m_runLock->tryLock()) {
        fail(tr("Can't write to %1").arg(folder));
        return;
    }
    const QString script = m_run->filePath("scene.py");
    // sys.path[0] is this directory, so site.py imports this before the scene.
    // Append the scene folder after the standard library, where a local import
    // can find it and a name like bisect cannot hide the real one.
    const QString sceneFolder = job.folder.isEmpty() ? QDir::homePath() : job.folder;
    QString quoted;
    quoted.reserve(sceneFolder.size() + 2);
    quoted += '"';
    for (const QChar c : sceneFolder) {
        if (c == '\\' || c == '"')
            quoted += '\\';
        if (c == '\n')
            quoted += "\\n";
        else
            quoted += c;
    }
    quoted += '"';
    QSaveFile hook(m_run->filePath("sitecustomize.py"));
    hook.setDirectWriteFallback(false);
    const QByteArray hookBody = "import sys\nsys.path.append(" + quoted.toUtf8() + ")\n";
    if (!hook.open(QIODevice::WriteOnly) || hook.write(hookBody) < 0 || !hook.commit()) {
        fail(tr("Can't write to %1").arg(m_run->path()));
        return;
    }
    QSaveFile file(script);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || file.write(job.source.toUtf8()) < 0 || !file.commit()) {
        fail(tr("Can't write to %1").arg(folder));
        return;
    }
    // If another render or preview owns the cache, render privately instead
    // of blocking or deleting its output. A long export never times out.
    m_mediaLock = std::make_unique<QLockFile>(folder + "/media.lock");
    m_mediaLock->setStaleLockTime(0);
    m_media = m_mediaLock->tryLock() ? folder + "/media" : m_run->filePath("media");
    QStringList arguments{"render", "-q", job.quality, "--media_dir", m_media, "--progress_bar", "none", "-o", "film"};
    if (job.fps > 0)
        arguments << "--fps" << QString::number(job.fps);
    if (job.format == "png")
        arguments << "-s";
    else
        arguments << "--format" << job.format;
    if (job.format == "mov")
        arguments << "-t";
    // Whatever film is found afterwards is then from this run.
    QDirIterator old(m_media, {"film*"}, QDir::Files, QDirIterator::Subdirectories);
    while (old.hasNext())
        QFile::remove(old.next());
    if (!job.output.isEmpty())
        m_lock = std::make_unique<QEventLoopLocker>();
    begin(m_command, arguments << script << job.scene, job.folder.isEmpty() ? QDir::homePath() : job.folder);
}

void Manim::install() {
    if (m_process)
        return;
    m_installing = true;
    // The typst package is what MathTypst sets equations with.
    begin(QStandardPaths::findExecutable("uv"), {"tool", "install", "--with", "typst", "manim"}, QDir::homePath());
}

void Manim::cancel() {
    if (!m_process)
        return;
    m_process->disconnect(this);
    m_process->kill();
    m_process->waitForFinished(1000);
    m_process.reset();
    m_mediaLock.reset();
    m_run.reset();
    m_runLock.reset();
    m_lock.reset();
    m_installing = false;
    emit changed();
}

void Manim::read() {
    m_log += QString::fromUtf8(m_process->readAll());
    static const QRegularExpression animation("Animation (\\d+)");
    int last = -1;
    for (auto it = animation.globalMatch(m_log); it.hasNext();)
        last = std::max(last, it.next().captured(1).toInt());
    m_progress = std::clamp((last + 1.0) / std::max(1, m_job.animations), 0.0, 1.0);
    emit changed();
}

void Manim::fail(const QString &message) {
    m_error = message;
    // Its own signal is on the stack when this comes from the process.
    if (m_process)
        m_process.release()->deleteLater();
    m_mediaLock.reset();
    m_run.reset();
    m_runLock.reset();
    m_lock.reset();
    m_installing = false;
    emit changed();
    emit failed();
}

// The line of a Python traceback that says what it was.
QString Manim::explain() const {
    static const QRegularExpression error("^(\\w*(?:Error|Exception|Interrupt|NotFound)\\w*:.*)$");
    // The scene is copied to scene.py unchanged, so this line is the user's.
    // Only the copy in the run folder: Manim has a scene.py of its own. Python
    // writes `File ".../scene.py", line 5`; Manim's own tracebacks `.../scene.py:5 in`.
    static const QRegularExpression where("/run[^/\"]*/scene\\.py(?:\", line |:)(\\d+)");
    QString found, line;
    for (const QString &each : m_log.split('\n')) {
        const QString trimmed = each.trimmed();
        if (const auto at = where.match(trimmed); at.hasMatch())
            line = at.captured(1);
        if (const auto match = error.match(trimmed); match.hasMatch())
            found = match.captured(1).trimmed();
    }
    if (found.contains("'typst' Python package"))
        return tr("Manim needs the typst package for equations: uv tool install --with typst manim");
    if (found.contains("latex", Qt::CaseInsensitive) || m_log.contains("No such file or directory: 'latex'"))
        return tr("This scene uses LaTeX, which isn't installed. An Equation needs only Typst.");
    if (found.isEmpty())
        return tr("Manim stopped without saying why");
    return line.isEmpty() ? found : QString("line %1: %2").arg(line, found);
}

void Manim::finished(bool ok) {
    if (m_installing) {
        if (!ok) {
            fail(tr("Manim couldn't be installed"));
            return;
        }
        m_process.release()->deleteLater();
        m_installing = false;
        look();
        return;
    }
    if (!ok) {
        fail(explain());
        return;
    }
    QString film;
    QDirIterator made(m_media, {"film*." + m_job.format}, QDir::Files, QDirIterator::Subdirectories);
    while (made.hasNext())
        film = made.next();
    if (film.isEmpty()) {
        fail(tr("Manim finished but made no film. Does the scene have an animation?"));
        return;
    }
    if (m_job.output.isEmpty()) {
        m_process.release()->deleteLater();
        m_progress = 1;
        emit changed();
        emit previewReady(film);
        return;
    }
    QFile from(film);
    QSaveFile to(m_job.output);
    to.setDirectWriteFallback(false);
    bool copied = from.open(QIODevice::ReadOnly) && to.open(QIODevice::WriteOnly);
    while (copied && !from.atEnd()) {
        const QByteArray piece = from.read(1 << 20);
        copied = !piece.isEmpty() && to.write(piece) == piece.size();
    }
    if (!copied || !to.commit()) {
        fail(tr("Can't write to %1").arg(m_job.output));
        return;
    }
    const QString output = m_job.output;
    m_process.release()->deleteLater();
    m_mediaLock.reset();
    m_run.reset();
    m_runLock.reset();
    m_lock.reset();
    m_progress = 1;
    emit changed();
    emit exported(output);
}
