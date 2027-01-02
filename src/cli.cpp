#include "cli.h"

#include <QCoreApplication>
#include <QDir>
#include <QEventLoop>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QPainter>
#include <QSaveFile>
#include <algorithm>
#include <cstdio>

#include "equations.h"
#include "filepaths.h"
#include "manim.h"
#include "quit.h"
#include "scene.h"
#include "stage.h"

namespace {

constexpr const char *usage = R"(omanim: build Manim animations by hand or in code

  omanim [open] [file.py]        Open the window
  omanim check <file.py>         List a file's scenes and steps, and what is wrong
  omanim frame <file.py>         Draw one moment as a PNG, without Manim
  omanim render <file.py>        Render the film with Manim (runs the file's Python)
  omanim skill install           Install the skill that teaches agents these commands

  --scene <name>      Which scene, when there are several
  -o, --output <file> What to write: .png for frame; .mp4, .gif, .mov or .png for render
  --at <seconds>      The moment to draw (the end by default)
  --quality <l|m|h|k> 480p, 720p, 1080p (default) or 4K. frame uses the same size
  --fps <n>           Frame rate for render. The quality's own, if left out
  --json              Print the result as JSON
)";

void print(FILE *to, const QString &text) { std::fputs((text + '\n').toUtf8().constData(), to); }

struct Options {
    QString file, scene, output, quality = "h";
    double at = -1;
    int fps = 0;
    bool json = false;
    QString error;
};

Options parse(const QStringList &arguments) {
    Options options;
    for (int i = 0; i < arguments.size(); ++i) {
        const QString &argument = arguments[i];
        auto value = [&] {
            if (i + 1 < arguments.size())
                return arguments[++i];
            options.error = argument + " needs a value";
            return QString();
        };
        if (argument == "--json") {
            options.json = true;
        } else if (argument == "--scene") {
            options.scene = value();
        } else if (argument == "-o" || argument == "--output") {
            options.output = value();
        } else if (argument == "--quality") {
            options.quality = value();
            if (options.error.isEmpty() && !QStringList{"l", "m", "h", "k"}.contains(options.quality))
                options.error = "--quality is l, m, h or k";
        } else if (argument == "--fps") {
            bool ok = false;
            options.fps = value().toInt(&ok);
            if (options.error.isEmpty() && (!ok || options.fps < 1 || options.fps > 240))
                options.error = "--fps needs a frame rate from 1 to 240";
        } else if (argument == "--at") {
            bool ok = false;
            options.at = value().toDouble(&ok);
            if (options.error.isEmpty() && (!ok || !qIsFinite(options.at) || options.at < 0))
                options.error = "--at needs a number of seconds";
        } else if (argument.startsWith('-')) {
            // Keep the first error. `--fps 30` is an unknown option, then a
            // stray value; reporting the value as a second file hides the option.
            if (options.error.isEmpty())
                options.error = "unknown option " + argument;
        } else if (options.file.isEmpty()) {
            options.file = argument;
        } else if (options.error.isEmpty()) {
            options.error = "one file at a time";
        }
    }
    if (options.error.isEmpty() && options.file.isEmpty())
        options.error = "which file?";
    return options;
}

int fail(const QString &message) {
    print(stderr, "omanim: " + message);
    return 1;
}

QString seconds(double time) { return QString::number(time, 'f', 3); }

int installSkill() {
    const QString folder = QDir::homePath() + "/.claude/skills/omanim";
    QFile skill(":/skill.md");
    QSaveFile file(folder + "/SKILL.md");
    file.setDirectWriteFallback(false);
    if (!skill.open(QIODevice::ReadOnly) || !QDir().mkpath(folder) || !file.open(QIODevice::WriteOnly)
        || file.write(skill.readAll()) < 0 || !file.commit())
        return fail("can't write to " + folder);
    print(stdout, file.fileName());
    return 0;
}

// The first equation Typst can't read, once it has answered for them all.
QString equationProblem(const Scene &scene) {
    for (const Step &step : scene.steps)
        if (step.kind == Step::Define)
            if (const Py::Node *root = chainRoot(step.node); root && root->isCall("MathTypst"))
                if (const Py::Node *equation = constructorArgument(*root, "math_expression"))
                    if (const QString error = Equations::instance().error(equation->text); !error.isEmpty())
                        return QString("line %1: %2").arg(step.line).arg(error);
    return {};
}

int check(const Options &options, const Scene &scene) {
    // Reading the scene asked Typst for its equations.
    Equations::instance().finish();
    if (const QString error = equationProblem(scene); !error.isEmpty())
        return fail(error);
    QJsonArray steps;
    for (const Step &step : scene.steps)
        if (step.timed() || !step.understood) {
            QJsonArray animations;
            for (const Animation &animation : step.animations)
                animations << QJsonObject{{"kind", animation.kind}, {"target", animation.target}};
            QJsonObject object{{"line", step.line},
                               {"begin", step.begin},
                               {"duration", step.duration},
                               {"onCanvas", step.understood},
                               {"animations", animations}};
            if (!step.why.isEmpty())
                object.insert("why", step.why);
            steps << object;
        }
    const int hidden = int(scene.steps.size()) - scene.understoodSteps();
    if (options.json) {
        print(stdout, QString::fromUtf8(QJsonDocument(QJsonObject{{"scenes", QJsonArray::fromStringList(scene.names)},
                                                                  {"scene", scene.name},
                                                                  {"duration", scene.duration},
                                                                  {"durationComplete", scene.durationComplete},
                                                                  {"stepsOnlyManimShows", hidden},
                                                                  {"steps", steps}})
                                             .toJson(QJsonDocument::Compact)));
        return 0;
    }
    print(stdout, scene.durationComplete ? QString("%1: %2 s").arg(scene.name, seconds(scene.duration))
                                         : QString("%1: at least %2 s (a block's plays are not counted)").arg(scene.name, seconds(scene.duration)));
    for (const QJsonValue &step : std::as_const(steps)) {
        QStringList animations;
        for (const QJsonValue &animation : step["animations"].toArray())
            animations << animation["kind"].toString() + ' ' + animation["target"].toString();
        const QString what = animations.isEmpty() ? QString("-") : animations.join(", ");
        const QString why = step["why"].toString();
        print(stdout, QString("  line %1, %2 s for %3 s: %4%5")
                          .arg(QString::number(step["line"].toInt()), seconds(step["begin"].toDouble()), seconds(step["duration"].toDouble()), what,
                               why.isEmpty() ? QString() : QString(" — " + why)));
    }
    return 0;
}

int frame(const Options &options, const QString &source, Scene scene) {
    if (!options.output.endsWith(".png", Qt::CaseInsensitive))
        return fail("frame needs -o <file.png>");
    // Reading the scene asked Typst for its equations; they are in the next.
    Equations::instance().finish();
    scene = Scene::read(source, options.scene);
    if (const QString error = equationProblem(scene); !error.isEmpty())
        return fail(error);
    if (options.at > scene.duration + 1e-6)
        print(stderr, QString("omanim: %1 s is past the end (%2 s); drawing the end").arg(seconds(options.at), seconds(scene.duration)));
    // The same sizes Manim uses for l, m, h and k, so a frame can be the film's.
    const QSize size = options.quality == "l" ? QSize(854, 480)
                       : options.quality == "m" ? QSize(1280, 720)
                       : options.quality == "k" ? QSize(3840, 2160)
                                                : QSize(1920, 1080);
    QImage image(size, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::black);
    QPainter painter(&image);
    paintWorld(painter, scene.at(options.at < 0 ? scene.duration : std::min(options.at, scene.duration)), QRectF(image.rect()));
    painter.end();
    QSaveFile file(options.output);
    file.setDirectWriteFallback(false);
    if (!file.open(QIODevice::WriteOnly) || !image.save(&file, "PNG") || !file.commit())
        return fail("can't write to " + options.output);
    const int hidden = int(scene.steps.size()) - scene.understoodSteps();
    if (options.json)
        print(stdout, QString::fromUtf8(QJsonDocument(QJsonObject{{"output", options.output}, {"stepsOnlyManimShows", hidden}}).toJson(QJsonDocument::Compact)));
    else
        print(stdout, options.output);
    return 0;
}

int render(const Options &options, const QString &source, const Scene &scene) {
    const QString format = QFileInfo(options.output).suffix().toLower();
    if (!QStringList{"mp4", "gif", "mov", "png"}.contains(format))
        return fail("render needs -o <file> ending in .mp4, .gif, .mov or .png");
    // Better said now than after Manim has rendered it all.
    if (!QFileInfo(options.output).absoluteDir().exists())
        return fail("there is no folder " + QFileInfo(options.output).absolutePath());
    Manim manim;
    if (!manim.installed())
        return fail("Manim isn't installed: uv tool install --with typst manim");
    QEventLoop loop;
    quitOnSignals(&loop);
    bool done = false;
    QObject::connect(&manim, &Manim::exported, &loop, [&] {
        done = true;
        loop.quit();
    });
    QObject::connect(&manim, &Manim::failed, &loop, &QEventLoop::quit, Qt::QueuedConnection);
    Manim::Job job;
    job.source = source;
    job.scene = scene.name;
    job.folder = QFileInfo(options.file).absolutePath();
    job.format = format;
    job.quality = options.quality;
    job.fps = options.fps;
    job.output = QFileInfo(options.output).absoluteFilePath();
    manim.render(job);
    if (!done)
        loop.exec();
    if (!done) {
        const QString trace = manim.log().trimmed();
        if (!manim.running() && !trace.isEmpty())
            print(stderr, trace);
        return fail(manim.running() ? QStringLiteral("render interrupted") : manim.error());
    }
    print(stdout, options.json ? QString::fromUtf8(QJsonDocument(QJsonObject{{"output", options.output}}).toJson(QJsonDocument::Compact)) : options.output);
    return 0;
}

} // namespace

