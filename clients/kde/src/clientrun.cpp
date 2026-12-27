#include "clientrun.h"

#include "applog.h"
#include "engine.h"

#include <KLocalizedString>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>
#include <QTimer>

namespace
{
constexpr int protocolVersion = 2; // applink::VERSION
constexpr int runSeconds = 1200; // a slow local model; the user has Stop
constexpr int stopGraceMs = 1500;

/// For the log: errors quote the request, and the log must not hold it.
QString withoutQuotes(QString text)
{
    static const QRegularExpression quoted(QStringLiteral("“[^”]*”?|\"[^\"]*\"?"));
    return text.replace(quoted, QStringLiteral("“…”"));
}
}

ClientRun::ClientRun(QObject *parent)
    : QObject(parent)
{
}

ClientRun::~ClientRun()
{
    if (m_process) {
        m_process->disconnect(this);
        m_process->closeWriteChannel(); // the end of stdin is a stop
        if (!m_process->waitForFinished(500)) {
            m_process->kill();
            m_process->waitForFinished(500);
        }
    }
}

QStringList ClientRun::arguments(const Options &options)
{
    QStringList args{QStringLiteral("app"),
                     QStringLiteral("--brain"),
                     options.brainUrl,
                     QStringLiteral("--mode"),
                     options.act ? QStringLiteral("drive") : QStringLiteral("dry-run"),
                     QStringLiteral("--seconds"),
                     QString::number(runSeconds)};
    if (options.fakeScreen) {
        args << QStringLiteral("--fake");
    } else if (options.draw) {
        args << QStringLiteral("--draw"); // on the real screen only
    }
    if (!options.fakeScreen && options.screen) {
        args << QStringLiteral("--screen") << QStringLiteral("%1,%2").arg(options.screen->x()).arg(options.screen->y());
        if (options.pickScreens) {
            args << QStringLiteral("--pick-screens");
        }
    }
    if (options.maxWidth > 0) {
        args << QStringLiteral("--max-width") << QString::number(options.maxWidth);
    }
    return args;
}

void ClientRun::launch(const Options &options)
{
    Q_ASSERT(!m_process);
    m_stopping = false;
    auto env = Engine::cleanEnvironment();
    env.insert(QStringLiteral("FREEFALL_OWNER_TOKEN"), options.token);
    env.insert(QStringLiteral("FREEFALL_OWNER_BRAIN"), options.brainUrl);
    m_process = new QProcess(this);
    m_process->setProcessEnvironment(env);
    m_process->setProcessChannelMode(QProcess::SeparateChannels);
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        // `ended` lets go of the process while lines are read.
        while (m_process && m_process->canReadLine()) {
            const auto line = QJsonDocument::fromJson(m_process->readLine());
            if (line.isObject()) {
                handle(line.object());
            }
        }
    });
    connect(m_process, &QProcess::errorOccurred, this, [this, program = options.program](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            finish(QStringLiteral("failed"), i18n("Freefall's Linux client is not at %1. Install Freefall again.", program));
        }
    });
    connect(m_process, &QProcess::finished, this, [this] {
        if (m_stopping) {
            finish(QStringLiteral("stopped"), {});
            return;
        }
        const QString why = QString::fromUtf8(m_process->readAllStandardError()).trimmed();
        finish(QStringLiteral("failed"), why.isEmpty() ? i18n("Freefall's Linux client stopped unexpectedly.") : why);
    });
    AppLog::write("request", options.act ? QStringLiteral("start, clicking and typing allowed") : QStringLiteral("start, plan only"));
    m_process->start(options.program, arguments(options));
}

void ClientRun::start(const Options &options, const QString &text, const QByteArray &recording)
{
    launch(options);
    request(text, recording);
}

void ClientRun::prepare(const Options &options, bool early)
{
    launch(options);
    send({{QStringLiteral("type"), QStringLiteral("prepare")}, {QStringLiteral("early"), early}, {QStringLiteral("earlier"), m_earlier}});
}

void ClientRun::sound(const QByteArray &part)
{
    send({{QStringLiteral("type"), QStringLiteral("sound")}, {QStringLiteral("audio"), QString::fromLatin1(part.toBase64())}});
}

void ClientRun::request(const QString &text, const QByteArray &recording)
{
    QJsonObject first{{QStringLiteral("type"), QStringLiteral("request")}};
    if (recording.isEmpty()) {
        first.insert(QStringLiteral("text"), text);
    } else {
        first.insert(QStringLiteral("audio"), QString::fromLatin1(recording.toBase64()));
    }
    if (!m_earlier.isEmpty()) {
        first.insert(QStringLiteral("earlier"), m_earlier);
    }
    send(first);
}

void ClientRun::setEarlier(const QString &earlier)
{
    m_earlier = earlier;
}

void ClientRun::answerConsent(bool accept)
{
    send({{QStringLiteral("type"), QStringLiteral("consent")}, {QStringLiteral("accept"), accept}});
}

