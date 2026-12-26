#include "app.h"

#include "steps.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <QTimer>

namespace
{
const QString openRouterKey = QStringLiteral("OPENROUTER_API_KEY");
constexpr int hideMs = 400; // for the window to be gone and the one below to have the focus
constexpr int localMaxWidth = 1280; // a local model reads a smaller screenshot much sooner

KConfigGroup group(const KSharedConfig::Ptr &config)
{
    return config->group(QStringLiteral("Model"));
}

QString providerName(App::Provider provider)
{
    switch (provider) {
    case App::OpenRouter:
        return QStringLiteral("openrouter");
    case App::Local:
        return QStringLiteral("local");
    case App::Demo:
        break;
    }
    return QStringLiteral("demo");
}
}

App::App(const QString &brain, const QString &client, KSharedConfig::Ptr config, QObject *parent)
    : QObject(parent)
    , m_client(client)
    , m_config(std::move(config))
    , m_engine(brain)
    , m_models(brain)
{
    const QString saved = group(m_config).readEntry("Provider", QString());
    for (const Provider provider : {OpenRouter, Local, Demo}) {
        if (saved == providerName(provider)) {
            m_provider = provider;
        }
    }

    connect(&m_engine, &Engine::ready, this, &App::startRun);
    connect(&m_engine, &Engine::failed, this, &App::refuse);

    connect(&m_run, &ClientRun::session, this, [this](const QStringList &recipients) {
        m_recipients = recipients;
        Q_EMIT recipientsChanged();
    });
    connect(&m_run, &ClientRun::stateChanged, this, [this](const QString &state) {
        if (m_state == State::Stopping) {
            return;
        }
        if (state == QLatin1String("waiting_for_consent")) {
            setState(State::Consent);
            Q_EMIT showRequested();
        } else if (state == QLatin1String("opening_screen")) {
            setState(State::Opening);
            if (m_runActs) {
                Q_EMIT hideRequested();
            }
        } else if (state == QLatin1String("looking")) {
            setState(State::Looking);
        } else if (state == QLatin1String("thinking")) {
            setState(State::Thinking);
        }
    });
    connect(&m_run, &ClientRun::step, this, [this](const QString &line, bool ok, const QString &error) {
        m_planned = m_planned || ok;
        m_answered = true;
        m_messages.add(ok ? Messages::Step : Messages::FailedStep, describeStep(line), ok ? line : describeStepError(error));
    });
    connect(&m_run, &ClientRun::confirmNeeded, this, [this](const QString &id, const QString &summary, bool typing) {
        if (m_state == State::Stopping) {
            return;
        }
        m_confirmId = id;
        m_confirmText = describeQuestion(summary);
        m_confirmTyping = typing;
        setState(State::Confirm);
        Q_EMIT showRequested();
    });
    connect(&m_run, &ClientRun::said, this, [this](const QString &text) {
        m_answered = true;
        m_messages.add(Messages::Reply, text);
    });
    connect(&m_run, &ClientRun::note, this, [this](const QString &text) {
        m_messages.add(Messages::Note, text);
    });
    connect(&m_run, &ClientRun::errorReported, this, [this](const QString &message) {
        m_lastError = message;
        m_messages.add(Messages::Error, message);
    });
    connect(&m_run, &ClientRun::ended, this, &App::runEnded);
}

Messages *App::messages()
{
    return &m_messages;
}

ModelList *App::models()
{
    return &m_models;
}

App::Provider App::provider() const
{
    return m_provider;
}

void App::setProvider(Provider provider)
{
    if (provider == m_provider) {
        return;
    }
    m_provider = provider;
    auto settings = group(m_config);
    settings.writeEntry("Provider", providerName(provider));
    settings.sync();
    m_keyMessage.clear();
    Q_EMIT keyChanged();
    Q_EMIT choiceChanged();
    Q_EMIT actingChanged();
    loadModels();
}

bool App::acting() const
{
    return m_acting && canAct();
}

void App::setActing(bool acting)
{
    if (acting != m_acting) {
        m_acting = acting;
        Q_EMIT actingChanged();
    }
}

