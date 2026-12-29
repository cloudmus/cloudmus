#pragma once

#include <QByteArray>
#include <QList>

#include <memory>
#include <optional>
#include <span>

#include "CalibrationCode.h"

namespace WebRemote {

constexpr double speakerVolumeGain(int percent)
{
    const double fraction = percent / 100.0;
    return fraction * fraction * fraction;
}

// What everyone plays during a calibration, all at once: a shaker that carries
// the speaker's code, and knocks on wood that tell the ear how near the end
// is, the higher the nearer. When all is done, a chord. Times are in seconds
// from the start.
class CalibrationSignal {
public:
    static constexpr int minWindows = 4;
    static constexpr int maxWindows = 8;
    // The anchor and the browser's playback clock need time to settle after
    // switching streams, and a Bluetooth speaker sleeps through the start.
    static constexpr double firstWindow = 5;
    // With what it takes the settings to have an effect.
    static constexpr double windowSpacing = CalibrationCode::windowSeconds + 2.6;
    // What must be left of the track after the signal: the player goes on to
    // the next one once this one is decoded, ahead of what is heard.
    static constexpr int marginMs = 2000;
    static constexpr double chordSeconds = 1.6;
    // A browser with a Bluetooth speaker can be late by over a second, while
    // the code tells it within its period.
    static constexpr double earliest = -0.5;

    struct Speaker {
        // Shift the source in the opposite direction to the browser's offset
        // so everyone starts together even at opposite slider limits.
        double sourceShiftSeconds = 0;
    };

    struct Arrival {
        std::optional<double> delayMs;
        std::optional<double> power;
        std::optional<double> signalDb;
        // Heard the same in each half of the window.
        bool steady = false;
        bool clipped = false;
        // How far it all went over what speakers and microphones still pass on
        // in proportion.
        double overDb = 0;
        // Something is there, too faint to be sure.
        bool doubtful = false;
        double peakDb = 0; // for the log
    };
    struct Detection {
        QList<Arrival> arrivals;
    };

    // The knocks' height, from 0 to `top`, and since when.
    struct Step {
        double from;
        int level;
    };
    class Melody {
    public:
        static constexpr int top = 8;
        Melody();
        int levelAt(double seconds) const;
        // One step a beat towards the level, from then on.
        void head(double from, int level);
        const QList<Step>& steps() const { return steps_; }

    private:
        QList<Step> steps_;
    };

    explicit CalibrationSignal(QList<Speaker> speakers);
    // Working out the codes for so many takes a second or so on a phone.
    // They are kept, so do it on another thread first.
    static void prepare(qsizetype speakers);
    static bool prepared(qsizetype speakers);
    // Up to the end of so many windows.
    static double duration(int windows);
    // Whether the speaker knocks then, as the ear has it.
    static bool sounds(qsizetype speaker, double seconds);

    // For mpv: the chord in place of what it plays, by the track's own time.
    static QByteArray playerChordFilter(double at);
    // Stereo, 16 bits. With `chordAt`, the chord there instead of all the rest.
    QByteArray pcm(qsizetype speaker, qint64 first, qint64 count, const Melody& melody,
        std::optional<double> chordAt = std::nullopt) const;

    // By a window at `from` of the signal and at `fromInRecording`, with the
    // corrections in effect by then: a positive one makes a speaker later.
    Detection detect(std::span<const float> samples, int sampleRate, double fromInRecording, double from,
        const QList<double>& correctionsMs) const;

    static constexpr double goodSignalDb = 12;
    static constexpr double fullSignalDb = 20;

    // One speaker's share, without the shift of its source.
    double value(qsizetype speaker, double seconds, const Melody& melody = {}) const;
    static double chord(double seconds);
    // Two notes, to hear that a speaker works; mono, 16 bits.
    static QByteArray testSound();

private:
    QList<Speaker> speakers_;
    std::shared_ptr<const CalibrationCode> code_;
};

} // namespace WebRemote
