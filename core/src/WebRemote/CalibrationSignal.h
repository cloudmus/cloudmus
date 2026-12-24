#pragma once

#include <QByteArray>
#include <QList>

#include <array>
#include <limits>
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
    static constexpr int rounds = 3;
    static constexpr double chirpSeconds = 0.1;

    struct Speaker {
        // Shift the source in the opposite direction to the browser's offset
        // so adjacent speakers keep their slots even at opposite slider limits.
        double sourceShiftSeconds = 0;
    };

    struct Arrival {
        std::array<std::optional<double>, rounds> delayMs;
        std::array<std::optional<double>, rounds> power;
        // The chirp over the room's noise; none where it isn't heard.
        std::array<std::optional<double>, rounds> signalDb;
    };

    struct Detection {
        QList<Arrival> arrivals;
        bool clipped = false;
    };

    struct VolumeMatch {
        // None for a speaker whose level can't be told: it's left as it is.
        QList<std::optional<int>> volumes;
        QList<qsizetype> quiet;
        QList<qsizetype> uneven;
    };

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

    explicit CalibrationSignal(QList<Speaker> speakers);
    double duration() const;
    double slot(qsizetype speaker, int round) const;
    QByteArray playerFilter(double trackStart) const;
    QByteArray pcm(qsizetype speaker, qint64 trackStart, qint64 first, qint64 count) const;
    // Of a recording still going on, only the chirps that are over: `chirps`
    // of them, in the order they sound.
    Detection detect(std::span<const float> samples, int sampleRate, double startInRecording,
        int chirps = std::numeric_limits<int>::max()) const;
    int chirpsHeardBy(double seconds) const;

    // The typical round's, 0 for a speaker that isn't heard. From goodSignalDb
    // on its loudness and delay are measured well.
    static constexpr double goodSignalDb = 12;
    static double signalOverNoise(const Arrival& arrival, int finishedRounds = rounds);

    static double chirp(double seconds);
    static Measurement measure(const Arrival& arrival, const Arrival* reference = nullptr);
    static std::optional<VolumeMatch> matchVolumes(const Detection& detection);

private:
    QList<Speaker> speakers_;
};

} // namespace WebRemote
