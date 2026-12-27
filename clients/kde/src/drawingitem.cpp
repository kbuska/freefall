#include "drawingitem.h"

#include <QGuiApplication>
#include <QPainter>

DrawingItem::DrawingItem(QQuickItem *parent)
    : QQuickPaintedItem(parent)
{
}

QVariantMap DrawingItem::drawing() const
{
    return m_event;
}

void DrawingItem::setDrawing(const QVariantMap &drawing)
{
    m_event = drawing;
    layOut();
}

QSizeF DrawingItem::area() const
{
    return m_area;
}

void DrawingItem::setArea(const QSizeF &area)
{
    m_area = area;
    layOut();
}

qreal DrawingItem::progress() const
{
    return m_progress;
}

void DrawingItem::setProgress(qreal progress)
{
    m_progress = progress;
    update();
    Q_EMIT progressChanged();
}

void DrawingItem::layOut()
{
    if (m_area.isEmpty() || m_event.isEmpty()) {
        return;
    }
    m_drawing = Drawing::from(m_event, m_area, QGuiApplication::font());
    const QRectF bounds = m_drawing.bounds();
    setPosition(bounds.topLeft());
    setSize(bounds.size());
    update();
    Q_EMIT changed();
}

void DrawingItem::paint(QPainter *painter)
{
    painter->translate(-position());
    m_drawing.paint(painter, m_progress);
}
