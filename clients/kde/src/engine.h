#pragma once

#include <QProcess>
#include <QProcessEnvironment>
#include <QTimer>
#include <QUrl>

/// The brain this app starts: `freefall serve` on a free loopback port, with
/// one model, one speech-to-text and one key. It ends with the app (its stdin closes),
/// and a fresh token proves to the client that it is ours (owner.rs).
class Engine : public QObject
{
    Q_OBJECT

public:
    struct Choice {
        QString spec; ///< e.g. "openrouter:anthropic/claude-haiku-5.5"
        QString keyName; ///< the variable the key goes in; empty: no key
        QString key;
        QString speech = QStringLiteral("off"); ///< what turns recordings into text, e.g. "whisper:small"
        QString language = QStringLiteral("auto"); ///< what the user speaks, e.g. "en"
        bool prepareEarly = false; ///< ask the model in a pause, before the user is done talking
        bool operator==(const Choice &) const = default;
    };

    explicit Engine(const QString &program, QObject *parent = nullptr);
    ~Engine() override;

    /// Emits ready(): at once when the brain already runs with `choice`,
    /// after a start or restart otherwise. failed() says why not.
    void ensure(const Choice &choice);
    void stop();

    QString url() const;
    QString token() const;
    /// A local model is on its way into memory.
    bool loadsModel() const;

    /// This process's environment without any model key or owner token: what
    /// a child gets before the one key it needs is added.
    static QProcessEnvironment cleanEnvironment();
    /// The environment of the brain for `choice`.
    static QProcessEnvironment environment(const Choice &choice, const QString &token);

Q_SIGNALS:
    void ready();
    void failed(const QString &why);
    /// A local model is being loaded into memory. When it is there: how much
    /// of it is on the graphics card, 0 to 1 (1 also when nobody knows).
    void modelLoading();
    void modelLoaded(double onCard);

private:
    void modelState(const QByteArray &json);
    void start();
    void check();
    void fail(const QString &why);

    QString m_program;
    Choice m_choice;
    QProcess *m_process = nullptr;
    QTimer m_poll;
    int m_polls = 0;
    quint16 m_port = 0;
    QString m_token;
    QString m_lastError;
    bool m_listening = false; ///< it said so; the port opens a moment later
    bool m_ready = false;
    bool m_loadsModel = false;
};
