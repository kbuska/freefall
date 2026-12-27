#pragma once

#include <QAbstractListModel>
#include <QList>

/// What the window shows for the requests of this session, oldest first.
/// It lives in memory only: steps can hold typed text, which is never logged.
class Messages : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Kind { Request, Step, FailedStep, Reply, Note, Error };
    Q_ENUM(Kind)
    enum Role { KindRole = Qt::UserRole + 1, TextRole, DetailRole };

    using QAbstractListModel::QAbstractListModel;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void add(Kind kind, const QString &text, const QString &detail = {});
    Q_INVOKABLE void clear();

Q_SIGNALS:
    void countChanged();

private:
    struct Row {
        Kind kind;
        QString text;
        QString detail;
    };
    QList<Row> m_rows;
};
