#pragma once

#include <QFont>
#include <QList>
#include <QPainterPath>
#include <QPen>
#include <QVariantMap>

class QPainter;

/// One drawing of the model (`draw` in clients/README.md) as what is painted:
/// lines first, then the tags with text on them.
struct Drawing {
    struct Line {
        QPainterPath path;
        QColor color;
        qreal width = 0; ///< 0: filled
    };
    struct Tag {
        QRectF rect;
        QString text;
        QColor color; ///< of the background; not valid: text with a halo
        QFont font;
        bool round = false;
    };
    QList<Line> lines;
    QList<Tag> tags;

    /// `event` counts in the pixels of its `frame`; the result in those of an
    /// overlay of `size` over the same screen.
    static Drawing from(const QVariantMap &event, const QSizeF &size, const QFont &font);
    QRectF bounds() const;
    /// `progress` 0 to 1: how much of the lines is drawn already.
    void paint(QPainter *painter, qreal progress = 1) const;
};
