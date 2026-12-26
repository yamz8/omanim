#pragma once

#include <QQuickPaintedItem>

#include "backend.h"

// Paints a scene's objects in Manim's units, for the canvas and for a still.
void paintWorld(QPainter &painter, const World &world, const QRectF &frame);

// The canvas: the frame as large as fits, and where things are in it.
class Stage : public QQuickPaintedItem {
    Q_OBJECT
    Q_PROPERTY(Backend *source READ backend WRITE setBackend NOTIFY backendChanged)
    Q_PROPERTY(QRectF frame READ frame NOTIFY frameChanged)
    // The boxes of the selected objects, in this item's pixels.
    Q_PROPERTY(QVariantList boxes READ boxes NOTIFY painted)

public:
    explicit Stage(QQuickItem *parent = nullptr);

    Backend *backend() const { return m_backend; }
    void setBackend(Backend *backend);
    QRectF frame() const;
    QVariantList boxes() const;

    Q_INVOKABLE QPointF toScene(QPointF point) const;
    Q_INVOKABLE QPointF toItem(QPointF point) const;
    // The topmost object here, or nothing. With `picked`, one that is picked
    // comes before the lines and empty outlines over it.
    Q_INVOKABLE QString objectAt(QPointF point, bool picked = false) const;

    // What another click there picks: the next one under what is picked.
    Q_INVOKABLE QString nextAt(QPointF point) const;

    void paint(QPainter *painter) override;

signals:
    void backendChanged();
    void frameChanged();
    void painted();

protected:
    void geometryChange(const QRectF &now, const QRectF &before) override;

private:
    Backend *m_backend = nullptr;
};
