#include "speechgate.h"

#include <algorithm>
#include <cmath>

namespace
{
constexpr int frameMs = 20;
constexpr double faintest = -52; // dB: quieter is never talk to this microphone
constexpr double lowestNoise = -70;
constexpr double above = 12; // dB over the noise is talk
constexpr double stillAbove = 8; // while talking, also the quiet end of a word
// The noise follows a quieter room at once and a louder one slowly. Slower
// still during talk: a fan that comes on ends up as noise, a sentence does not.
constexpr double risePerFrame = 3.0 * frameMs / 1000;
constexpr double riseTalking = 0.7 * frameMs / 1000;
constexpr int learnFrames = 10;

double decibels(const QByteArray &frame)
{
    const auto *samples = reinterpret_cast<const qint16 *>(frame.constData());
    const qsizetype count = frame.size() / qsizetype(sizeof(qint16));
    double sum = 0;
    for (qsizetype i = 0; i < count; ++i) {
        sum += double(samples[i]) * samples[i];
    }
    return sum > 0 ? 20 * std::log10(std::sqrt(sum / double(count)) / 32768.0) : -100;
}
}

SpeechGate::SpeechGate(int rate)
    : m_frameBytes(qsizetype(rate) * frameMs / 1000 * qsizetype(sizeof(qint16)))
{
}

bool SpeechGate::talking() const
{
    return m_talking;
}

SpeechGate::Event SpeechGate::feed(const QByteArray &pcm)
{
    m_rest += pcm;
    Event last = Nothing;
    qsizetype at = 0;
    for (; at + m_frameBytes <= m_rest.size(); at += m_frameBytes) {
        const Event event = frame(decibels(m_rest.sliced(at, m_frameBytes)));
        last = event == Nothing ? last : event;
    }
    m_rest.remove(0, at);
    return last;
}

SpeechGate::Event SpeechGate::frame(double level)
{
    if (level <= -100 && m_known == 0) {
        return Nothing; // the device is still waking up
    }
    level = std::max(level, lowestNoise);
    if (m_known < learnFrames) {
        // The quietest of the first moments, so talk right away is still heard.
        m_noise = m_known == 0 ? level : std::min(m_noise, level);
        ++m_known;
        return Nothing;
    }
    const bool loud = level > faintest && level > m_noise + (m_talking ? stillAbove : above);
    m_noise = level < m_noise ? level : std::min(level, m_noise + (m_talking || loud ? riseTalking : risePerFrame));
    if (!m_talking) {
        // Gaps between syllables count against it, a single knock is too short.
        m_loud = loud ? m_loud + 1 : std::max(0, m_loud - 1);
        if (m_loud * frameMs < startMs) {
            return Nothing;
        }
        m_talking = true;
        m_quiet = 0;
        return Started;
    }
    m_quiet = loud ? 0 : m_quiet + 1;
    if (m_quiet * frameMs < pauseMs) {
        return Nothing;
    }
    m_talking = false;
    m_loud = 0;
    return Ended;
}
