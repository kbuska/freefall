#include "drawings.h"

#include <QRectF>

using namespace Qt::StringLiterals;

namespace
{
/// Where a drawing is, in the pixels of its frame.
QPointF placeOf(const QVariantMap &event)
{
    if (event.contains(u"pts"_s)) {
        const QVariantList first = event.value(u"pts"_s).toList().value(0).toList();
        return {first.value(0).toReal(), first.value(1).toReal()};
    }
    if (event.contains(u"x2"_s)) { // what an arrow points at
        return {event.value(u"x2"_s).toReal(), event.value(u"y2"_s).toReal()};
    }
    const QPointF at(event.value(u"x"_s).toReal(), event.value(u"y"_s).toReal());
    return at + QPointF(event.value(u"w"_s).toReal(), event.value(u"h"_s).toReal()) / 2;
}
}

Drawings::Drawings(QObject *parent)
    : QAbstractListModel(parent)
{
    m_clock.start();
    m_tick.setInterval(100);
    connect(&m_tick, &QTimer::timeout, this, &Drawings::removeOld);
}

int Drawings::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

QVariant Drawings::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid) || role != Qt::UserRole) {
        return {};
    }
    return m_rows[index.row()].event;
}

QHash<int, QByteArray> Drawings::roleNames() const
{
    return {{Qt::UserRole, "drawing"}};
}

void Drawings::apply(const QVariantMap &event, int lifeMs)
{
    const QString shape = event.value(u"shape"_s).toString();
    if (shape == u"clear") {
        clear();
        return;
    }
    const QString id = event.value(u"id"_s).toString();
    const QRectF area(event.value(u"x"_s).toReal(), event.value(u"y"_s).toReal(), event.value(u"w"_s).toReal(), event.value(u"h"_s).toReal());
    const bool erase = shape == u"erase";
    for (qsizetype i = m_rows.size() - 1; i >= 0; --i) {
        const bool same = !id.isEmpty() && m_rows[i].event.value(u"id"_s).toString() == id;
        if (same || (erase && id.isEmpty() && area.contains(placeOf(m_rows[i].event)))) {
            removeAt(i);
        }
    }
    if (erase) {
        return;
    }
    if (m_rows.size() >= most) {
        qsizetype oldest = 0;
        while (oldest + 1 < m_rows.size() && m_rows[oldest].event.value(u"keep"_s).toBool()) {
            ++oldest;
        }
        removeAt(oldest);
    }
    const int row = int(m_rows.size());
    beginInsertRows({}, row, row);
    m_rows.append({event, lifeMs < 0 || event.value(u"keep"_s).toBool() ? -1 : m_clock.elapsed() + lifeMs});
    endInsertRows();
    m_tick.start();
    Q_EMIT countChanged();
}

void Drawings::expire(int ms)
{
    for (Row &row : m_rows) {
        row.end = m_clock.elapsed() + ms;
    }
}

void Drawings::clear()
{
    if (m_rows.isEmpty()) {
        return;
    }
    beginResetModel();
    m_rows.clear();
    endResetModel();
    m_tick.stop();
    Q_EMIT countChanged();
}

void Drawings::removeAt(qsizetype row)
{
    beginRemoveRows({}, int(row), int(row));
    m_rows.removeAt(row);
    endRemoveRows();
    Q_EMIT countChanged();
}

void Drawings::removeOld()
{
    const qint64 now = m_clock.elapsed();
    for (qsizetype i = m_rows.size() - 1; i >= 0; --i) {
        if (m_rows[i].end >= 0 && m_rows[i].end <= now) {
            removeAt(i);
        }
    }
    if (m_rows.isEmpty()) {
        m_tick.stop();
    }
}
