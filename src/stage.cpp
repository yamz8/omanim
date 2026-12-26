#include "stage.h"

#include <QPainter>

namespace {

QTransform toPixels(const QRectF &frame) {
    const double scale = frame.height() / frameHeight;
    return QTransform(scale, 0, 0, -scale, frame.center().x(), frame.center().y());
}

} // namespace

void paintWorld(QPainter &painter, const World &world, const QRectF &frame) {
    painter.save();
    painter.setClipRect(frame);
    painter.fillRect(frame, world.background);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setTransform(toPixels(frame), true);
    for (const QString &name : world.shown) {
        const Object object = world.objects.value(name);
        for (const Part &part : object.parts) {
            if (part.fillOpacity > 0) {
                QColor fill = part.fill;
                fill.setAlphaF(float(std::clamp(part.fillOpacity, 0.0, 1.0)));
                painter.fillPath(part.path, fill);
            }
            if (part.strokeWidth > 0 && part.strokeOpacity > 0) {
                QColor stroke = part.stroke;
                stroke.setAlphaF(float(std::clamp(part.strokeOpacity, 0.0, 1.0)));
                // Manim's stroke widths are hundredths of a unit.
                painter.strokePath(part.path, QPen(stroke, part.strokeWidth / 100, Qt::SolidLine, Qt::FlatCap, Qt::MiterJoin));
            }
        }
    }
    painter.restore();
}

Stage::Stage(QQuickItem *parent) : QQuickPaintedItem(parent) {}

void Stage::setBackend(Backend *backend) {
    if (backend == m_backend)
        return;
    if (m_backend)
        m_backend->disconnect(this);
    m_backend = backend;
    if (backend)
        for (auto signal : {&Backend::stageChanged, &Backend::selectionChanged})
            connect(backend, signal, this, [this] {
                update();
                emit painted();
            });
    emit backendChanged();
    update();
}

QRectF Stage::frame() const {
    const double scale = std::min(width() / frameWidth, height() / frameHeight);
    const QSizeF size(frameWidth * scale, frameHeight * scale);
    return QRectF(QPointF((width() - size.width()) / 2, (height() - size.height()) / 2), size);
}

QVariantList Stage::boxes() const {
    QVariantList boxes;
    if (m_backend)
        for (const QString &name : m_backend->selection())
            if (m_backend->world().shown.contains(name))
                boxes << toPixels(frame()).mapRect(m_backend->world().objects.value(name).bounds());
    return boxes;
}

QPointF Stage::toItem(QPointF point) const { return toPixels(frame()).map(point); }

QPointF Stage::toScene(QPointF point) const { return toPixels(frame()).inverted().map(point); }

QString Stage::objectAt(QPointF point) const {
    if (!m_backend)
        return {};
    const World &world = m_backend->world();
    const QPointF at = toScene(point);
    // A few pixels round a thin line or a dot still count as on it.
    const double reach = 6 * frameHeight / std::max(1.0, frame().height());
    for (auto name = world.shown.crbegin(); name != world.shown.crend(); ++name) {
        const Object object = world.objects.value(*name);
        const QRectF box = object.bounds().adjusted(-reach, -reach, reach, reach);
        if (!box.contains(at))
            continue;
        const bool words = object.kind == "Text" || object.kind == "MathTypst";
        if (words)
            return *name;
        for (const Part &part : object.parts) {
            // An outline is as easy to grab by its inside, but what is open
            // or a grid has none.
            const bool open = object.kind == "Line" || object.kind == "Arrow" || object.kind == "plot" || isGrid(object.kind);
            if (!open && part.path.contains(at))
                return *name;
            QPainterPathStroker stroker;
            stroker.setWidth(2 * reach);
            if (stroker.createStroke(part.path).contains(at))
                return *name;
        }
    }
    return {};
}

void Stage::paint(QPainter *painter) {
    if (m_backend)
        paintWorld(*painter, m_backend->world(), frame());
}

void Stage::geometryChange(const QRectF &now, const QRectF &before) {
    QQuickPaintedItem::geometryChange(now, before);
    emit frameChanged();
    emit painted();
    update();
}
