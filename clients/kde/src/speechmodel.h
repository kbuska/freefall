#pragma once

#include <QObject>
#include <QProcess>

/// A model on this computer: whether it is there, its download and its
/// removal, through `freefall speech-model` (Whisper) or `freefall local-model`
/// (Holo in Ollama), which speak the same short lines. The brain checks every
/// file against its pinned hash.
class SpeechModel : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY changed)
    Q_PROPERTY(bool downloading READ downloading NOTIFY changed)
    Q_PROPERTY(qreal progress READ progress NOTIFY changed)
    Q_PROPERTY(QString problem READ problem NOTIFY changed)

public:
    /// `program` is the brain's freefall command, `command` its part for this
    /// kind of model.
    explicit SpeechModel(const QString &program, const QString &command = QStringLiteral("speech-model"), QObject *parent = nullptr);
    ~SpeechModel() override;

    QString spec() const;
    void setSpec(const QString &spec);

    bool ready() const;
    bool downloading() const;
    qreal progress() const; ///< 0 to 1
    QString problem() const;

    /// Asks the brain whether the model is there.
    Q_INVOKABLE void check();
    Q_INVOKABLE void download();
    Q_INVOKABLE void cancel();
    Q_INVOKABLE void remove();

Q_SIGNALS:
    void changed();
    /// download() is done and the model is ready.
    void installed();

private:
    void run(const QString &action);
    void read(const QString &line);
    void end();

    QString m_program;
    QString m_command;
    QString m_spec;
    QString m_action;
    QString m_problem;
    QProcess *m_process = nullptr;
    qreal m_progress = 0;
    bool m_ready = false;
};