bool Cli::handles(const QStringList &arguments) {
    static const QStringList commands{"check", "frame", "render", "skill", "help", "--help", "-h", "--version"};
    // A file of that name in this folder is opened with `omanim open check`.
    return !arguments.isEmpty() && commands.contains(arguments[0]);
}

int Cli::run(const QStringList &arguments) {
    const QString &command = arguments[0];
    if (command == "--version") {
        print(stdout, "omanim " + QCoreApplication::applicationVersion());
        return 0;
    }
    if (command == "help" || command == "--help" || command == "-h") {
        print(stdout, QString::fromUtf8(usage).trimmed());
        return 0;
    }
    if (command == "skill")
        return arguments.mid(1) == QStringList{"install"} ? installSkill() : fail("did you mean: omanim skill install");
    const Options options = parse(arguments.mid(1));
    if (!options.error.isEmpty())
        return fail(options.error);
    QFile file(options.file);
    // /dev/stdin and shell process substitutions can be pipes.
    if (QFileInfo(file).isDir() || !file.open(QIODevice::ReadOnly))
        return fail("can't open " + options.file);
    if (command != "check" && !options.output.isEmpty() && sameFile(options.output, options.file))
        return fail("the output would overwrite " + options.file);
    const QByteArray bytes = file.readAll();
    if (file.error() != QFileDevice::NoError)
        return fail("can't read " + options.file);
    if (!bytes.isValidUtf8())
        return fail(options.file + " isn't UTF-8 text");
    const QString source = QString::fromUtf8(bytes).replace("\r\n", "\n");
    const Scene scene = Scene::read(source, options.scene);
    if (!scene.problem.message.isEmpty())
        return fail(QString("line %1: %2").arg(scene.problem.line).arg(scene.problem.message));
    if (scene.names.isEmpty() || scene.bodyStart < 0)
        return fail("there is no Manim scene in " + options.file);
    if (!options.scene.isEmpty() && scene.name != options.scene)
        return fail("there is no scene called " + options.scene + "; there is " + scene.names.join(", "));
    return command == "check" ? check(options, scene) : command == "frame" ? frame(options, source, scene) : render(options, source, scene);
}
