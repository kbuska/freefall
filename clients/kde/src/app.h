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
    Q_PROPERTY(bool busy READ busy NOTIFY stateChanged)
    Q_PROPERTY(bool askingConsent READ askingConsent NOTIFY stateChanged)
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
    bool busy() const;
    bool askingConsent() const;
    QString status() const;
    QStringList recipients() const;

    Q_INVOKABLE void send(const QString &request);
    Q_INVOKABLE void answerConsent(bool accept);
    Q_INVOKABLE void chooseModel(const QString &spec);
    Q_INVOKABLE void loadModels();
    Q_INVOKABLE void saveKey(const QString &key);
    Q_INVOKABLE void removeKey();

public Q_SLOTS:
    void stop();

Q_SIGNALS:
    void choiceChanged();
    void keyChanged();
    void stateChanged();
    void recipientsChanged();
    /// The request needs a setting first (a key, a model).
    void settingsNeeded();
    void showRequested();

private:
    enum class State { Idle, Unlocking, Starting, Consent, Opening, Looking, Thinking, Stopping };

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
    bool m_planned = false; ///< this request showed a step
    bool m_answered = false; ///< it showed a step, a failed step or a reply
};
