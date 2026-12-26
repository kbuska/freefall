#include "drawing.h"

#include <QFontMetricsF>
#include <QHash>
#include <QPainter>

#include <algorithm>
#include <cmath>

using namespace Qt::StringLiterals;

namespace
{
constexpr qreal padding = 8;
constexpr qreal gap = 8; // between a shape and its tag
constexpr qreal cardWidth = 340;
constexpr qreal badge = 30;
constexpr qreal halo = 3;

QColor colorOf(const QString &name)
{
    static const QHash<QString, QColor> names{
        {u"red"_s, 0xe5383b},   {u"orange"_s, 0xff7a1a}, {u"yellow"_s, 0xf4c20d}, {u"green"_s, 0x2fa84f}, {u"mint"_s, 0x35c9a5},
        {u"teal"_s, 0x1f9aa8},  {u"cyan"_s, 0x25b8e6},   {u"blue"_s, 0x2f7df6},   {u"indigo"_s, 0x5856d6}, {u"purple"_s, 0xa04fd8},
        {u"pink"_s, 0xf0457a},  {u"brown"_s, 0x9a6b42},  {u"gray"_s, 0x8a8f98},   {u"white"_s, 0xffffff}, {u"black"_s, 0x111111},
    };
    if (name.startsWith(u'#')) {
        const QColor rgb(name.first(std::min<qsizetype>(7, name.size())));
        if (rgb.isValid()) {
            QColor color = rgb;
            if (name.size() == 9) { // #RRGGBBAA, which Qt reads as #AARRGGBB
                color.setAlpha(name.last(2).toInt(nullptr, 16));
            }
            return color;
        }
    }
    return names.value(name, names.value(u"orange"_s));
}

QPainterPath arrowHead(const QPointF &tip, const QPointF &from, qreal length)
{
    const qreal angle = std::atan2(tip.y() - from.y(), tip.x() - from.x());
    const auto corner = [&](qreal turn) {
        return tip - QPointF(std::cos(angle + turn), std::sin(angle + turn)) * length;
    };
    QPainterPath head(corner(0.45));
    head.lineTo(tip);
    head.lineTo(corner(-0.45));
    return head;
}

/// Through every point, without corners.
QPainterPath smooth(const QList<QPointF> &points)
{
    QPainterPath path(points.first());
    for (qsizetype i = 0; i + 1 < points.size(); ++i) {
        const QPointF before = points[std::max<qsizetype>(0, i - 1)];
        const QPointF after = points[std::min(points.size() - 1, i + 2)];
        path.cubicTo(points[i] + (points[i + 1] - before) / 6, points[i + 1] - (after - points[i]) / 6, points[i + 1]);
    }
    return path;
}

QSizeF textSize(const QString &text, const QFont &font, qreal most)
{
    const QRectF rect = QFontMetricsF(font).boundingRect(QRectF(0, 0, most, 1e5), Qt::TextWordWrap, text);
    return {std::ceil(rect.width()) + padding * 2, std::ceil(rect.height()) + padding};
}

/// On the screen, whatever the shape it belongs to is next to.
QRectF inside(QRectF rect, const QSizeF &size)
{
    rect.moveLeft(std::clamp(rect.x(), 0.0, std::max(0.0, size.width() - rect.width())));
    rect.moveTop(std::clamp(rect.y(), 0.0, std::max(0.0, size.height() - rect.height())));
    return rect;
}

QColor textOn(const QColor &background)
{
    return qGray(background.rgb()) > 160 ? QColor(0x111111) : QColor(Qt::white);
}
}

