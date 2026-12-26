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

QString Stage::objectAt(QPointF point, bool picked) const {
    if (!m_backend)
        return {};
    const World &world = m_backend->world();
    const QPointF at = toScene(point);
    // A few pixels round a thin line or a dot still count as on it.
    const double reach = 6 * frameHeight / std::max(1.0, frame().height());
    const QStringList selection = picked ? m_backend->selection() : QStringList();
    // What is really there comes first, then a line close by, then the inside
    // of an empty outline: nothing under one is out of reach.
    QString onLine, close, within, over;
    double covering = 0;
    for (auto name = world.shown.crbegin(); name != world.shown.crend(); ++name) {
        const Object object = world.objects.value(*name);
        const QRectF box = object.bounds();
        // Not drawn yet, so nowhere.
        if (box.isNull() && std::all_of(object.parts.begin(), object.parts.end(), [](const Part &part) { return part.path.isEmpty(); }))
            continue;
        if (!box.adjusted(-reach, -reach, reach, reach).contains(at))
            continue;
        const bool words = object.kind == "Text" || object.kind == "MathTypst";
        const bool open = object.kind == "Line" || object.kind == "Arrow" || object.kind == "plot" || isGrid(object.kind);
        // As good as on something too small to hit.
        bool on = words || std::max(box.width(), box.height()) < 0.6, drawn = false, near = false, inside = false;
        for (const Part &part : object.parts) {
            if (on)
                break;
            const bool contains = !open && part.path.contains(at);
            on = contains && part.fillOpacity > 0;
            inside |= contains;
            QPainterPathStroker stroker;
            stroker.setWidth(2 * reach);
            near |= stroker.createStroke(part.path).contains(at);
            stroker.setWidth(std::max(0.05, part.strokeWidth / 100));
            drawn |= stroker.createStroke(part.path).contains(at);
        }
        // One that is picked is what a drag takes, unless something smaller on
        // top of it is what the hand is on.
        const double size = box.width() * box.height();
        if (selection.contains(*name) && (on || drawn || near || inside))
            return over.isEmpty() || size <= covering ? *name : over;
        if (on && over.isEmpty()) {
            // A dot is easy to miss, and a line across it is long.
            const QRectF line = world.objects.value(onLine).bounds();
            over = onLine.isEmpty() || (!words && size < 0.36 && std::max(line.width(), line.height()) > 2 * std::max(box.width(), box.height())) ? *name : onLine;
            covering = size;
            if (selection.isEmpty())
                return over;
        }
        if (!over.isEmpty())
            continue;
        for (const auto &[hit, first] : {std::pair(drawn, &onLine), std::pair(near, &close), std::pair(inside, &within)})
            if (hit && first->isEmpty())
                *first = *name;
    }
    return !over.isEmpty() ? over : !onLine.isEmpty() ? onLine : !close.isEmpty() ? close : within;
}

QString Stage::nextAt(QPointF point) const {
    if (!m_backend)
        return {};
    const World &world = m_backend->world();
    const QPointF at = toScene(point);
    QStringList here{objectAt(point)};
    for (auto name = world.shown.crbegin(); name != world.shown.crend(); ++name) {
        const Object object = world.objects.value(*name);
        if (here.contains(*name) || isGrid(object.kind) || !object.bounds().contains(at))
            continue;
        const bool words = object.kind == "Text" || object.kind == "MathTypst";
        const bool open = object.kind == "Line" || object.kind == "Arrow" || object.kind == "plot";
        if (words || (!open && std::any_of(object.parts.begin(), object.parts.end(), [&](const Part &part) { return part.path.contains(at); })))
            here << *name;
    }
    return here[(here.indexOf(m_backend->selected()) + 1) % here.size()];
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
