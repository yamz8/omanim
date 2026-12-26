#include "equations.h"

#include <QEventLoop>
#include <QPaintDevice>
#include <QPaintEngine>
#include <QPainter>
#include <QProcess>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QSvgRenderer>

namespace {

// Paints nothing and keeps every filled outline, so Qt's SVG reader finds
// them whatever way Typst writes its files.
class Collector : public QPaintEngine {
public:
    Collector() : QPaintEngine(AllFeatures) {}
    bool begin(QPaintDevice *) override { return true; }
    bool end() override { return true; }
    void updateState(const QPaintEngineState &state) override {
        if (state.state() & DirtyTransform)
            m_transform = state.transform();
    }
    void drawPixmap(const QRectF &, const QPixmap &, const QRectF &) override {}
    void drawPath(const QPainterPath &path) override {
        // Fraction bars and roots are strokes; as thin shapes they are filled
        // like the letters.
        QPainterPath shape = path;
        if (painter()->brush().style() == Qt::NoBrush) {
            if (painter()->pen().style() == Qt::NoPen)
                return;
            shape = QPainterPathStroker(painter()->pen()).createStroke(path);
        }
        const QPainterPath mapped = m_transform.map(shape);
        if (!mapped.boundingRect().isNull())
            paths << mapped;
    }
    void drawPolygon(const QPointF *points, int count, PolygonDrawMode mode) override {
        QPainterPath path;
        path.addPolygon(QPolygonF(QList<QPointF>(points, points + count)));
        if (mode != PolylineMode)
            path.closeSubpath();
        drawPath(path);
    }
    Type type() const override { return User; }

    QList<QPainterPath> paths;

private:
    QTransform m_transform;
};

class Sheet : public QPaintDevice {
public:
    QPaintEngine *paintEngine() const override { return &collector; }
    mutable Collector collector;

protected:
    int metric(PaintDeviceMetric metric) const override {
        switch (metric) {
        case PdmWidth:
        case PdmHeight:
            return 1000;
        case PdmDpiX:
        case PdmDpiY:
        case PdmPhysicalDpiX:
        case PdmPhysicalDpiY:
            return 72;
        case PdmDevicePixelRatio:
            return 1;
        case PdmDevicePixelRatioScaled:
            return int(devicePixelRatioFScale());
        default:
            return 100;
        }
    }
};

} // namespace

Equations &Equations::instance() {
    static auto *equations = new Equations;
    return *equations;
}

QList<QPainterPath> Equations::outlines(const QString &source) {
    const auto found = m_outlines.constFind(source);
    if (found != m_outlines.constEnd())
        return *found;
    if (!m_running.contains(source))
        start(source);
    return {};
}

void Equations::start(const QString &source) {
    const QString typst = QStandardPaths::findExecutable("typst");
    if (typst.isEmpty()) {
        m_outlines.insert(source, {});
        m_errors.insert(source, tr("Typst isn't installed, so equations show as boxes here"));
        return;
    }
    m_running << source;
    auto *process = new QProcess(this);
    connect(process, &QProcess::finished, this, [this, process, source](int code, QProcess::ExitStatus status) {
        process->deleteLater();
        m_running.remove(source);
        // Typing leaves many half-written equations behind; keep a few.
        if (m_outlines.size() > 300) {
            m_outlines.clear();
            m_errors.clear();
        }
        QList<QPainterPath> paths;
        if (code == 0 && status == QProcess::NormalExit) {
            paths = readSvg(process->readAllStandardOutput());
        } else {
            const QString said = QString::fromUtf8(process->readAllStandardError());
            const QString first = said.section('\n', 0, 0).remove("error: ").trimmed();
            m_errors.insert(source, tr("Typst can't read this equation: %1").arg(first));
        }
        m_outlines.insert(source, paths);
        emit changed();
    });
    connect(process, &QProcess::errorOccurred, this, [this, process, source](QProcess::ProcessError error) {
        if (error != QProcess::FailedToStart)
            return;
        process->deleteLater();
        m_running.remove(source);
        m_outlines.insert(source, {});
        m_errors.insert(source, tr("Typst can't be started"));
        emit changed();
    });
    // The page Manim's own Typst template sets up. The root is a folder with
    // nothing in it to read.
    static const QTemporaryDir empty;
    process->start(typst, {"compile", "--format", "svg", "--root", empty.path(), "-", "-"});
    process->write("#set page(width: auto, height: auto, margin: 0pt, fill: none)\n#set text(size: 10pt)\n\n$ "
                   + source.toUtf8() + " $\n");
    process->closeWriteChannel();
}

void Equations::finish() {
    QEventLoop loop;
    connect(this, &Equations::changed, &loop, [&] {
        if (m_running.isEmpty())
            loop.quit();
    });
    if (!m_running.isEmpty())
        loop.exec();
}

QList<QPainterPath> Equations::readSvg(const QByteArray &svg) {
    QSvgRenderer renderer(svg);
    const QSizeF size = renderer.viewBoxF().size();
    if (!renderer.isValid() || size.isEmpty())
        return {};
    Sheet sheet;
    QPainter painter(&sheet);
    // Drawn large, so Qt's curves keep their shape in whole-pixel steps.
    constexpr double zoom = 10;
    renderer.render(&painter, QRectF(QPointF(), size * zoom));
    painter.end();
    // Manim makes 10 pt text, its size 48, half a unit high.
    constexpr double units = 0.05 / zoom;
    QList<QPainterPath> paths;
    for (const QPainterPath &path : std::as_const(sheet.collector.paths))
        paths << QTransform::fromScale(units, -units).map(path);
    return paths;
}
