#pragma once

#include <QByteArray>
#include <QList>

#include <array>
#include <optional>
#include <span>

namespace WebRemote {

constexpr double speakerVolumeGain(int percent)
{
    const double fraction = percent / 100.0;
    return fraction * fraction * fraction;
}

class CalibrationSignal {
public:
    static constexpr int minRounds = 4;
    static constexpr int maxRounds = 8;
    // What must be left of the track after the signal: the player goes on to
    // the next one once this one is decoded, ahead of what is heard.
    static constexpr int marginMs = 2000;
    static constexpr double chirpSeconds = 0.05;
    static constexpr double strikeSeconds = 1;
    static constexpr double chordSeconds = 1.6;

    struct Speaker {
        // Shift the source in the opposite direction to the browser's offset
        // so adjacent speakers keep their slots even at opposite slider limits.
        double sourceShiftSeconds = 0;
    };

    struct Arrival {
        std::array<std::optional<double>, maxRounds> delayMs;
        std::array<std::optional<double>, maxRounds> power;
        std::array<std::optional<double>, maxRounds> signalDb;
        std::array<bool, maxRounds> clipped {};
        // How far it went over what speakers and microphones still pass on
        // in proportion.
        std::array<double, maxRounds> overDb {};
        // Something strong came when it could have, too blurred to be sure.
        std::array<bool, maxRounds> doubtful {};
        // For the log, when it isn't found: the strongest there was instead.
        std::array<std::optional<double>, maxRounds> strayMs;
        std::array<double, maxRounds> strayLevel {};
    };

    struct Detection {
        QList<Arrival> arrivals;
    };

    // A positive correction makes a strike later. An unset entry skips a
    // round in which the new settings were still taking effect.
    using Corrections = QList<std::array<std::optional<double>, maxRounds>>;

    enum class Quality {
        Stable,
        NotHeard,
        Unsteady
    };
    struct Measurement {
        Quality quality;
        double delayMs = 0;
        double spreadMs = 0;
    };

    CalibrationSignal(QList<Speaker> speakers, int rounds);
    int rounds() const { return rounds_; }
    double duration() const;
    double slot(qsizetype speaker, int round) const;
    // Whether the speaker is heard then, seconds from the start: a note is over
    // for the ear before it is for the samples.
    bool sounds(qsizetype speaker, double seconds) const;
    double roundReadyAt(int round, const Corrections& corrections) const;
    QByteArray playerFilter(double trackStart) const;
    // With `chordAt`, seconds from trackStart, the chord there instead of the strikes.
    QByteArray pcm(qsizetype speaker, qint64 trackStart, qint64 first, qint64 count,
        std::optional<double> chordAt = std::nullopt) const;
    static QByteArray playerChordFilter(double trackSeconds);
    Detection detect(std::span<const float> samples, int sampleRate, double startInRecording,
        const Corrections& corrections = {}, int completedRounds = maxRounds) const;

    static constexpr double goodSignalDb = 12;
    static constexpr double fullSignalDb = 20;

    // The player's (the first speaker's) rises and the guests' fall, so a
    // guest that is late isn't taken for the player.
    static double chirp(double seconds, qsizetype speaker = 0);
    double strike(double seconds, qsizetype speaker, int round) const;
    // All speakers together, once they are in step.
    static double chord(double seconds);
    static Measurement measure(const Arrival& arrival, const Arrival* reference = nullptr);

private:
    QList<Speaker> speakers_;
    int rounds_;
};

} // namespace WebRemote
