#pragma once

#include <QJsonObject>
#include <QPoint>
#include <QProcess>
#include <QStringList>

#include <optional>

/// One request: a `freefall-linux app` process and its JSON lines
/// (clients/core/src/applink.rs). This class only passes them on; the client
/// decides what is captured, sent and planned.
class ClientRun : public QObject
{
    Q_OBJECT

public:
    struct Options {
        QString program;
        QString brainUrl;
        QString token;
        bool draw = true; ///< the app shows drawings on the screen
        bool fakeScreen = false;
        std::optional<QPoint> screen = std::nullopt; ///< look at the monitor with this corner; empty: there is only one
        bool pickScreens = false; ///< ask again which monitors to share
        int maxWidth = 0; ///< 0: the client's default
        bool act = false; ///< click and type for real, not only plan
    };

    explicit ClientRun(QObject *parent = nullptr);
    ~ClientRun() override;

    /// The request as text, or as a recording (Recorder::rate) when it is spoken.
    void start(const Options &options, const QString &text, const QByteArray &recording = {});
    /// The same in two parts: the client gets ready while the user talks, and
    /// sends nothing of the screen before request().
    /// With `early`, the brain sees the screen meanwhile, for a first step that
    /// is ready sooner. It still does nothing before request().
    void prepare(const Options &options, bool early = false);
    /// The next part of the recording, between prepare() and request(), which
    /// then takes the rest of it.
    void sound(const QByteArray &part);
    void request(const QString &text, const QByteArray &recording = {});
    /// Earlier requests and how they went, for the requests from now on.
    void setEarlier(const QString &earlier);
    void answerConsent(bool accept);
    void answerConfirm(const QString &id, bool approve, bool allowTyping);
    /// Asks the client to stop, and ends it when it does not answer (a
    /// screen-share dialog is open, say).
    void stop();
    bool isRunning() const;

    /// The flags for `options`. The request is not among them: other users
    /// can read a command line.
    static QStringList arguments(const Options &options);

Q_SIGNALS:
    void session(const QStringList &recipients, const QString &provider);
    void stateChanged(const QString &state);
    /// What the user said so far, while they talk.
    void words(const QString &text);
    /// What the recording said. `live`: it was heard while they talked.
    void heard(const QString &text, bool live);
    void step(const QString &line, bool ok, const QString &error);
    /// The user must answer before `summary` runs. `typing`: it types text
    /// into a field that nothing could read, maybe a password field.
    void confirmNeeded(const QString &id, const QString &summary, bool typing);
    void said(const QString &text);
    void note(const QString &text);
    void errorReported(const QString &message);
    /// What the model says it did, before a run ends well. Not every model does.
    void summarized(const QString &text);
    /// The corner of the monitor it looks at, after a request for one.
    void looksAt(const QPoint &corner);
    /// Something to draw on the screen, or to erase from it (drawing.h).
    void drawn(const QVariantMap &drawing);
    /// Once per run, last.
    void ended(const QString &outcome, const QString &message);

private:
    void launch(const Options &options);
    void send(const QJsonObject &control);
    void handle(const QJsonObject &event);
    void finish(const QString &outcome, const QString &message);

    QProcess *m_process = nullptr;
    QString m_earlier;
    bool m_stopping = false;
};
