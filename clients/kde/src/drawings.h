#pragma once

#include <QAbstractListModel>
#include <QElapsedTimer>
#include <QList>
#include <QTimer>
#include <QVariantMap>

/// The model's drawings on the screen, oldest first.
class Drawings : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    static constexpr int most = 24; ///< `x-draw` in the protocol, limits

    explicit Drawings(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    /// A `draw` event: a new drawing, `erase` or `clear`. It goes away after
    /// `lifeMs` unless the model asked to keep it; -1: it stays.
    void apply(const QVariantMap &event, int lifeMs);
    /// All of them go away after `ms`, the kept ones too.
    void expire(int ms);
    void clear();

Q_SIGNALS:
    void countChanged();

private:
    struct Row {
        QVariantMap event;
        qint64 end = -1;
    };
    void removeAt(qsizetype row);
    void removeOld();

    QList<Row> m_rows;
    QElapsedTimer m_clock;
    QTimer m_tick;
};
