#include "recorder.h"

#include "applog.h"

#include <KLocalizedString>
#include <QAudioDevice>
#include <QAudioFormat>
#include <QAudioSource>
#include <QMediaDevices>

#include <algorithm>
#include <cmath>

namespace
{
constexpr int bufferSeconds = 5;
constexpr int headsetMs = 4000;
constexpr int beforeTalkMs = SpeechGate::startMs + 600; // kept while nobody talks
}

Recorder::Recorder(QObject *parent)
    : QObject(parent)
{
    m_limit.setSingleShot(true);
    m_limit.setInterval(maxSeconds * 1000);
    connect(&m_limit, &QTimer::timeout, this, &Recorder::full);
}

Recorder::~Recorder()
{
    close();
}

QString Recorder::start()
{
    discard();
    m_awake = false;
    m_hasSound = false;
    const QAudioDevice device = QMediaDevices::defaultAudioInput();
    if (device.isNull()) {
        return i18n("No microphone was found. Check System Settings > Sound.");
    }
    QAudioFormat format;
    format.setSampleRate(rate);
    format.setChannelCount(1);
    format.setSampleFormat(QAudioFormat::Int16);
    if (!device.isFormatSupported(format)) {
        return i18n("Freefall can't record from %1. Pick another microphone in System Settings > Sound.", device.description());
    }
    m_headset = isBluetooth(device.id());
    AppLog::write("microphone", QStringLiteral("open: ") + device.description() + (m_headset ? QStringLiteral(" (Bluetooth)") : QString()));
    m_source = std::make_unique<QAudioSource>(device, format);
    // Room for what arrives while the window hides and the client starts: a
    // full buffer throws the user's first words away.
    m_source->setBufferSize(qsizetype(rate) * qsizetype(sizeof(qint16)) * bufferSeconds);
    m_started.start();
    m_input = m_source->start();
    if (!m_input || m_source->error() != QAudio::NoError) {
        close();
        return i18n("The microphone could not be opened.");
    }
    connect(m_input, &QIODevice::readyRead, this, &Recorder::read);
    connect(
        m_source.get(),
        &QAudioSource::stateChanged,
        this,
        [this](QAudio::State state) {
            if (state == QAudio::StoppedState) {
                discard();
                Q_EMIT failed(i18n("The microphone stopped working."));
            }
        },
        Qt::QueuedConnection); // discard() deletes the sender
    m_limit.start();
    return {};
}

QString Recorder::startWaiting()
{
    const QString why = start();
    if (why.isEmpty()) {
        m_gate.emplace(rate);
        m_talked = false;
        m_limit.stop(); // it counts from the first word
    }
    return why;
}

QByteArray Recorder::stop()
{
    if (m_input) {
        read();
    }
    m_missedMs = m_gate ? 0 : std::max<qint64>(0, m_started.elapsed() - m_pcm.size() * 1000 / (qsizetype(rate) * qsizetype(sizeof(qint16))));
    AppLog::write("microphone", QStringLiteral("recorded %1 ms, missed %2 ms, %3").arg(m_pcm.size() * 1000 / (qsizetype(rate) * qsizetype(sizeof(qint16)))).arg(m_missedMs).arg(m_hasSound ? QStringLiteral("with sound") : QStringLiteral("silent")));
    close();
    return std::exchange(m_pcm, {});
}

void Recorder::discard()
{
    close();
    m_pcm.clear();
}

bool Recorder::isRecording() const
{
    return m_source != nullptr;
}

bool Recorder::isAwake() const
{
    return m_awake;
}

bool Recorder::hasSound() const
{
    return m_hasSound;
}

bool Recorder::isHeadset() const
{
    return m_headset;
}

bool Recorder::isBluetooth(const QByteArray &id)
{
    return id.contains("bluez"); // PipeWire's and PulseAudio's names for them
}

QByteArray Recorder::soFar() const
{
    return m_pcm;
}

qint64 Recorder::missedMs() const
{
    return m_missedMs;
}

void Recorder::warmUp()
{
    (void)QMediaDevices::defaultAudioInput();
}

qreal Recorder::level() const
{
    return m_level;
}

qreal Recorder::levelOf(const QByteArray &pcm)
{
    const auto *samples = reinterpret_cast<const qint16 *>(pcm.constData());
    const qsizetype count = pcm.size() / qsizetype(sizeof(qint16));
    if (count == 0) {
        return 0;
    }
    double sum = 0;
    for (qsizetype i = 0; i < count; ++i) {
        sum += double(samples[i]) * samples[i];
    }
    const double rms = std::sqrt(sum / double(count)) / 32768.0;
    // -60 dB (a quiet room) to 0 dB: loudness is heard on this scale.
    return rms > 0 ? std::clamp(1.0 + 20.0 * std::log10(rms) / 60.0, 0.0, 1.0) : 0;
}

void Recorder::read()
{
    const QByteArray chunk = m_input->readAll();
    const qsizetype room = qsizetype(maxSeconds) * rate * qsizetype(sizeof(qint16)) - m_pcm.size();
    m_pcm += chunk.first(std::min(chunk.size(), room));
    m_level = levelOf(chunk);
    Q_EMIT levelChanged();
    // A device that is waking up sends exact silence at first. So does one
    // with a noise filter in a quiet room, so a second of it is enough. A
    // headset can take longer than that.
    const int silentMs = m_headset ? headsetMs : 1000;
    m_hasSound = m_hasSound || std::any_of(chunk.cbegin(), chunk.cend(), [](char byte) {
                     return byte != 0;
                 });
    if (!m_awake && (m_hasSound || m_pcm.size() >= qsizetype(rate) * 2 * silentMs / 1000 || (m_gate && m_started.hasExpired(silentMs)))) {
        m_awake = true;
        Q_EMIT awake();
    }
    if (!m_gate) {
        return;
    }
    const auto event = m_gate->feed(chunk);
    if (!m_talked && event == SpeechGate::Nothing) {
        m_pcm = m_pcm.last(std::min(m_pcm.size(), qsizetype(rate) * 2 * beforeTalkMs / 1000));
    } else if (event == SpeechGate::Started) {
        m_talked = true;
        m_limit.start();
        Q_EMIT talkStarted();
    } else if (event == SpeechGate::Ended) {
        Q_EMIT talkEnded();
    }
}

void Recorder::close()
{
    m_limit.stop();
    m_gate.reset();
    if (m_source) {
        m_source->disconnect(this);
        m_input = nullptr;
        m_source->stop();
        m_source.reset();
    }
    m_level = 0;
}
