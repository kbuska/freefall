#pragma once

#include <QAbstractListModel>
#include <QList>
#include <QProcess>

/// The models to pick from, as the brain's own commands list them:
/// `freefall models` (OpenRouter's public list, no key sent) and
/// `freefall local-models` (the servers on this computer).
class ModelList : public QAbstractListModel
{
    Q_OBJECT
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString problem READ problem NOTIFY loadingChanged)
    Q_PROPERTY(QString filter READ filter WRITE setFilter NOTIFY filterChanged)
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Role { SpecRole = Qt::UserRole + 1, NameRole, DetailRole };

    struct Model {
        QString spec; ///< what --provider takes
        QString name;
        QString detail;
    };

    explicit ModelList(const QString &program, QObject *parent = nullptr);
    ~ModelList() override;

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    bool loading() const;
    QString problem() const;
    QString filter() const;
    void setFilter(const QString &filter);

    void loadOpenRouter();
    void loadLocal();
    void clear();

    /// Models that take images and call tools, the recommended one first.
    static QList<Model> openRouterModels(const QByteArray &json);
    /// Models on this computer that can (or may) read a screenshot. One that
    /// runs on another host is left out: this list is for staying local.
    static QList<Model> localModels(const QByteArray &json);

    static QString recommendedOpenRouter();

Q_SIGNALS:
    void loadingChanged();
    void filterChanged();
    void countChanged();

private:
    using Parse = QList<Model> (*)(const QByteArray &);
    void load(const QStringList &arguments, Parse parse, const QString &empty);
    void show();

    QString m_program;
    QProcess *m_process = nullptr;
    QList<Model> m_all;
    QList<Model> m_shown;
    QString m_problem;
    QString m_filter;
};