bool App::canAct() const
{
    return m_provider != Demo && !m_stopShortcut.isEmpty();
}

QString App::stopShortcut() const
{
    return m_stopShortcut;
}

void App::setStopShortcut(const QString &keys)
{
    if (keys != m_stopShortcut) {
        m_stopShortcut = keys;
        Q_EMIT actingChanged();
    }
}

QString App::model() const
{
    switch (m_provider) {
    case OpenRouter:
        return group(m_config).readEntry("OpenRouterModel", ModelList::recommendedOpenRouter());
    case Local:
        return group(m_config).readEntry("LocalModel", QString());
    case Demo:
        break;
    }
    return QStringLiteral("fake:demo");
}

QString App::modelLabel() const
{
    if (m_provider == Demo) {
        return i18n("Demo (no model)");
    }
    const QString spec = model();
    return spec.isEmpty() ? i18n("Choose a model") : spec.section(u':', 1).section(u'/', -1);
}

void App::chooseModel(const QString &spec)
{
    if (m_provider == Demo || spec.isEmpty()) {
        return;
    }
    auto settings = group(m_config);
    settings.writeEntry(m_provider == Local ? "LocalModel" : "OpenRouterModel", spec);
    settings.sync();
    Q_EMIT choiceChanged();
}

void App::loadModels()
{
    m_models.setFilter({});
    switch (m_provider) {
    case OpenRouter:
        m_models.loadOpenRouter();
        break;
    case Local:
        m_models.loadLocal();
        break;
    case Demo:
        m_models.clear();
        break;
    }
}

bool App::keySaved() const
{
    // A flag, not the wallet itself: opening the settings must not ask the
    // user to unlock it.
    return group(m_config).readEntry("OpenRouterKeySaved", false);
}

QString App::keyMessage() const
{
    return m_keyMessage;
}

void App::saveKey(const QString &key)
{
    const QString trimmed = key.trimmed();
    if (trimmed.isEmpty()) {
        return;
    }
    m_keyMessage = i18n("Waiting for KWallet to save it. You can use the key already.");
    Q_EMIT keyChanged();
    m_keys.write(openRouterKey, trimmed, [this](bool kept) {
        auto settings = group(m_config);
        settings.writeEntry("OpenRouterKeySaved", kept);
        settings.sync();
        m_keyMessage = kept ? i18n("Saved in KWallet.") : i18n("KWallet is not available, so Freefall keeps this key only until you quit.");
        Q_EMIT keyChanged();
    });
}

void App::removeKey()
{
    m_keys.write(openRouterKey, {}, [this](bool removed) {
        auto settings = group(m_config);
        if (removed) {
            settings.writeEntry("OpenRouterKeySaved", false);
            settings.sync();
        }
        m_keyMessage = removed ? i18n("Removed from KWallet.") : i18n("KWallet did not open, so the key is still there.");
        Q_EMIT keyChanged();
    });
}

bool App::busy() const
{
    return m_state != State::Idle;
}

bool App::askingConsent() const
{
    return m_state == State::Consent;
}

bool App::confirming() const
{
    return m_state == State::Confirm;
}

QString App::confirmText() const
{
    return m_confirmText;
}

bool App::confirmTyping() const
{
    return m_confirmTyping;
}

QString App::status() const
{
    switch (m_state) {
    case State::Idle:
        return {};
    case State::Unlocking:
        return i18n("Waiting for KWallet…");
    case State::Starting:
        return i18n("Starting…");
    case State::Consent:
        return i18n("Waiting for your yes");
    case State::Opening:
        return i18n("Asking the desktop for your screen…");
    case State::Looking:
        return i18n("Looking at your screen…");
    case State::Thinking:
        return m_runActs ? i18n("Working…") : i18n("Working out the steps…");
    case State::Confirm:
        return i18n("Waiting for your answer");
    case State::Stopping:
        return i18n("Stopping…");
    }
    return {};
}

QStringList App::recipients() const
{
    return m_recipients;
}

