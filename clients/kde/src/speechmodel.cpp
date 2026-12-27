#include "speechmodel.h"

#include "applog.h"
#include "engine.h"

#include <KLocalizedString>

namespace
{
const QString statusAction = QStringLiteral("status");
const QString installAction = QStringLiteral("install");
const QString removeAction = QStringLiteral("remove");
}

SpeechModel::SpeechModel(const QString &program, const QString &command, QObject *parent)
    : QObject(parent)
    , m_program(program)
    , m_command(command)
{
}

SpeechModel::~SpeechModel()
{
    end();
}

QString SpeechModel::spec() const
{
    return m_spec;
}

void SpeechModel::setSpec(const QString &spec)
{
    if (spec == m_spec) {
        return;
    }
    end();
    m_spec = spec;
    m_ready = false;
    m_problem.clear();
    check();
}

bool SpeechModel::ready() const
{
    return m_ready;
}

bool SpeechModel::downloading() const
{
    return m_process && m_action == installAction;
}

qreal SpeechModel::progress() const
{
    return m_progress;
}

QString SpeechModel::problem() const
{
    return m_problem;
}

void SpeechModel::check()
{
    if (!m_process) {
        run(statusAction);
    }
}

void SpeechModel::download()
{
    end();
    run(installAction);
}

void SpeechModel::cancel()
{
    end();
    Q_EMIT changed();
}

void SpeechModel::remove()
{
    end();
    run(removeAction);
}

void SpeechModel::run(const QString &action)
{
    m_action = action;
    m_progress = 0;
    m_problem.clear();
    m_process = new QProcess(this);
    m_process->setProcessEnvironment(Engine::cleanEnvironment());
    connect(m_process, &QProcess::readyReadStandardOutput, this, [this] {
        while (m_process && m_process->canReadLine()) {
            read(QString::fromUtf8(m_process->readLine()).trimmed());
        }
    });
    const auto done = [this](bool ok) {
        if (!ok && m_problem.isEmpty()) {
            m_problem = i18n("The model could not be set up. Run “make kde-install” in the Freefall folder.");
        }
        AppLog::write("model setup", QStringLiteral("%1 %2: %3").arg(m_action, m_spec, !m_problem.isEmpty() ? m_problem : m_ready ? QStringLiteral("ready") : QStringLiteral("not downloaded")));
        const bool installed = ok && m_ready && m_action == installAction;
        end();
        Q_EMIT changed();
        if (installed) {
            Q_EMIT this->installed();
        }
    };
    connect(m_process, &QProcess::finished, this, [done](int code) {
        done(code == 0);
    });
    connect(m_process, &QProcess::errorOccurred, this, [done](QProcess::ProcessError error) {
        if (error == QProcess::FailedToStart) {
            done(false);
        }
    });
    QStringList arguments{m_command, action};
    if (action != statusAction) {
        arguments << m_spec;
    }
    m_process->start(m_program, arguments);
    Q_EMIT changed();
}

void SpeechModel::read(const QString &line)
{
    if (line.startsWith(QLatin1String("progress "))) {
        m_progress = line.mid(9).toDouble();
    } else if (line.startsWith(QLatin1String("error "))) {
        m_problem = line.mid(6);
    } else if (line == QLatin1String("needs-runtime") || line == QLatin1String("unavailable")) {
        m_problem = i18n("This part of Freefall is not installed yet. Run “make kde-install” in the Freefall folder.");
    } else if (line == QLatin1String("ready") || line == m_spec + QLatin1String(" ready")) {
        m_ready = true;
    } else if (line == QLatin1String("missing") || line == m_spec + QLatin1String(" missing")) {
        m_ready = false;
    }
    Q_EMIT changed();
}

void SpeechModel::end()
{
    if (!m_process) {
        return;
    }
    QProcess *old = m_process;
    m_process = nullptr;
    old->disconnect(this);
    if (old->state() != QProcess::NotRunning) {
        old->terminate(); // the download deletes its partial file
        if (!old->waitForFinished(1500)) {
            old->kill();
            old->waitForFinished(500);
        }
    }
    old->deleteLater();
}
