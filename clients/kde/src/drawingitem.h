#pragma once

#include "drawing.h"

#include <QQuickPaintedItem>

/// One drawing on the overlay. It takes only the space it paints.
class DrawingItem : public QQuickPaintedItem
{
    Q_OBJECT
    Q_PROPERTY(QVariantMap drawing READ drawing WRITE setDrawing NOTIFY changed)
    /// The overlay's size.
    Q_PROPERTY(QSizeF area READ area WRITE setArea NOTIFY changed)
    Q_PROPERTY(qreal progress READ progress WRITE setProgress NOTIFY progressChanged)

public:
    explicit DrawingItem(QQuickItem *parent = nullptr);

    QVariantMap drawing() const;
    void setDrawing(const QVariantMap &drawing);
    QSizeF area() const;
    void setArea(const QSizeF &area);
    qreal progress() const;
    void setProgress(qreal progress);
    void paint(QPainter *painter) override;

Q_SIGNALS:
    void changed();
    void progressChanged();

private:
    void layOut();

    QVariantMap m_event;
    QSizeF m_area;
    qreal m_progress = 1;
    Drawing m_drawing;
};