void App::setState(State state)
{
    if (state != m_state) {
        m_state = state;
        Q_EMIT stateChanged();
    }
}

void App::send(const QString &request)
{
    const QString text = request.trimmed();
    if (text.isEmpty() || busy()) {
        return;
    }
    m_request = text;
    m_lastError.clear();
    m_planned = false;
    m_answered = false;
    m_messages.add(Messages::Request, text);
    if (m_provider == OpenRouter) {
        const auto start = [this, text](const QString &key) {
            if (m_state != State::Unlocking || m_request != text) {
                return; // stopped while the wallet was asking
            }
            if (key.isEmpty()) {
                needSetting(i18n("Add your OpenRouter key in the settings, then ask again."));
            } else {
                startEngine(key);
            }
        };
        setState(State::Unlocking);
        if (keySaved() || m_keys.inMemory(openRouterKey)) {
            m_keys.read(openRouterKey, start);
        } else {
            start({}); // no key anywhere: do not open the wallet to find out
        }
    } else if (model().isEmpty()) {
        needSetting(i18n("Choose a local model in the settings, then ask again."));
    } else {
        startEngine({});
    }
}

void App::needSetting(const QString &why)
{
    refuse(why);
    Q_EMIT settingsNeeded();
}

void App::startEngine(const QString &key)
{
    setState(State::Starting);
    m_engine.ensure({model(), key.isEmpty() ? QString() : openRouterKey, key});
}

void App::startRun()
{
    if (m_state != State::Starting || m_request.isEmpty()) {
        return;
    }
    ClientRun::Options options;
    options.program = m_client;
    options.brainUrl = m_engine.url();
    options.token = m_engine.token();
    options.fakeScreen = m_provider == Demo;
    options.act = m_runActs = acting();
    options.maxWidth = m_provider == Local ? localMaxWidth : 0;
    m_run.start(options, std::exchange(m_request, {}));
}

void App::answerConsent(bool accept)
{
    if (m_state == State::Consent) {
        setState(accept ? State::Opening : State::Stopping);
        m_run.answerConsent(accept);
    }
}

void App::answerConfirm(bool approve, bool allowTyping)
{
    if (m_state != State::Confirm) {
        return;
    }
    setState(State::Thinking);
    Q_EMIT hideRequested();
    QTimer::singleShot(hideMs, this, [this, id = m_confirmId, approve, allowTyping] {
        if (m_state != State::Stopping) {
            m_run.answerConfirm(id, approve, allowTyping);
        }
    });
}

void App::stop()
{
    if (m_state == State::Idle) {
        return;
    }
    if (m_run.isRunning()) {
        setState(State::Stopping);
        m_run.stop();
        return;
    }
    m_request.clear();
    m_engine.stop();
    runEnded(QStringLiteral("stopped"), {});
}

void App::refuse(const QString &why)
{
    m_request.clear();
    m_messages.add(Messages::Error, why);
    setState(State::Idle);
}

void App::runEnded(const QString &outcome, const QString &message)
{
    if (outcome == QLatin1String("done")) {
        if (m_planned && m_runActs) {
            m_messages.add(Messages::Note, i18n("Done."));
        } else if (m_planned) {
            m_messages.add(Messages::Note, i18n("That's the plan. Nothing was clicked or typed."));
        } else if (!m_answered) {
            m_messages.add(Messages::Note, i18n("The model finished without suggesting any steps."));
        }
    } else if (outcome == QLatin1String("stopped")) {
        m_messages.add(Messages::Note, i18n("Stopped."));
    } else if (outcome == QLatin1String("declined")) {
        m_messages.add(Messages::Note, i18n("Nothing was sent."));
    } else if (outcome == QLatin1String("timed_out")) {
        m_messages.add(Messages::Error, i18n("Freefall gave up: the model took too long."));
    } else if (outcome == QLatin1String("failed") && message != m_lastError) {
        m_messages.add(Messages::Error, message.isEmpty() ? i18n("The request failed.") : message);
    }
    setState(State::Idle);
    if (std::exchange(m_runActs, false)) {
        Q_EMIT showRequested();
    }
}
