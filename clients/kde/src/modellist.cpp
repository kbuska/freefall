#include "modellist.h"

#include "engine.h"

#include <KLocalizedString>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>

#include <algorithm>

namespace
{
constexpr double modelShare = 0.85; // of the graphics card's memory
}

ModelList::ModelList(const QString &program, QObject *parent)
    : QAbstractListModel(parent)
    , m_program(program)
{
}

ModelList::~ModelList()
{
    clear();
}

QString ModelList::recommendedOpenRouter()
{
    // The best OpenRouter model of the public benchmark (model_picks.json).
    return QStringLiteral("openrouter:anthropic/claude-haiku-5.5");
}

int ModelList::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_shown.size());
}

QVariant ModelList::data(const QModelIndex &index, int role) const
{
    if (!checkIndex(index, CheckIndexOption::IndexIsValid)) {
        return {};
    }
    const Model &model = m_shown.at(index.row());
    switch (role) {
    case SpecRole:
        return model.spec;
    case Qt::DisplayRole:
    case NameRole:
        return model.name;
    case DetailRole:
        return model.detail;
    }
    return {};
}

QHash<int, QByteArray> ModelList::roleNames() const
{
    return {{SpecRole, "spec"}, {NameRole, "name"}, {DetailRole, "detail"}};
}

bool ModelList::loading() const
{
    return m_process != nullptr;
}

QString ModelList::problem() const
{
    return m_problem;
}

QString ModelList::filter() const
{
    return m_filter;
}

void ModelList::setFilter(const QString &filter)
{
    if (filter != m_filter) {
        m_filter = filter;
        Q_EMIT filterChanged();
        show();
    }
}

void ModelList::loadOpenRouter()
{
    load({QStringLiteral("models"),
          QStringLiteral("--provider"),
          QStringLiteral("openrouter"),
          QStringLiteral("--vision"),
          QStringLiteral("--tools"),
          QStringLiteral("--json")},
         &ModelList::openRouterModels,
         i18n("OpenRouter listed no model Freefall can use."));
}

void ModelList::loadLocal()
{
    load({QStringLiteral("local-models"), QStringLiteral("--json")},
         &ModelList::localModels,
         i18n("No local model that can read a screenshot was found. Choose Download above to set up Holo, or start Ollama, LM Studio or vLLM with a model of your own."));
}

void ModelList::load(const QStringList &arguments, Parse parse, const QString &empty)
{
    clear();
    m_process = new QProcess(this);
    m_process->setProcessEnvironment(Engine::cleanEnvironment());
    const auto done = [this, parse, empty](bool ok) {
        QProcess *process = m_process;
        m_process = nullptr;
        process->disconnect(this);
        process->deleteLater();
        if (ok) {
            m_all = parse(process->readAllStandardOutput());
            m_problem = m_all.isEmpty() ? empty : QString();
        } else {
            const QString why = QString::fromUtf8(process->readAllStandardError()).trimmed();
            m_problem = i18n("The list of models could not be read. %1", why.section(u'\n', -1));
        }
        show();
        Q_EMIT loadingChanged();
    };
    connect(m_process, &QProcess::finished, this, [done](int code, QProcess::ExitStatus status) {
        done(code == 0 && status == QProcess::NormalExit);
    });
    connect(m_process, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            done(false);
        }
    });
    m_process->start(m_program, arguments);
    Q_EMIT loadingChanged();
}

void ModelList::clear()
{
    if (m_process) {
        m_process->disconnect(this);
        m_process->kill();
        m_process->waitForFinished(500);
        m_process->deleteLater();
        m_process = nullptr;
    }
    m_all.clear();
    m_problem.clear();
    show();
    Q_EMIT loadingChanged();
}

void ModelList::show()
{
    beginResetModel();
    m_shown.clear();
    std::copy_if(m_all.cbegin(), m_all.cend(), std::back_inserter(m_shown), [this](const Model &model) {
        return m_filter.isEmpty() || model.name.contains(m_filter, Qt::CaseInsensitive) || model.spec.contains(m_filter, Qt::CaseInsensitive);
    });
    endResetModel();
    Q_EMIT countChanged();
}

QList<ModelList::Model> ModelList::openRouterModels(const QByteArray &json)
{
    QList<Model> out;
    const QJsonArray rows = QJsonDocument::fromJson(json).object().value(QLatin1String("models")).toArray();
    for (const auto &row : rows) {
        const QJsonObject model = row.toObject();
        const QString id = model.value(QLatin1String("id")).toString();
        if (id.isEmpty() || id.endsWith(QLatin1String(":batch"))) {
            continue; // a batch model answers later, not while the user waits
        }
        const QString spec = QLatin1String("openrouter:") + id;
        const QString name = model.value(QLatin1String("name")).toString();
        const bool recommended = spec == recommendedOpenRouter();
        out.append({spec, name.isEmpty() ? id : name, recommended ? i18n("%1 · recommended", id) : id});
    }
    std::stable_partition(out.begin(), out.end(), [](const Model &model) {
        return model.spec == recommendedOpenRouter();
    });
    return out;
}

QList<ModelList::Model> ModelList::localModels(const QByteArray &json)
{
    QList<Model> out;
    const QJsonObject all = QJsonDocument::fromJson(json).object();
    const QJsonArray servers = all.value(QLatin1String("servers")).toArray();
    const double card = all.value(QLatin1String("graphics_memory")).toDouble();
    QList<Model> tooBig;
    const QHash<QString, QString> names{{QStringLiteral("ollama"), QStringLiteral("Ollama")},
                                        {QStringLiteral("lmstudio"), QStringLiteral("LM Studio")},
                                        {QStringLiteral("vllm"), QStringLiteral("vLLM")}};
    for (const auto &entry : servers) {
        const QJsonObject server = entry.toObject();
        const QString vendor = server.value(QLatin1String("vendor")).toString();
        const QJsonArray rows = server.value(QLatin1String("models")).toArray();
        for (const auto &row : rows) {
            const QJsonObject model = row.toObject();
            const QJsonValue vision = model.value(QLatin1String("vision"));
            const QString spec = model.value(QLatin1String("spec")).toString();
            if (spec.isEmpty() || model.value(QLatin1String("remote")).toBool() || (vision.isBool() && !vision.toBool())) {
                continue;
            }
            QStringList detail{names.value(vendor, vendor)};
            const double size = model.value(QLatin1String("size")).toDouble();
            if (size > 0) {
                detail << QLocale().formattedDataSize(qint64(size), 1, QLocale::DataSizeSIFormat);
            }
            if (!vision.isBool()) {
                detail << i18n("may not read screenshots");
            }
            // The screenshot and the text it works on need room too.
            const bool fits = card <= 0 || size <= card * modelShare;
            if (!fits) {
                detail << i18nc("%1 is a size such as 8 GB", "too big for your graphics card (%1), so very slow", QLocale().formattedDataSize(qint64(card), 0, QLocale::DataSizeTraditionalFormat));
            }
            (fits ? out : tooBig).append({spec, model.value(QLatin1String("id")).toString(), detail.join(QStringLiteral(" · "))});
        }
    }
    return out + tooBig;
}
