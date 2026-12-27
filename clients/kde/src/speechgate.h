#pragma once

#include <QByteArray>

/// Tells when someone starts and stops talking, by loudness against the
/// noise in the room. For hands-free listening: it decides what becomes a
/// request, so a click of the keyboard must not, and a pause for breath must
/// not end one.
class SpeechGate
{
public:
    enum Event { Nothing, Started, Ended };

    /// This much talk before Started, so the recording needs what came before.
    static constexpr int startMs = 300;
    /// This much quiet is the end of a request.
    static constexpr int pauseMs = 1200;

    explicit SpeechGate(int rate);

    /// PCM16, mono. The last thing that happened in `pcm`.
    Event feed(const QByteArray &pcm);
    bool talking() const;

private:
    Event frame(double level);

    qsizetype m_frameBytes;
    QByteArray m_rest;
    double m_noise = 0; ///< in dB, once m_known
    int m_known = 0; ///< frames of sound so far
    int m_loud = 0;
    int m_quiet = 0;
    bool m_talking = false;
};