Drawing Drawing::from(const QVariantMap &event, const QSizeF &size, const QFont &font)
{
    const QVariantList frame = event.value(u"frame"_s).toList();
    if (frame.size() != 2 || frame[0].toReal() <= 0 || frame[1].toReal() <= 0) {
        return {};
    }
    const qreal sx = size.width() / frame[0].toReal();
    const qreal sy = size.height() / frame[1].toReal();
    const auto number = [&event](const char *key) {
        return event.value(QLatin1String(key)).toReal();
    };
    const auto point = [&](const char *x, const char *y) {
        return QPointF(number(x) * sx, number(y) * sy);
    };

    Drawing d;
    const QString shape = event.value(u"shape"_s).toString();
    QColor color = colorOf(event.value(u"color"_s).toString());
    const qreal width = event.contains(u"width"_s) ? number("width") : 4;
    QFont bold = font;
    bold.setBold(true);
    const QString label = event.value(u"label"_s).toString();
    const auto tag = [&](const QPointF &at, const QString &text, Qt::Alignment side) {
        const QSizeF need = textSize(text, bold, cardWidth);
        QRectF rect(at, need);
        if (side & Qt::AlignHCenter) {
            rect.moveLeft(at.x() - need.width() / 2);
        }
        if (side & Qt::AlignVCenter) {
            rect.moveTop(at.y() - need.height() / 2);
        } else if (side & Qt::AlignBottom) {
            rect.moveBottom(at.y());
        }
        d.tags.append({inside(rect, size), text, color, bold, false});
    };
    // Above a shape, or below it at the top of the screen.
    const auto name = [&](const QRectF &around) {
        if (label.isEmpty()) {
            return;
        }
        const bool room = around.top() >= textSize(label, bold, cardWidth).height() + gap;
        tag(room ? around.topLeft() - QPointF(0, gap) : around.bottomLeft() + QPointF(0, gap), label, room ? Qt::AlignBottom : Qt::AlignTop);
    };

    if (shape == u"box" || shape == u"highlight") {
        const QRectF rect(point("x", "y"), QSizeF(number("w") * sx, number("h") * sy));
        QPainterPath path;
        path.addRoundedRect(rect, 6, 6);
        d.lines.append({path, color, width});
        name(rect);
    } else if (shape == u"ellipse" || shape == u"circle") {
        const bool circle = shape == u"circle";
        const QPointF radius = circle ? QPointF(number("r") * sx, number("r") * sy) : QPointF(number("w") * sx, number("h") * sy) / 2;
        const QPointF centre = circle ? point("x", "y") : point("x", "y") + radius;
        QPainterPath path;
        path.addEllipse(centre, radius.x(), radius.y());
        d.lines.append({path, color, width});
        name(path.boundingRect());
    } else if (shape == u"line" || shape == u"arrow") {
        const QPointF from = point("x1", "y1");
        const QPointF to = point("x2", "y2");
        const QPointF along = to - from;
        const bool straight = shape == u"line" || event.value(u"straight"_s).toBool();
        const QPointF bend = straight ? QPointF() : QPointF(along.y(), -along.x()) * 0.18;
        const QPointF middle = (from + to) / 2 + bend;
        QPainterPath path(from);
        path.quadTo(middle, to);
        d.lines.append({path, color, width});
        if (shape == u"arrow") {
            d.lines.append({arrowHead(to, middle, 12 + width * 2), color, width});
            if (!label.isEmpty()) { // at the tail, on the side away from the tip
                tag(from + QPointF(0, along.y() > 0 ? -gap : gap), label, Qt::AlignHCenter | (along.y() > 0 ? Qt::AlignBottom : Qt::AlignTop));
            }
        }
    } else if (shape == u"stroke" || shape == u"pen" || shape == u"marker") {
        QList<QPointF> points;
        if (shape == u"stroke") {
            const QVariantList all = event.value(u"pts"_s).toList();
            for (const QVariant &one : all) {
                const QVariantList at = one.toList();
                points.append(QPointF(at.value(0).toReal() * sx, at.value(1).toReal() * sy));
            }
        } else {
            points.append(point("x", "y"));
            const QVariantList moves = event.value(u"moves"_s).toList();
            for (const QVariant &one : moves) {
                const QVariantList by = one.toList();
                points.append(points.last() + QPointF(by.value(0).toReal() * sx, by.value(1).toReal() * sy));
            }
        }
        if (points.size() < 2) {
            return {};
        }
        const bool marker = shape == u"marker";
        if (marker) {
            color.setAlphaF(color.alphaF() * 0.45F);
        }
        d.lines.append({smooth(points), color, event.contains(u"width"_s) ? width : marker ? 18.0 : 4.0});
    } else if (shape == u"step") {
        const QPointF at = point("x", "y");
        const QRectF circle = inside(QRectF(at - QPointF(badge, badge) / 2, QSizeF(badge, badge)), size);
        if (!label.isEmpty()) {
            tag(QPointF(circle.right() + gap / 2, circle.center().y()), label, Qt::AlignVCenter);
        }
        d.tags.append({circle, event.value(u"n"_s).toString(), color, bold, true});
    } else if (shape == u"point") {
        const QPointF tip = point("x", "y");
        const QPointF tail = tip + QPointF(tip.x() > size.width() / 2 ? -56 : 56, tip.y() > size.height() / 2 ? -56 : 56);
        QPainterPath path(tail);
        path.lineTo(tip);
        d.lines.append({path, color, 6});
        d.lines.append({arrowHead(tip, tail, 24), color, 6});
        if (!label.isEmpty()) {
            tag(tail, label, Qt::AlignHCenter | (tail.y() < tip.y() ? Qt::AlignBottom : Qt::AlignTop));
        }
    } else if (shape == u"label") {
        tag(point("x", "y"), event.value(u"text"_s).toString(), Qt::AlignVCenter);
    } else if (shape == u"card" || shape == u"text") {
        const QString text = event.value(u"text"_s).toString();
        const bool card = shape == u"card";
        const QFont &used = card ? font : bold;
        d.tags.append({inside(QRectF(point("x", "y"), textSize(text, used, cardWidth)), size), text, card ? QColor(0x23262b) : QColor(), used, false});
        if (!card) {
            d.lines.append({{}, color, 0}); // the colour of the text
        }
    }
    return d;
}

