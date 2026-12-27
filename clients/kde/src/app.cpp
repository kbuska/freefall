#include "app.h"

#include "applog.h"
#include "steps.h"

#include <KConfigGroup>
#include <KLocalizedString>
#include <KWindowSystem>
#include <QLocale>
#include <QRegularExpression>
#include <QTimer>

#include <algorithm>

namespace
{
const QString openRouterKey = QStringLiteral("OPENROUTER_API_KEY");
const QString hostedSpeech = QStringLiteral("openrouter-live:mistralai/voxtral-mini-transcribe-realtime-3");
const QString defaultSpeechModel = QStringLiteral("whisper:small");
constexpr int tailMs = 250; // the last word is still on its way when the key goes up
constexpr int shortestTalkMs = tailMs + 300; // less is a slip, not words
constexpr int tapMs = 350; // the key was down for less: hands-free on or off
constexpr int quietMs = 3 * 60 * 1000; // then hands-free listening ends by itself
constexpr int warmUpMs = 1500; // after a setting changed: the next one may follow
constexpr int againMs = 400; // after a request, before it listens again
const QString nothingHeard = QStringLiteral("No speech heard"); // the brain's (server/session.py)
// Whisper is less sure of a word at the very start of a recording.
constexpr int leadMs = 300;
constexpr int bytesPerMs = Recorder::rate * int(sizeof(qint16)) / 1000;
constexpr int firstPassMs = tapMs + tailMs + 100; // no tap records this much
constexpr int passMs = 100; // sound goes to the client in parts of at least this
constexpr int drawingMs = 6000; // while Freefall acts: what they show may be gone soon
constexpr int drawingsAfterMs = 20000; // after a request, without an answer above the windows
constexpr int earlierRequests = 6; // like the brain's own (server/session.py)
constexpr qint64 earlierMs = 30 * 60 * 1000;
constexpr int earlierRequestChars = 100; // six of both fit in the 2000 the brain takes
constexpr int earlierResultChars = 150;
constexpr int hideMs = 400; // for the window to be gone and the one below to have the focus
const QString anyLanguage = QStringLiteral("auto");
// Those the brain has a name for (audio/stt.py).
constexpr QLatin1String spokenLanguages[] = {
    QLatin1String("ar"), QLatin1String("zh"), QLatin1String("nl"), QLatin1String("en"), QLatin1String("fr"), QLatin1String("de"),
    QLatin1String("hi"), QLatin1String("it"), QLatin1String("ja"), QLatin1String("ko"), QLatin1String("pl"), QLatin1String("pt"),
    QLatin1String("ru"), QLatin1String("es"), QLatin1String("tr"), QLatin1String("uk"),
};
const QString defaultScreenModel = QStringLiteral("ollama:holo3.1-freefall:4b");
constexpr int localMaxWidth = 1280; // a local model reads a smaller screenshot much sooner

/// Holo misses small controls in a smaller screenshot (README.md, Known limits).
bool needsFullScreenshot(const QString &spec)
{
    return spec.contains(QLatin1String("holo"), Qt::CaseInsensitive);
}

/// "Stop listening" and nothing else.
bool endsListening(const QString &text)
{
    static const QRegularExpression words(QStringLiteral("^\\W*(?:(?:please )?(?:stop|quit) listening|stop|stop it)(?: now| please|, please)?\\W*$"),
                                          QRegularExpression::CaseInsensitiveOption);
    return words.match(text).hasMatch();
}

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

QString voiceName(App::Voice voice)
{
    switch (voice) {
    case App::VoiceOpenRouter:
        return QStringLiteral("openrouter");
    case App::VoiceLocal:
        return QStringLiteral("local");
    case App::VoiceOff:
        break;
    }
    return QStringLiteral("off");
}
/// Whisper guesses the language of every recording otherwise, and guesses
/// wrong for a short one.
QString systemLanguage()
{
    const QString code = QLocale::system().name().section(u'_', 0, 0);
    return std::find(std::begin(spokenLanguages), std::end(spokenLanguages), code) != std::end(spokenLanguages) ? code : anyLanguage;
}

}