void ClientRun::answerConfirm(const QString &id, bool approve, bool allowTyping)
{
    send({{QStringLiteral("type"), QStringLiteral("confirm")},
          {QStringLiteral("id"), id},
          {QStringLiteral("approve"), approve},
          {QStringLiteral("allow_typing"), allowTyping}});
}

void ClientRun::stop()
{
    if (!m_process || m_stopping) {
        return;
    }
    m_stopping = true;
    send({{QStringLiteral("type"), QStringLiteral("stop")}});
    QTimer::singleShot(stopGraceMs, m_process, [process = m_process] {
        process->kill();
    });
}

bool ClientRun::isRunning() const
{
    return m_process != nullptr;
}

void ClientRun::send(const QJsonObject &control)
{
    if (m_process) {
        m_process->write(QJsonDocument(control).toJson(QJsonDocument::Compact) + '\n');
    }
}

void ClientRun::handle(const QJsonObject &event)
{
    const auto text = [&event](const char *key) {
        return event.value(QLatin1String(key)).toString();
    };
    const QString kind = text("event");
    if (kind == QLatin1String("hello")) {
        if (event.value(QLatin1String("version")).toInt() != protocolVersion) {
            m_stopping = true;
            m_process->kill();
            finish(QStringLiteral("failed"), i18n("This window and Freefall's Linux client are from different versions. Quit Freefall and open it again. If that does not help, install it again."));
        }
    } else if (kind == QLatin1String("session")) {
        QStringList recipients;
        const QJsonArray names = event.value(QLatin1String("recipients")).toArray();
        for (const auto &name : names) {
            recipients << name.toString();
        }
        Q_EMIT session(recipients, text("provider"));
    } else if (kind == QLatin1String("state")) {
        AppLog::write("request", QStringLiteral("state ") + text("state"));
        Q_EMIT stateChanged(text("state"));
    } else if (kind == QLatin1String("heard")) {
        const bool live = event.value(QLatin1String("live")).toBool();
        AppLog::write("request", QStringLiteral("heard %1 characters%2").arg(text("text").size()).arg(live ? QStringLiteral(", live") : QString()));
        Q_EMIT heard(text("text"), live);
    } else if (kind == QLatin1String("hearing")) {
        Q_EMIT words(text("text"));
    } else if (kind == QLatin1String("step")) {
        // The verb only: the rest can be what the user wrote.
        const bool ok = event.value(QLatin1String("ok")).toBool();
        AppLog::write("request", QStringLiteral("step %1: %2").arg(text("line").section(u' ', 0, 0), ok ? QStringLiteral("ok") : text("error")));
        Q_EMIT step(text("line"), event.value(QLatin1String("ok")).toBool(), text("error"));
    } else if (kind == QLatin1String("confirm")) {
        Q_EMIT confirmNeeded(text("id"), text("summary"), event.value(QLatin1String("typing")).toBool());
    } else if (kind == QLatin1String("say")) {
        AppLog::write("request", QStringLiteral("answer, %1 characters").arg(text("text").size()));
        Q_EMIT said(text("text"));
    } else if (kind == QLatin1String("note")) {
        AppLog::write("request", QStringLiteral("note: ") + withoutQuotes(text("text")));
        Q_EMIT note(text("text"));
    } else if (kind == QLatin1String("error")) {
        AppLog::write("request", QStringLiteral("error: ") + withoutQuotes(text("message")));
        Q_EMIT errorReported(text("message"));
    } else if (kind == QLatin1String("draw")) {
        AppLog::write("request", QStringLiteral("drawing"));
        Q_EMIT drawn(event.toVariantMap());
    } else if (kind == QLatin1String("screen")) {
        const QJsonArray origin = event.value(QLatin1String("origin")).toArray();
        const QPoint corner = QPointF(origin.at(0).toDouble(), origin.at(1).toDouble()).toPoint();
        AppLog::write("request", QStringLiteral("looks at the monitor at %1,%2").arg(corner.x()).arg(corner.y()));
        Q_EMIT looksAt(corner);
    } else if (kind == QLatin1String("summary")) {
        Q_EMIT summarized(text("text"));
    } else if (kind == QLatin1String("ended")) {
        finish(text("outcome"), text("message"));
    }
}

void ClientRun::finish(const QString &outcome, const QString &message)
{
    if (!m_process) {
        return;
    }
    QProcess *old = m_process;
    m_process = nullptr;
    old->disconnect(this);
    if (old->state() == QProcess::NotRunning) {
        old->deleteLater();
    } else {
        connect(old, &QProcess::finished, old, &QObject::deleteLater);
        old->closeWriteChannel();
        QTimer::singleShot(stopGraceMs, old, &QProcess::kill);
    }
    AppLog::write("request", QStringLiteral("ended: %1 %2").arg(outcome, withoutQuotes(message)).trimmed());
    Q_EMIT ended(outcome, message);
}
