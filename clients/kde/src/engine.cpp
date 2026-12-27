#include "engine.h"

#include "applog.h"

#include <KLocalizedString>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QTcpServer>
#include <QTcpSocket>

namespace
{
constexpr int pollMs = 100;
constexpr int maxPolls = 300; // 30 s: a first start compiles Python files

QString freshToken()
{
    quint32 words[8];
    QRandomGenerator::system()->fillRange(words);
    return QString::fromLatin1(QByteArray(reinterpret_cast<const char *>(words), sizeof(words)).toHex());
}

/// A port nothing listens on, from the brain's usual one up. Not one the
/// system picks: those are the ports it gives to outgoing connections, and
/// check() connecting to its own port would look like a brain that is up.
quint16 freePort()
{
    for (quint16 port = 8765; port < 8865; ++port) {
        QTcpServer probe;
        if (probe.listen(QHostAddress::LocalHost, port)) {
            return port;
        }
    }
    return 0;
}
}

Engine::Engine(const QString &program, QObject *parent)
    : QObject(parent)
    , m_program(program)
{
    m_poll.setInterval(pollMs);
    connect(&m_poll, &QTimer::timeout, this, &Engine::check);
}

Engine::~Engine()
{
    stop();
}

QString Engine::url() const
{
    return QStringLiteral("ws://127.0.0.1:%1/v1/session").arg(m_port);
}

QString Engine::token() const
{
    return m_token;
}

bool Engine::loadsModel() const
{
    return m_loadsModel;
}

QProcessEnvironment Engine::cleanEnvironment()
{
    auto env = QProcessEnvironment::systemEnvironment();
    const QStringList names = env.keys();
    for (const QString &name : names) {
        // Another brain's token, and every key: the shell's keys must not
        // send the screen to a company this window does not name.
        if (name.endsWith(QLatin1String("_API_KEY")) || name.startsWith(QLatin1String("FREEFALL_OWNER_"))) {
            env.remove(name);
        }
    }
    return env;
}

QProcessEnvironment Engine::environment(const Choice &choice, const QString &token)
{
    auto env = cleanEnvironment();
    env.insert(QStringLiteral("FREEFALL_OWNER_TOKEN"), token);
    env.insert(QStringLiteral("FREEFALL_EXIT_WITH_APP"), QStringLiteral("1"));
    env.insert(QStringLiteral("PYTHONUNBUFFERED"), QStringLiteral("1"));
    // A recording comes whole, so there is no pause to start early in.
    env.insert(QStringLiteral("FREEFALL_STT_EARLY"), QStringLiteral("off"));
    // Connect to the model, or load a local one, while the user still talks.
    env.insert(QStringLiteral("FREEFALL_WARM_MODEL"), QStringLiteral("1"));
    const bool hasKey = !choice.keyName.isEmpty() && !choice.key.isEmpty();
    // Names only: tells the brain an app started it and where its keys are from.
    env.insert(QStringLiteral("FREEFALL_APP_KEYS"), hasKey ? choice.keyName : QString());
    if (hasKey) {
        env.insert(choice.keyName, choice.key);
    }
    return env;
}

void Engine::ensure(const Choice &choice)
{
    if (m_process && m_choice == choice) {
        if (m_ready) {
            Q_EMIT ready();
        }
        return; // starting: ready() or failed() follows
    }
    stop();
    m_choice = choice;
    start();
}

void Engine::start()
{
    if (!QFileInfo(m_program).isExecutable()) {
        fail(i18n("Freefall's engine is not at %1. Run “make kde” in the Freefall folder.", m_program));
        return;
    }
    m_port = freePort();
    if (m_port == 0) {
        fail(i18n("There is no free port on this computer for Freefall's engine."));
        return;
    }
    m_token = freshToken();
    m_lastError.clear();
    m_polls = 0;
    m_listening = false;
    m_process = new QProcess(this);
    m_process->setProcessEnvironment(environment(m_choice, m_token));
    m_process->setProcessChannelMode(QProcess::MergedChannels);
    connect(m_process, &QProcess::readyRead, this, [this] {
        // The brain hides typed values in what it prints (scrub_console).
        while (m_process->canReadLine()) {
            const QString line = QString::fromUtf8(m_process->readLine()).trimmed();
            if (!line.isEmpty()) {
                AppLog::write("engine", line);
            }
            constexpr QLatin1String model("model state: "); // providers/ollama_load.py
            if (line.startsWith(model)) {
                modelState(line.mid(model.size()).toUtf8());
            } else if (line.startsWith(QLatin1String("brain listening"))) {
                m_listening = true;
            } else if (line.startsWith(QLatin1String("error:"))) {
                m_lastError = line.mid(6).trimmed();
            }
        }
    });
    connect(m_process, &QProcess::finished, this, [this](int code) {
        AppLog::write("engine", QStringLiteral("ended by itself, code %1").arg(code));
        const bool starting = !m_ready;
        m_process->deleteLater();
        m_process = nullptr;
        m_ready = false;
        m_loadsModel = false;
        m_poll.stop();
        if (starting) {
            fail(m_lastError.isEmpty() ? i18n("Freefall's engine stopped while it was starting.") : m_lastError);
        }
    });
    AppLog::write("engine", QStringLiteral("start: model %1, speech %2, language %3").arg(m_choice.spec, m_choice.speech, m_choice.language));
    m_process->start(m_program,
                     {QStringLiteral("serve"),
                      QStringLiteral("--host"),
                      QStringLiteral("127.0.0.1"),
                      QStringLiteral("--port"),
                      QString::number(m_port),
                      QStringLiteral("--provider"),
                      m_choice.spec,
                      QStringLiteral("--stt"),
                      m_choice.speech,
                      QStringLiteral("--stt-language"),
                      m_choice.language,
                      QStringLiteral("--only-named-hosted")});
    m_poll.start();
}

void Engine::check()
{
    QTcpSocket socket;
    if (m_listening) {
        socket.connectToHost(QHostAddress::LocalHost, m_port);
    }
    if (m_listening && socket.waitForConnected(50)) {
        m_poll.stop();
        m_ready = true;
        Q_EMIT ready();
        return;
    }
    if (++m_polls >= maxPolls) {
        stop();
        fail(i18n("Freefall's engine did not start in time."));
    }
}

void Engine::stop()
{
    m_poll.stop();
    m_ready = false;
    m_loadsModel = false;
    if (!m_process) {
        return;
    }
    QProcess *old = m_process;
    m_process = nullptr;
    old->disconnect(this);
    old->closeWriteChannel(); // FREEFALL_EXIT_WITH_APP: the brain ends itself
    if (!old->waitForFinished(1500)) {
        old->kill();
        old->waitForFinished(500);
    }
    old->deleteLater();
}

void Engine::modelState(const QByteArray &json)
{
    const QJsonObject state = QJsonDocument::fromJson(json).object();
    m_loadsModel = state.value(QLatin1String("state")).toString() == QLatin1String("loading");
    if (m_loadsModel) {
        Q_EMIT modelLoading();
    } else {
        Q_EMIT modelLoaded(state.value(QLatin1String("on_card")).toDouble(1));
    }
}

void Engine::fail(const QString &why)
{
    AppLog::write("engine", QStringLiteral("failed: ") + why);
    Q_EMIT failed(why);
}