App::App(const QString &brain, const QString &client, KSharedConfig::Ptr config, QObject *parent)
    : QObject(parent)
    , m_client(client)
    , m_config(std::move(config))
    , m_engine(brain)
    , m_models(brain)
    , m_speechModel(brain)
    , m_screenModel(brain, QStringLiteral("local-model"))
{
    const QString saved = group(m_config).readEntry("Provider", QString());
    for (const Provider provider : {OpenRouter, Local, Demo}) {
        if (saved == providerName(provider)) {
            m_provider = provider;
        }
    }

    const QString savedVoice = group(m_config).readEntry("Voice", QString());
    for (const Voice voice : {VoiceOff, VoiceOpenRouter, VoiceLocal}) {
        if (savedVoice == voiceName(voice)) {
            m_voice = voice;
        }
    }
    m_voiceModel = group(m_config).readEntry("SpeechModel", defaultSpeechModel);
    m_speechModel.setSpec(m_voiceModel);
    m_language = group(m_config).readEntry("Language", systemLanguage());
    connect(&m_screenModel, &SpeechModel::installed, this, [this] {
        if (m_provider == Local) {
            chooseModel(m_screenModel.spec());
            m_models.loadLocal();
        }
    });
    m_prepareEarly = group(m_config).readEntry("PrepareEarly", true);

    connect(this, &App::listeningChanged, this, &App::signChanged);
    connect(this, &App::stateChanged, this, &App::signChanged);
    connect(&m_recorder, &Recorder::levelChanged, this, &App::levelChanged);
    connect(&m_recorder, &Recorder::levelChanged, this, &App::passSound);
    connect(&m_recorder, &Recorder::awake, this, &App::signChanged);
    connect(&m_recorder, &Recorder::full, this, &App::finishTalking);
    // Queued: both can close the microphone that is just being read.
    connect(&m_recorder, &Recorder::talkStarted, this, [this] {
        if (waiting()) {
            closeAnswer(); // it must not be in the picture of the screen
            talkingStarted();
        }
    }, Qt::QueuedConnection);
    connect(&m_recorder, &Recorder::talkEnded, this, [this] {
        if (m_handsFree && m_state == State::Listening) {
            finishTalking();
        }
    }, Qt::QueuedConnection);
    connect(&m_messages, &Messages::modelReset, this, &App::forgetRequests);
    m_quiet.setSingleShot(true);
    m_quiet.setInterval(quietMs);
    connect(&m_quiet, &QTimer::timeout, this, &App::quietForLong);
    if (m_voice != VoiceOff) {
        QTimer::singleShot(0, this, &Recorder::warmUp);
    }
    connect(&m_recorder, &Recorder::failed, this, [this](const QString &why) {
        m_quietStop = true;
        stop(); // hands-free too
        report(Messages::Error, why);
    });

    connect(&m_engine, &Engine::ready, this, &App::startRun);
    connect(&m_engine, &Engine::failed, this, [this](const QString &why) {
        if (busy()) {
            refuse(why);
        } // or else it was warmUp(): the next request tries again and says why
    });
    connect(&m_engine, &Engine::modelLoading, this, &App::stateChanged);
    connect(&m_engine, &Engine::modelLoaded, this, &App::modelLoaded);
    m_warmUp.setSingleShot(true);
    m_warmUp.setInterval(warmUpMs);
    connect(&m_warmUp, &QTimer::timeout, this, &App::warmUp);
    connect(this, &App::choiceChanged, this, &App::warmUpSoon);
    connect(this, &App::voiceChanged, this, &App::warmUpSoon);
    connect(this, &App::keyChanged, this, &App::warmUpSoon);
    QTimer::singleShot(0, this, &App::warmUp);

    connect(&m_run, &ClientRun::session, this, [this](const QStringList &recipients) {
        m_recipients = recipients;
        Q_EMIT recipientsChanged();
    });
    connect(&m_run, &ClientRun::stateChanged, this, &App::clientState);
    connect(&m_run, &ClientRun::words, this, &App::setWords);
    connect(&m_run, &ClientRun::heard, this, [this](const QString &text, bool live) {
        m_spoken = false;
        m_heardLive = live;
        m_heardMs = m_clock.elapsed();
        m_answerTo = text;
        m_messages.add(Messages::Request, text);
        if (m_handsFree && endsListening(text)) {
            m_quietStop = true;
            stop();
            report(Messages::Note, i18n("Stopped listening."));
        }
    });
    connect(&m_run, &ClientRun::step, this, [this](const QString &line, bool ok, const QString &error) {
        m_planned = m_planned || ok;
        if (m_firstStepMs == 0) {
            m_firstStepMs = m_clock.elapsed();
        }
        m_answered = true;
        if (ok) {
            m_steps.append(describeStep(line));
        }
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
        m_replies.append(text);
        m_messages.add(Messages::Reply, text);
    });
    connect(&m_run, &ClientRun::drawn, this, [this](const QVariantMap &drawing) {
        m_answered = m_answered || drawing.contains(QStringLiteral("frame"));
        m_drew = m_drew || drawing.contains(QStringLiteral("frame"));
        if (m_drawings.rowCount() == 0) {
            Q_EMIT drawingOn(drawing.value(QStringLiteral("screen")).toList());
        }
        m_drawings.apply(drawing, m_runActs ? drawingMs : -1);
    });
    connect(&m_run, &ClientRun::looksAt, this, [this](const QPoint &corner) {
        if (m_screen && corner != *m_screen) {
            m_messages.add(Messages::Note,
                           i18n("Freefall can't see the monitor your mouse is on, so it looked at another one. "
                                "To share more monitors, press “Choose monitors again” in the settings."));
        }
    });
    connect(&m_run, &ClientRun::summarized, this, [this](const QString &text) {
        m_summary = text;
    });
    connect(&m_run, &ClientRun::note, this, [this](const QString &text) {
        m_messages.add(Messages::Note, text);
    });
    connect(&m_run, &ClientRun::errorReported, this, [this](const QString &message) {
        m_lastError = message;
        if (!m_handsFree || message != nothingHeard) {
            // Hands-free it was only a noise.
            m_messages.add(Messages::Error, message == nothingHeard ? nothingHeardWhy() : message);
        }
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
    forgetRequests(); // they were not for the new one
    auto settings = group(m_config);
    settings.writeEntry("Provider", providerName(provider));
    m_config->sync();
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

bool App::canStayOpen()
{
    return KWindowSystem::isPlatformWayland(); // KWin's; checked again each time
}

bool App::stayOpen() const
{
    return canStayOpen() && group(m_config).readEntry("StayOpen", false);
}

void App::setStayOpen(bool stay)
{
    if (stay != stayOpen()) {
        auto settings = group(m_config);
        settings.writeEntry("StayOpen", stay);
        m_config->sync();
        Q_EMIT stayOpenChanged();
    }
}

void App::couldNotStayOpen()
{
    m_messages.add(Messages::Note, i18n("The window hid for this request: Plasma could not keep it out of the picture or hand the keyboard to another window. Keeping it open needs Plasma 6.6 or newer."));
}

bool App::canAct() const
{
    return m_provider != Demo && !m_stopShortcut.isEmpty();
}

bool App::acts() const
{
    return m_runActs || m_actOnce || acting();
}

bool App::canDoIt() const
{
    return !busy() && canAct() && !m_plannedRequest.isEmpty();
}

QString App::modeText() const
{
    return acting() ? i18n("Clicks and types for you") : i18n("Only shows the steps");
}

void App::doIt(bool always)
{
    if (!canDoIt()) {
        return;
    }
    if (always) {
        setActing(true);
    }
    m_actOnce = true;
    closeMicrophone(); // hands-free: it listens again after this one
    closeAnswer();
    m_answerTo = m_plannedRequest;
    m_messages.add(Messages::Note, i18nc("%1 is a request", "Doing it: %1", m_plannedRequest));
    begin(m_plannedRequest, {});
}

void App::warmUpSoon()
{
    m_warmUp.start();
}

void App::warmUp()
{
    if (busy() || m_provider == Demo || model().isEmpty()) {
        return;
    }
    const bool haveKey = keySaved() || m_keys.inMemory(openRouterKey);
    if (!haveKey || (m_provider != OpenRouter && m_voice != VoiceOpenRouter)) {
        if (m_provider != OpenRouter) {
            startEngine({});
        }
        return;
    }
    m_keys.readIfOpen(openRouterKey, [this](const QString &key) {
        if (!key.isEmpty() && !busy() && m_provider != Demo) {
            startEngine(key);
        }
    });
}

void App::modelLoaded(double onCard)
{
    Q_EMIT stateChanged();
    if (onCard < 1 && m_tooBig != model()) {
        m_tooBig = model();
        m_messages.add(Messages::Note,
                       i18nc("%1 is a model, %2 a number",
                             "%1 is too big for your graphics card: only %2% of it fits, so it will be slow. The settings show the size of each model.",
                             modelLabel(),
                             qRound(onCard * 100)));
    }
}

QString App::nothingHeardWhy() const
{
    return m_recorder.isHeadset()
        ? i18n("No speech heard. Your headset may still have been changing to its microphone: wait for “Listening”, then talk. The laptop's own microphone starts at once; you can pick it in System Settings > Sound.")
        : i18n("No speech heard. Check in System Settings > Sound that the right microphone is picked.");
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

App::Voice App::voice() const
{
    return m_voice;
}

void App::setVoice(Voice voice)
{
    if (voice != m_voice) {
        m_voice = voice;
        setHandsFree(false);
        auto settings = group(m_config);
        settings.writeEntry("Voice", voiceName(voice));
        m_config->sync();
        Q_EMIT voiceChanged();
    }
}

QString App::voiceModel() const
{
    return m_voiceModel;
}

void App::setVoiceModel(const QString &spec)
{
    if (spec != m_voiceModel) {
        m_voiceModel = spec;
        auto settings = group(m_config);
        settings.writeEntry("SpeechModel", spec);
        m_config->sync();
        m_speechModel.setSpec(spec);
        Q_EMIT voiceChanged();
    }
}

QString App::language() const
{
    return m_language;
}

void App::setLanguage(const QString &code)
{
    if (code != m_language) {
        m_language = code;
        auto settings = group(m_config);
        settings.writeEntry("Language", code);
        m_config->sync();
        Q_EMIT voiceChanged();
    }
}

QVariantList App::languages() const
{
    const auto choice = [](const QString &text, const QString &code) {
        return QVariantMap{{QStringLiteral("text"), text}, {QStringLiteral("value"), code}};
    };
    QVariantList all{choice(i18n("Any language (less reliable)"), anyLanguage)};
    for (const QLatin1String code : spokenLanguages) {
        const QLocale locale{QString(code)};
        all.append(choice(QLocale::languageToString(locale.language()), code));
    }
    return all;
}

bool App::prepareEarly() const
{
    return m_prepareEarly;
}

void App::setPrepareEarly(bool prepare)
{
    if (prepare != m_prepareEarly) {
        m_prepareEarly = prepare;
        auto settings = group(m_config);
        settings.writeEntry("PrepareEarly", prepare);
        m_config->sync();
        Q_EMIT voiceChanged();
    }
}

SpeechModel *App::speechModel()
{
    return &m_speechModel;
}

SpeechModel *App::screenModel()
{
    return &m_screenModel;
}

QString App::screenModelSpec() const
{
    return m_screenModel.spec();
}

void App::setScreenModelSpec(const QString &spec)
{
    m_screenModel.setSpec(spec);
    Q_EMIT choiceChanged();
}

QString App::talkShortcut() const
{
    return m_talkShortcut;
}

void App::setTalkShortcut(const QString &keys)
{
    if (keys != m_talkShortcut) {
        m_talkShortcut = keys;
        Q_EMIT voiceChanged();
    }
}

bool App::listening() const
{
    return m_recorder.isRecording();
}

bool App::handsFree() const
{
    return m_handsFree;
}

bool App::waiting() const
{
    return m_handsFree && listening() && m_state == State::Idle;
}

bool App::hearing() const
{
    return listening() && m_recorder.isAwake();
}

qreal App::level() const
{
    return m_recorder.level();
}

QString App::signText() const
{
    const QString waking = m_recorder.isHeadset() ? i18n("Your headset is changing to its microphone…") : i18n("Turning on the microphone…");
    if (m_handsFree && listening()) {
        if (!hearing()) {
            return waking;
        }
        return m_state == State::Listening ? i18n("Listening… pause when you're done")
            : m_talkShortcut.isEmpty()     ? i18n("Hands-free: say what you want")
                                           : i18nc("%1 is a key combination", "Hands-free: say what you want. Tap %1 to stop.", m_talkShortcut);
    }
    if (listening()) {
        return hearing() ? i18n("Listening… let go when you're done") : waking;
    }
    if (m_engine.loadsModel() && m_state == State::Thinking) {
        return i18n("Loading the model into memory…"); // it saw the screen already
    }
    return m_spoken && busy() && m_state != State::Consent && m_state != State::Stopping ? i18n("Got it, one moment…") : QString();
}

QString App::words() const
{
    return m_words;
}

void App::setWords(const QString &words)
{
    if (words != m_words) {
        m_words = words;
        Q_EMIT wordsChanged();
    }
}

QString App::answer() const
{
    return m_answer;
}

QString App::answerTo() const
{
    return m_answerTo;
}

bool App::answerFailed() const
{
    return m_answerKind == AnswerKind::Failed;
}

bool App::answerIsMarkdown() const
{
    return m_answerKind == AnswerKind::Markdown;
}

void App::setScreenPicker(std::function<std::optional<QPoint>()> picker)
{
    m_screenPicker = std::move(picker);
}

void App::pickScreensAgain()
{
    m_pickScreens = true;
}

bool App::severalScreens() const
{
    return m_screenPicker && m_screenPicker().has_value();
}

void App::setCanDraw(bool can)
{
    m_canDraw = can;
}

Drawings *App::drawings()
{
    return &m_drawings;
}

QString App::markdown(const QString &text) const
{
    return answerMarkdown(text);
}

void App::showAnswer(const QString &text, AnswerKind kind)
{
    m_answer = text;
    m_answerKind = kind;
    Q_EMIT answerChanged();
}

void App::closeAnswer(bool openWindow)
{
    if (!m_answer.isEmpty()) {
        m_answer.clear();
        Q_EMIT answerChanged();
    }
    if (openWindow) {
        m_drawings.expire(drawingsAfterMs);
        Q_EMIT showRequested();
    } else {
        m_drawings.clear(); // they belong to the answer
    }
}

void App::report(int kind, const QString &text, const QString &detail)
{
    m_messages.add(Messages::Kind(kind), text, detail);
    if (m_fromShortcut) {
        showAnswer(text, kind == Messages::Error ? AnswerKind::Failed : AnswerKind::Plain);
    } else {
        Q_EMIT showRequested();
    }
}

bool App::voiceReady()
{
    if (m_voice == VoiceOff) {
        needSetting(i18n("Choose how Freefall turns your voice into text in the settings, then try again."));
    } else if (m_voice == VoiceOpenRouter && !keySaved() && !m_keys.inMemory(openRouterKey)) {
        needSetting(i18n("Voice through OpenRouter needs your OpenRouter key. Add it in the settings, then try again."));
    } else if (m_voice == VoiceLocal && !m_speechModel.ready()) {
        needSetting(i18n("Download the speech model in the settings, then try again."));
    } else {
        return true;
    }
    return false;
}

void App::startTalking(bool fromWindow)
{
    if (m_handsFree) {
        const bool talking = m_state == State::Listening;
        setHandsFree(false);
        if (talking) {
            m_quietStop = true;
            stop(); // what is said right now is not for Freefall
        }
        return;
    }
    if (listening()) {
        m_heldMs = tapMs;
        ++m_releases; // the keys slipped for a moment: it is the same sentence
        return;
    }
    if (busy()) {
        return;
    }
    closeAnswer(); // it must not be in the picture of the screen
    m_fromShortcut = !fromWindow;
    if (!voiceReady()) {
        return;
    }
    const QString why = m_recorder.start();
    if (why.isEmpty()) {
        m_held.start();
        m_heldMs = tapMs; // the time limit can end it before the key does
        talkingStarted();
    } else {
        refuse(why);
    }
}

/// The microphone is open and the user talks.
void App::talkingStarted()
{
    m_quiet.stop();
    m_answerTo.clear();
    m_clientState.clear();
    m_passed = 0;
    setWords({});
    m_quietStop = false;
    m_spoken = true;
    setState(State::Listening);
    Q_EMIT listeningChanged();
    if (looks() && m_fromShortcut) {
        Q_EMIT hideRequested();
    }
    getReady(); // while the user talks
}

void App::stopTalking()
{
    if (listening() && !m_handsFree) {
        m_heldMs = m_held.elapsed();
        QTimer::singleShot(tailMs, this, [this, request = m_requests, release = ++m_releases] {
            if (m_requests == request && m_releases == release) {
                finishTalking();
            }
        });
    }
}

void App::passSound()
{
    if (m_state != State::Listening || !m_run.isRunning() || !m_recorder.hasSound()) {
        return;
    }
    // Nothing goes out for a tap: that is no request.
    if (!m_handsFree && m_heldMs < tapMs) {
        return;
    }
    const QByteArray recording = m_recorder.soFar();
    if (recording.size() < qsizetype(bytesPerMs) * firstPassMs || recording.size() - m_passed < qsizetype(bytesPerMs) * passMs) {
        return;
    }
    const QByteArray whole = recording.first(recording.size() & ~qsizetype(1)); // no half sample
    m_run.sound(rest(whole));
    m_passed = whole.size();
}

QByteArray App::rest(const QByteArray &recording) const
{
    const QByteArray lead(m_passed == 0 ? qsizetype(bytesPerMs) * leadMs : 0, '\0');
    return lead + recording.sliced(m_passed);
}

void App::setHandsFree(bool on)
{
    if (on == m_handsFree) {
        return;
    }
    m_handsFree = on;
    AppLog::write("microphone", on ? QStringLiteral("hands-free on") : QStringLiteral("hands-free off"));
    if (!on) {
        m_quiet.stop();
        if (m_state == State::Idle) {
            closeMicrophone();
        }
    }
    Q_EMIT listeningChanged();
}

void App::waitForTalk()
{
    if (!m_handsFree || busy() || listening()) {
        return;
    }
    m_fromShortcut = true; // the window stays out of the way, answers go above all windows
    const QString why = m_recorder.startWaiting();
    if (!why.isEmpty()) {
        setHandsFree(false);
        refuse(why);
        return;
    }
    m_quiet.start();
    Q_EMIT listeningChanged();
}

void App::quietForLong()
{
    if (waiting()) {
        setHandsFree(false);
        report(Messages::Note, i18n("Nobody talked for a while, so Freefall stopped listening."));
    }
}

void App::finishTalking()
{
    if (m_state != State::Listening) {
        return;
    }
    const bool heard = m_recorder.hasSound();
    QByteArray recording = m_recorder.stop(); // the last of it is not passed on yet
    Q_EMIT listeningChanged();
    if (!m_handsFree && m_heldMs < tapMs) {
        m_quietStop = true;
        setHandsFree(true);
        endRequest(); // runEnded() goes on to waitForTalk()
        return;
    }
    const bool slipped = recording.size() < qsizetype(bytesPerMs) * shortestTalkMs;
    if (slipped || !heard) {
        m_quietStop = true;
        endRequest();
        report(Messages::Note,
               slipped                    ? i18n("Nothing was recorded. Hold the key or the button while you talk.")
                   : m_recorder.isHeadset() ? nothingHeardWhy()
                                            : i18n("The microphone gave no sound. Check System Settings > Sound: it may be muted."));
        return;
    }
    recording = rest(recording);
    m_clock.start();
    setState(State::Starting);
    if (!m_run.isRunning()) {
        m_recording = recording; // startRun() follows
        return;
    }
    const auto ask = [this, recording, request = m_requests] {
        if (m_requests == request && m_run.isRunning() && m_state != State::Stopping) {
            m_run.request({}, recording);
        }
    };
    clientState(std::exchange(m_clientState, {}));
    if (m_fromShortcut || !looks()) {
        ask();
    } else {
        QTimer::singleShot(hideMs, this, ask); // the window goes only now
    }
}

/// Requests are about the real screen, so Freefall's window must not be in
/// the picture: it covers what the user asks about, and the model reads it.
bool App::looks() const
{
    return m_provider != Demo;
}

/// The microphone is off, whatever happens to the request.
void App::closeMicrophone()
{
    if (listening()) {
        m_recorder.discard();
        Q_EMIT listeningChanged();
    }
}

/// Where the time went, for the tooltip of the last line.
QString App::timing() const
{
    const auto seconds = [](qint64 ms) {
        return QLocale().toString(double(ms) / 1000, 'f', 1);
    };
    const QString steps = i18n("First step after %1 s", seconds(m_firstStepMs));
    if (m_heardMs == 0) {
        return steps;
    }
    const QString all = i18n("The microphone missed the first %1 s. Your words after %2 s. %3", seconds(m_recorder.missedMs()), seconds(m_heardMs), steps);
    if (m_voice != VoiceOpenRouter) {
        return all;
    }
    return all + u'\n'
        + (m_heardLive ? i18n("OpenRouter heard your words while you talked.")
                       : i18n("OpenRouter's live words were not there in time or not available to your account, so Whisper did it."));
}

QString App::speechSpec(bool hasKey) const
{
    switch (m_voice) {
    case VoiceOpenRouter:
        return hasKey ? hostedSpeech : QStringLiteral("off");
    case VoiceLocal:
        return m_voiceModel;
    case VoiceOff:
        break;
    }
    return QStringLiteral("off");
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
    forgetRequests();
    settings.writeEntry(m_provider == Local ? "LocalModel" : "OpenRouterModel", spec);
    m_config->sync();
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
        if (m_screenModel.spec().isEmpty()) {
            // The one in use if it is one of these, so the settings show it.
            m_screenModel.setSpec(model().startsWith(QLatin1String("ollama:holo3.1-freefall:")) ? model() : defaultScreenModel);
            Q_EMIT choiceChanged();
        } else {
            m_screenModel.check();
        }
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
        m_config->sync();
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
            m_config->sync();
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
    case State::Listening:
        return i18n("Listening…");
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
    case State::Transcribing:
        return i18n("Turning your words into text…");
    case State::Thinking:
        return m_engine.loadsModel() ? i18n("Loading the model into memory…") : m_runActs ? i18n("Working…") : i18n("Working out the steps…");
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
    closeMicrophone(); // hands-free: it listens again after this one
    closeAnswer();
    m_fromShortcut = false;
    m_answerTo = text;
    m_messages.add(Messages::Request, text);
    begin(text, {});
}

void App::begin(const QString &text, const QByteArray &recording)
{
    m_request = text;
    m_recording = recording;
    m_spoken = false;
    m_quietStop = false;
    m_clock.start();
    setState(State::Unlocking);
    if (looks()) {
        Q_EMIT hideRequested();
    }
    getReady();
}

void App::getReady()
{
    const int request = ++m_requests;
    m_plannedRequest.clear();
    m_heardMs = 0;
    m_firstStepMs = 0;
    m_lastError.clear();
    m_planned = false;
    m_answered = false;
    m_drew = false;
    m_replies.clear();
    m_steps.clear();
    m_summary.clear();
    QStringList earlier;
    for (const Earlier &one : std::as_const(m_earlier)) {
        if (!one.age.hasExpired(earlierMs)) {
            earlier.append(QStringLiteral("- the user asked: %1; result: %2").arg(one.request, one.result));
        }
    }
    if (!earlier.isEmpty()) {
        earlier.prepend(QStringLiteral("Requests just before this one, oldest first:"));
    }
    m_run.setEarlier(earlier.join(u'\n'));
    const bool haveKey = keySaved() || m_keys.inMemory(openRouterKey);
    if (m_provider == Local && model().isEmpty()) {
        needSetting(i18n("Choose a local model in the settings, then ask again."));
    } else if (m_provider == OpenRouter || (m_voice == VoiceOpenRouter && haveKey)) {
        const auto start = [this, request](const QString &key) {
            if (m_requests != request) {
                return; // stopped while the wallet was asking
            }
            if (key.isEmpty() && (m_provider == OpenRouter || m_spoken)) {
                needSetting(i18n("Add your OpenRouter key in the settings, then ask again."));
            } else {
                startEngine(key);
            }
        };
        if (haveKey) {
            m_keys.read(openRouterKey, start);
        } else {
            start({}); // no key anywhere: do not open the wallet to find out
        }
    } else {
        startEngine({});
    }
}

void App::needSetting(const QString &why)
{
    m_fromShortcut = false; // the settings are in the window
    refuse(why);
    Q_EMIT settingsNeeded();
}

void App::startEngine(const QString &key)
{
    if (m_state == State::Unlocking) {
        setState(State::Starting);
    }
    m_engine.ensure({model(), key.isEmpty() ? QString() : openRouterKey, key, speechSpec(!key.isEmpty()), m_voice == VoiceOff ? QString(anyLanguage) : m_language, m_prepareEarly && m_voice != VoiceOff && m_provider != Demo});
}

void App::startRun()
{
    const bool talking = m_state == State::Listening;
    if (m_run.isRunning() || (!talking && (m_state != State::Starting || (m_request.isEmpty() && m_recording.isEmpty())))) {
        return;
    }
    ClientRun::Options options;
    options.program = m_client;
    options.brainUrl = m_engine.url();
    options.token = m_engine.token();
    options.draw = m_canDraw;
    options.fakeScreen = m_provider == Demo;
    options.screen = m_screen = m_screenPicker && looks() ? m_screenPicker() : std::nullopt;
    if (options.screen) {
        options.pickScreens = std::exchange(m_pickScreens, false);
    }
    options.act = m_runActs = acting() || (m_actOnce && canAct());
    m_actOnce = false;
    options.maxWidth = m_provider == Local && !needsFullScreenshot(model()) ? localMaxWidth : 0;
    if (talking) {
        // Only while Freefall's own window is out of the picture.
        m_run.prepare(options, m_prepareEarly && m_fromShortcut && looks());
    } else {
        m_run.start(options, std::exchange(m_request, {}), std::exchange(m_recording, {}));
    }
}

void App::clientState(const QString &state)
{
    if (m_state == State::Stopping) {
        return;
    }
    if (m_state == State::Listening) {
        m_clientState = state; // for when the user is done talking
        return;
    }
    if (state == QLatin1String("waiting_for_consent")) {
        setState(State::Consent);
        Q_EMIT showRequested();
    } else if (state == QLatin1String("opening_screen") || state == QLatin1String("ready")) {
        setState(State::Opening);
        if (looks()) {
            Q_EMIT hideRequested();
        }
    } else if (state == QLatin1String("looking")) {
        setState(State::Looking);
    } else if (state == QLatin1String("transcribing")) {
        setState(State::Transcribing);
    } else if (state == QLatin1String("thinking")) {
        setState(State::Thinking);
    }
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

void App::forgetRequests()
{
    m_earlier.clear();
    m_run.setEarlier({});
    m_plannedRequest.clear();
    Q_EMIT stateChanged();
}

void App::rememberRequest(const QString &outcome)
{
    if (m_answerTo.isEmpty() || outcome == QLatin1String("declined")) {
        return; // nothing was understood, or nothing was sent
    }
    QString result = (m_replies.isEmpty() ? m_steps : m_replies).join(QStringLiteral("; "));
    if (!m_summary.isEmpty()) {
        result += QStringLiteral(" ") + m_summary;
    }
    const QString end = outcome != QLatin1String("done") ? outcome : m_planned && !m_runActs ? QStringLiteral("only planned, not done") : QStringLiteral("done");
    m_earlier.append(Earlier{m_answerTo.simplified().left(earlierRequestChars), QStringLiteral("%1 (%2)").arg(result.simplified().left(earlierResultChars), end), {}});
    m_earlier.last().age.start();
    while (m_earlier.size() > earlierRequests) {
        m_earlier.removeFirst();
    }
}

/// The user's Stop: hands-free listening ends as well.
void App::stop()
{
    setHandsFree(false);
    endRequest();
}

void App::endRequest()
{
    closeMicrophone();
    closeAnswer();
    if (m_state == State::Idle) {
        return;
    }
    if (m_run.isRunning()) {
        setState(State::Stopping);
        m_run.stop();
        return;
    }
    ++m_requests; // the key or the engine may still answer
    m_request.clear();
    m_recording.clear();
    m_engine.stop();
    warmUpSoon();
    runEnded(QStringLiteral("stopped"), {});
}

void App::refuse(const QString &why)
{
    setHandsFree(false); // the next one would fail the same way
    m_actOnce = false;
    closeMicrophone();
    ++m_requests;
    m_request.clear();
    m_recording.clear();
    setState(State::Idle);
    report(Messages::Error, why);
}

void App::runEnded(const QString &outcome, const QString &message)
{
    closeMicrophone();
    m_actOnce = false;
    setWords({}); // hands-free, the sign stays
    QString text;
    auto kind = Messages::Note;
    if (outcome == QLatin1String("done")) {
        if (m_planned && !m_runActs) {
            text = canAct() ? i18n("That's only the plan: nothing was opened, clicked or typed, because “Click and type for me” is off.")
                            : i18n("That's only the plan: nothing was opened, clicked or typed.");
            m_plannedRequest = looks() ? m_answerTo : QString();
        } else if (m_planned) {
            text = m_summary.isEmpty() || !m_replies.isEmpty() ? i18n("Done.") : m_summary;
        } else if (m_drew && m_replies.isEmpty()) {
            text = m_summary.isEmpty() ? i18n("It's marked on your screen.") : m_summary;
        } else if (!m_answered) {
            text = m_summary.isEmpty() ? i18n("The model finished without suggesting any steps.") : m_summary;
            kind = m_summary.isEmpty() ? Messages::Note : Messages::Reply;
        }
    } else if (outcome == QLatin1String("stopped")) {
        text = m_quietStop ? QString() : i18n("Stopped.");
    } else if (outcome == QLatin1String("declined")) {
        text = i18n("Nothing was sent.");
    } else {
        if (m_planned && !m_runActs && looks()) {
            // A model that plans one step at a time never sees it done.
            m_plannedRequest = m_answerTo;
        }
        if (m_state != State::Stopping && outcome != QLatin1String("timed_out")) {
            m_warmUp.start(); // the engine may be gone
        }
        kind = Messages::Error;
        text = outcome == QLatin1String("timed_out") ? i18n("Freefall gave up: the model took too long.")
            : message.isEmpty()                      ? i18n("The request failed.")
                                                     : message;
    }
    if (m_handsFree && m_lastError == nothingHeard) {
        text.clear();
    }
    if (text == nothingHeard) {
        text = nothingHeardWhy();
    }
    if (!text.isEmpty() && (kind != Messages::Error || (text != m_lastError && m_lastError != nothingHeard))) {
        m_messages.add(kind, text, m_planned && kind == Messages::Note ? timing() : QString());
    }
    rememberRequest(outcome);
    setState(State::Idle);
    if (m_handsFree && outcome == QLatin1String("declined")) {
        setHandsFree(false);
    }
    QTimer::singleShot(againMs, this, &App::waitForTalk);
    if (m_handsFree && m_lastError == nothingHeard) {
        m_runActs = false;
        return;
    }
    const bool acted = std::exchange(m_runActs, false);
    if (outcome == QLatin1String("stopped")) {
        m_drawings.clear();
    }
    // Freefall's window would hide what it drew.
    if (!m_fromShortcut && !(m_drew && outcome == QLatin1String("done"))) {
        m_drawings.expire(drawingsAfterMs);
        if (looks()) {
            Q_EMIT showRequested();
        }
    } else if (kind == Messages::Error || m_replies.isEmpty()) {
        const bool plan = m_planned && !acted && kind == Messages::Note;
        if (!text.isEmpty()) {
            showAnswer(plan ? m_steps.join(u'\n') + QStringLiteral("\n\n") + text : text, kind == Messages::Error ? AnswerKind::Failed : AnswerKind::Plain);
        }
    } else {
        showAnswer(m_replies.join(QStringLiteral("\n\n")), AnswerKind::Markdown);
    }
}
