#pragma once

#include "clientrun.h"
#include "drawings.h"
#include "engine.h"
#include "keystore.h"
#include "messages.h"
#include "modellist.h"
#include "recorder.h"
#include "speechmodel.h"

#include <KSharedConfig>
#include <QElapsedTimer>
#include <QObject>
#include <QPoint>
#include <QStringList>
#include <QTimer>

#include <functional>
#include <optional>

/// What the window, the tray icon and the shortcuts talk to: the settings,
/// and one request at a time (engine, consent, steps, answer).
class App : public QObject
{
    Q_OBJECT
    Q_PROPERTY(Messages *messages READ messages CONSTANT)
    Q_PROPERTY(ModelList *models READ models CONSTANT)
    Q_PROPERTY(Provider provider READ provider WRITE setProvider NOTIFY choiceChanged)
    Q_PROPERTY(QString model READ model NOTIFY choiceChanged)
    /// The chosen model in a few words, for the window's title area.
    Q_PROPERTY(QString modelLabel READ modelLabel NOTIFY choiceChanged)
    Q_PROPERTY(bool keySaved READ keySaved NOTIFY keyChanged)
    Q_PROPERTY(QString keyMessage READ keyMessage NOTIFY keyChanged)
    /// Click and type for real. Off at every start of the app.
    Q_PROPERTY(bool acting READ acting WRITE setActing NOTIFY actingChanged)
    /// The last request was only planned, and Freefall could do it.
    Q_PROPERTY(bool canDoIt READ canDoIt NOTIFY stateChanged)
    /// What happens to a request now: only planned, or done.
    Q_PROPERTY(QString modeText READ modeText NOTIFY actingChanged)
    /// The window stays open while Freefall works, where the desktop allows it.
    Q_PROPERTY(bool stayOpen READ stayOpen WRITE setStayOpen NOTIFY stayOpenChanged)
    Q_PROPERTY(bool canStayOpen READ canStayOpen CONSTANT)
    /// The demo has no real screen, and without a stop shortcut nothing could
    /// stop Freefall while its window is out of the way.
    Q_PROPERTY(bool canAct READ canAct NOTIFY actingChanged)
    Q_PROPERTY(QString stopShortcut READ stopShortcut NOTIFY actingChanged)
    /// Who turns what the user says into text. Off until the user picks one.
    Q_PROPERTY(Voice voice READ voice WRITE setVoice NOTIFY voiceChanged)
    Q_PROPERTY(QString voiceModel READ voiceModel WRITE setVoiceModel NOTIFY voiceChanged)
    /// What the user speaks: a code such as "en", or "auto".
    Q_PROPERTY(QString language READ language WRITE setLanguage NOTIFY voiceChanged)
    /// The choices for it: `text` and `value`.
    Q_PROPERTY(QVariantList languages READ languages CONSTANT)
    /// Ask the model in a pause, so the first step is ready when the user lets go.
    Q_PROPERTY(bool prepareEarly READ prepareEarly WRITE setPrepareEarly NOTIFY voiceChanged)
    Q_PROPERTY(SpeechModel *speechModel READ speechModel CONSTANT)
    /// The model for clicking that Freefall can set up in Ollama, and which one.
    Q_PROPERTY(SpeechModel *screenModel READ screenModel CONSTANT)
    Q_PROPERTY(QString screenModelSpec READ screenModelSpec WRITE setScreenModelSpec NOTIFY choiceChanged)
    Q_PROPERTY(QString talkShortcut READ talkShortcut NOTIFY voiceChanged)
    /// The microphone is open.
    Q_PROPERTY(bool listening READ listening NOTIFY listeningChanged)
    /// It delivers sound: what the user says now is recorded.
    /// Hands-free: it listens for the next request after each one.
    Q_PROPERTY(bool handsFree READ handsFree NOTIFY listeningChanged)
    /// The microphone is open and nobody talks yet.
    Q_PROPERTY(bool waiting READ waiting NOTIFY signChanged)
    Q_PROPERTY(bool hearing READ hearing NOTIFY signChanged)
    Q_PROPERTY(qreal level READ level NOTIFY levelChanged)
    /// What the sign above all windows says; empty: no sign.
    Q_PROPERTY(QString signText READ signText NOTIFY signChanged)
    /// What the user said so far, when it is known while they talk.
    Q_PROPERTY(QString words READ words NOTIFY wordsChanged)
    /// The answer to a request spoken with the shortcut, shown above all
    /// windows instead of in Freefall's own. Empty: none.
    Q_PROPERTY(QString answer READ answer NOTIFY answerChanged)
    Q_PROPERTY(QString answerTo READ answerTo NOTIFY answerChanged)
    /// The answer is the model's own words, in Markdown.
    Q_PROPERTY(bool answerIsMarkdown READ answerIsMarkdown NOTIFY answerChanged)
    Q_PROPERTY(Drawings *drawings READ drawings CONSTANT)
    Q_PROPERTY(bool answerFailed READ answerFailed NOTIFY answerChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool askingConsent READ askingConsent NOTIFY stateChanged)
    Q_PROPERTY(bool confirming READ confirming NOTIFY stateChanged)
    /// What Freefall wants to do, while `confirming`.
    Q_PROPERTY(QString confirmText READ confirmText NOTIFY stateChanged)
    Q_PROPERTY(bool confirmTyping READ confirmTyping NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(QStringList recipients READ recipients NOTIFY recipientsChanged)

public:
    enum Provider { OpenRouter, Local, Demo };
    Q_ENUM(Provider)
    enum Voice { VoiceOff, VoiceOpenRouter, VoiceLocal };
    Q_ENUM(Voice)

    App(const QString &brain, const QString &client, KSharedConfig::Ptr config, QObject *parent = nullptr);

    Messages *messages();
    ModelList *models();
    Provider provider() const;
    void setProvider(Provider provider);
    QString model() const;
    QString modelLabel() const;
    bool keySaved() const;
    QString keyMessage() const;
    bool acting() const;
    void setActing(bool acting);
    bool canAct() const;
    /// Whether the request that runs or starts clicks and types.
    bool acts() const;
    bool canDoIt() const;
    QString modeText() const;
    /// Do what was only planned. `always`: and click and type from now on, or
    /// else for this request only.
    Q_INVOKABLE void doIt(bool always);
    bool stayOpen() const;
    void setStayOpen(bool stay);
    static bool canStayOpen();
    /// The desktop could not keep it out of the picture, so it hid.
    void couldNotStayOpen();
    QString stopShortcut() const;
    void setStopShortcut(const QString &keys);
    Voice voice() const;
    void setVoice(Voice voice);
    QString voiceModel() const;
    void setVoiceModel(const QString &spec);
    QString language() const;
    void setLanguage(const QString &code);
    QVariantList languages() const;
    bool prepareEarly() const;
    void setPrepareEarly(bool prepare);
    SpeechModel *speechModel();
    SpeechModel *screenModel();
    QString screenModelSpec() const;
    void setScreenModelSpec(const QString &spec);
    QString talkShortcut() const;
    void setTalkShortcut(const QString &keys);
    bool listening() const;
    bool handsFree() const;
    bool waiting() const;
    bool hearing() const;
    qreal level() const;
    QString signText() const;
    QString words() const;
    QString answer() const;
    QString answerTo() const;
    bool answerIsMarkdown() const;
    bool answerFailed() const;
    Drawings *drawings();
    /// Off where a window can't be see-through: the drawings' own would hide
    /// the whole screen.
    void setCanDraw(bool can);
    /// Several monitors: which one a request is about, by its corner.
    void setScreenPicker(std::function<std::optional<QPoint>()> picker);
    /// The next request asks again which monitors to share.
    Q_INVOKABLE void pickScreensAgain();
    Q_INVOKABLE bool severalScreens() const;
    /// The model's words for a label with Markdown.
    Q_INVOKABLE QString markdown(const QString &text) const;
    bool busy() const;
    bool askingConsent() const;
    bool confirming() const;
    QString confirmText() const;
    bool confirmTyping() const;
    QString status() const;
    QStringList recipients() const;

    Q_INVOKABLE void send(const QString &request);
    /// Push to talk: the microphone is open from one to the other. A short
    /// tap turns hands-free listening on, and the next one off.
    /// `fromWindow`: with the button in the window, which has to stay then.
    Q_INVOKABLE void startTalking(bool fromWindow = false);
    Q_INVOKABLE void stopTalking();
    /// The user is done with the answer, or wants it in the window.
    Q_INVOKABLE void closeAnswer(bool openWindow = false);
    Q_INVOKABLE void answerConsent(bool accept);
    Q_INVOKABLE void answerConfirm(bool approve, bool allowTyping = false);
    Q_INVOKABLE void chooseModel(const QString &spec);
    Q_INVOKABLE void loadModels();
    Q_INVOKABLE void saveKey(const QString &key);
    Q_INVOKABLE void removeKey();

public Q_SLOTS:
    void stop();

Q_SIGNALS:
    void choiceChanged();
    void keyChanged();
    void actingChanged();
    void stayOpenChanged();
    void voiceChanged();
    void listeningChanged();
    void levelChanged();
    void signChanged();
    void wordsChanged();
    void answerChanged();
    /// The drawings that follow are for this area of the desktop (the monitor
    /// that Freefall looks at), as `[x, y, w, h]`.
    void drawingOn(const QVariantList &screen);
    void stateChanged();
    void recipientsChanged();
    /// The request needs a setting first (a key, a model).
    void settingsNeeded();
    void showRequested();
    /// Freefall is about to look and act: its window must not be in the
    /// picture or take the clicks and keys.
    void hideRequested();

private:
    enum class State { Idle, Listening, Unlocking, Starting, Consent, Opening, Looking, Transcribing, Thinking, Confirm, Stopping };

    void setState(State state);
    /// A request as text, or as a recording.
    void begin(const QString &text, const QByteArray &recording);
    /// Get the key and the engine for the request that begins or is spoken now.
    void getReady();
    void finishTalking();
    /// Give the client what was recorded since the last time.
    void passSound();
    /// The part of `recording` that the client does not have yet.
    QByteArray rest(const QByteArray &recording) const;
    void setWords(const QString &words);
    /// Whether spoken requests can work; tells the user what is missing.
    bool voiceReady();
    void talkingStarted();
    void setHandsFree(bool on);
    /// Hands-free, and nothing else going on: open the microphone.
    void waitForTalk();
    void quietForLong();
    void endRequest();
    /// Keep how this request went, for "close it" or "the second one".
    void rememberRequest(const QString &outcome);
    void forgetRequests();
    bool looks() const;
    void closeMicrophone();
    void clientState(const QString &state);
    QString speechSpec(bool hasKey) const;
    QString timing() const;
    void needSetting(const QString &why);
    void startEngine(const QString &key);
    void startRun();
    /// Start the engine before it is needed, when that asks the user nothing.
    void warmUp();
    void warmUpSoon();
    void modelLoaded(double onCard);
    /// The brain's words for a recording without any talk, with a reason.
    QString nothingHeardWhy() const;
    void runEnded(const QString &outcome, const QString &message);
    void refuse(const QString &why);
    /// Tell the user how it went: above all windows when they used the
    /// shortcut, or else in the window.
    void report(int kind, const QString &text, const QString &detail = {});
    enum class AnswerKind { Plain, Markdown, Failed };
    void showAnswer(const QString &text, AnswerKind kind = AnswerKind::Plain);

    QString m_client;
    KSharedConfig::Ptr m_config;
    Engine m_engine;
    ClientRun m_run;
    KeyStore m_keys;
    Messages m_messages;
    ModelList m_models;
    SpeechModel m_speechModel;
    SpeechModel m_screenModel;
    Recorder m_recorder;
    Provider m_provider = OpenRouter;
    State m_state = State::Idle;
    Voice m_voice = VoiceOff;
    QString m_voiceModel;
    QString m_language;
    QString m_talkShortcut;
    bool m_handsFree = false;
    QTimer m_quiet; ///< hands-free ends by itself when nobody talks
    QElapsedTimer m_held; ///< since the talk key went down
    qint64 m_heldMs = 0;
    int m_releases = 0; ///< tells a release of the talk key from one that did not last
    int m_requests = 0; ///< tells a request from the one before it
    QString m_request; ///< waiting for the key or the engine
    QByteArray m_recording; ///< the same, for a spoken request
    qsizetype m_passed = 0; ///< how much of the recording the client has
    QString m_words;
    bool m_heardLive = false; ///< the words came while the user talked
    bool m_prepareEarly = true;
    bool m_spoken = false; ///< this request, and it is not text yet
    QString m_clientState; ///< what the client said while the user talked
    bool m_quietStop = false; ///< a tap on the talk key is no request to report on
    bool m_fromShortcut = false; ///< spoken with the shortcut: the answer goes above all windows
    QStringList m_replies; ///< of this request
    QStringList m_steps; ///< of this request, in words
    QString m_summary; ///< what the model says it did
    QString m_answer;
    QString m_answerTo;
    AnswerKind m_answerKind = AnswerKind::Plain;
    Drawings m_drawings;
    bool m_canDraw = true;
    std::function<std::optional<QPoint>()> m_screenPicker;
    std::optional<QPoint> m_screen; ///< the monitor asked for in this run
    bool m_pickScreens = false;
    struct Earlier {
        QString request;
        QString result;
        QElapsedTimer age;
    };
    QList<Earlier> m_earlier;
    QElapsedTimer m_clock; ///< since the user let go of the key or pressed Ask
    qint64 m_heardMs = 0;
    qint64 m_firstStepMs = 0;
    QString m_keyMessage;
    QStringList m_recipients;
    QString m_lastError;
    bool m_acting = false; ///< the switch
    bool m_runActs = false; ///< this request clicks and types
    bool m_actOnce = false; ///< the next one does, whatever the switch says
    QString m_plannedRequest; ///< the last one, when it was only planned
    QTimer m_warmUp;
    QString m_tooBig; ///< the local model the user was told is too big
    QString m_stopShortcut;
    QString m_confirmId;
    QString m_confirmText;
    bool m_confirmTyping = false;
    bool m_planned = false; ///< this request showed a step
    bool m_drew = false; ///< it drew on the screen
    bool m_answered = false; ///< it showed a step, a failed step or a reply
};
