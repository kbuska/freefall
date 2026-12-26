#pragma once

#include "clientrun.h"
#include "engine.h"
#include "keystore.h"
#include "messages.h"
#include "modellist.h"

#include <KSharedConfig>
#include <QObject>
#include <QStringList>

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
    /// The demo has no real screen, and without a stop shortcut nothing could
    /// stop Freefall while its window is out of the way.
    Q_PROPERTY(bool canAct READ canAct NOTIFY actingChanged)
    Q_PROPERTY(QString stopShortcut READ stopShortcut NOTIFY actingChanged)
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
    QString stopShortcut() const;
    void setStopShortcut(const QString &keys);
    bool busy() const;
    bool askingConsent() const;
    bool confirming() const;
    QString confirmText() const;
    bool confirmTyping() const;
    QString status() const;
    QStringList recipients() const;

    Q_INVOKABLE void send(const QString &request);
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
    void stateChanged();
    void recipientsChanged();
    /// The request needs a setting first (a key, a model).
    void settingsNeeded();
    void showRequested();
    /// Freefall is about to look and act: its window must not be in the
    /// picture or take the clicks and keys.
    void hideRequested();

private:
    enum class State { Idle, Unlocking, Starting, Consent, Opening, Looking, Thinking, Confirm, Stopping };

    void setState(State state);
    void needSetting(const QString &why);
    void startEngine(const QString &key);
    void startRun();
    void runEnded(const QString &outcome, const QString &message);
    void refuse(const QString &why);

    QString m_client;
    KSharedConfig::Ptr m_config;
    Engine m_engine;
    ClientRun m_run;
    KeyStore m_keys;
    Messages m_messages;
    ModelList m_models;
    Provider m_provider = OpenRouter;
    State m_state = State::Idle;
    QString m_request; ///< waiting for the key or the engine
    QString m_keyMessage;
    QStringList m_recipients;
    QString m_lastError;
    bool m_acting = false; ///< the switch
    bool m_runActs = false; ///< this request clicks and types
    QString m_stopShortcut;
    QString m_confirmId;
    QString m_confirmText;
    bool m_confirmTyping = false;
    bool m_planned = false; ///< this request showed a step
    bool m_answered = false; ///< it showed a step, a failed step or a reply
};
