#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QObject>
#include <QTimer>

#include <memory>
#include <optional>

#include "speechgate.h"

class QAudioSource;
class QIODevice;

/// The microphone for push to talk. It is open only between start() and
/// stop() or discard(), and the recording stays in memory.
class Recorder : public QObject
{
    Q_OBJECT

public:
    /// What the brain takes: PCM16, mono (media.rs, AUDIO_RATE).
    static constexpr int rate = 24000;
    /// The brain transcribes at most this much at a time (MAX_TALK_S).
    static constexpr int maxSeconds = 120;

    explicit Recorder(QObject *parent = nullptr);
    ~Recorder() override;

    /// Why the microphone cannot be used, or empty: it records.
    QString start();
    /// The same without a key: it keeps only the last moment until someone
    /// talks, and tells when they start and stop.
    QString startWaiting();
    /// Closes the microphone and returns what it recorded.
    QByteArray stop();
    void discard();
    bool isRecording() const;
    /// The device is awake: what the user says now is recorded.
    bool isAwake() const;
    /// It delivered something else than exact silence.
    bool hasSound() const;
    /// What it recorded until now.
    QByteArray soFar() const;
    /// How much of the time since start() is missing from the recording that
    /// stop() returned: the device was still waking up.
    qint64 missedMs() const;
    /// A Bluetooth headset: it changes from playing to its microphone first,
    /// which takes seconds, and sends silence meanwhile.
    bool isHeadset() const;
    /// How loud it is right now, 0 to 1.
    qreal level() const;

    /// Loads the audio system, which takes a moment the first time. The
    /// microphone stays closed.
    static void warmUp();
    static qreal levelOf(const QByteArray &pcm);
    static bool isBluetooth(const QByteArray &id);

Q_SIGNALS:
    /// There is more sound.
    void levelChanged();
    void awake();
    /// After startWaiting(). What was said just before is in the recording.
    void talkStarted();
    void talkEnded();
    /// maxSeconds are over; the owner calls stop().
    void full();
    /// The microphone went away. Nothing is kept.
    void failed(const QString &why);

private:
    void read();
    void close();

    std::unique_ptr<QAudioSource> m_source;
    QIODevice *m_input = nullptr; ///< owned by m_source
    QByteArray m_pcm;
    QTimer m_limit;
    qreal m_level = 0;
    QElapsedTimer m_started;
    qint64 m_missedMs = 0;
    bool m_awake = false;
    bool m_headset = false;
    bool m_hasSound = false;
    std::optional<SpeechGate> m_gate; ///< after startWaiting()
    bool m_talked = false; ///< the gate opened: the recording is a request
};