QRectF Drawing::bounds() const
{
    QRectF all;
    for (const Line &line : lines) {
        if (!line.path.isEmpty()) {
            const qreal room = line.width / 2 + halo + 1;
            all |= line.path.boundingRect().adjusted(-room, -room, room, room);
        }
    }
    for (const Tag &tag : tags) {
        all |= tag.rect.adjusted(-halo, -halo, halo, halo);
    }
    return all.toAlignedRect();
}

void Drawing::paint(QPainter *painter, qreal progress) const
{
    painter->setRenderHint(QPainter::Antialiasing);
    painter->setBrush(Qt::NoBrush);
    for (const Line &line : lines) {
        if (line.path.isEmpty()) {
            continue;
        }
        QPainterPath path = line.path;
        if (progress < 1) {
            constexpr int pieces = 60;
            path = QPainterPath(line.path.pointAtPercent(0));
            for (int i = 1; i <= pieces; ++i) {
                path.lineTo(line.path.pointAtPercent(progress * i / pieces));
            }
        }
        // A dark edge, so it shows on a window of its own colour.
        QPen pen(QColor(0, 0, 0, line.color.alpha() / 4), line.width + halo, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
        painter->setPen(pen);
        painter->drawPath(path);
        pen.setColor(line.color);
        pen.setWidthF(line.width);
        painter->setPen(pen);
        painter->drawPath(path);
    }
    for (const Tag &tag : tags) {
        painter->setFont(tag.font);
        const QRectF inner = tag.rect.adjusted(padding, padding / 2, -padding, -padding / 2);
        if (!tag.color.isValid()) {
            painter->setPen(QColor(0, 0, 0, 200));
            for (const QPointF by : {QPointF(1, 1), QPointF(-1, 1), QPointF(1, -1), QPointF(-1, -1)}) {
                painter->drawText(inner.translated(by), Qt::TextWordWrap, tag.text);
            }
            painter->setPen(lines.isEmpty() ? QColor(Qt::white) : lines.first().color);
            painter->drawText(inner, Qt::TextWordWrap, tag.text);
            continue;
        }
        painter->setPen(QPen(QColor(0, 0, 0, 70), 1));
        painter->setBrush(tag.color);
        const qreal radius = tag.round ? tag.rect.height() / 2 : 6;
        painter->drawRoundedRect(tag.rect, radius, radius);
        painter->setPen(textOn(tag.color));
        painter->drawText(tag.round ? tag.rect : inner, tag.round ? int(Qt::AlignCenter) : int(Qt::TextWordWrap), tag.text);
    }
}
