#pragma once

#include <optional>
#include <span>
#include <vector>

namespace WebRemote {

// What tells the speakers apart when they all play at once: each has
// frequencies of its own, strewn over 1.5 to 9 kHz, and a share is left to
// nobody, to measure the noise by. The sound repeats every two seconds, so
// its frequencies stay apart however late a speaker is, and shifting their
// phases puts it into the strokes of a shaker without giving that up.
class CalibrationCode {
public:
    static constexpr int rate = 48000;
    static constexpr int periodSeconds = 2;
    static constexpr int periodFrames = rate * periodSeconds;
    static constexpr int windowPeriods = 2;
    static constexpr double windowSeconds = periodSeconds * windowPeriods;
    // The lowest of the code's frequencies; whatever else sounds stays below.
    static constexpr int lowestHz = 1500;
    static constexpr int highestHz = 9000;
    // Of a sound() at most, in units of its mean level.
    static constexpr double maximumPeak = 6;

    explicit CalibrationCode(int speakers);
    int speakers() const { return int(sounds_.size()); }
    // One period, with a mean level of 1.
    const std::vector<float>& sound(int speaker) const { return sounds_[speaker]; }

    struct Found {
        double lateSeconds = 0; // of the first arrival, within the period
        double peakDb = 0; // of the strongest over the usual level
        double power = 0; // the mean square of the speaker's sound in the recording
        double noisePower = 0; // of what the noise puts on the same frequencies
        bool steady = false; // each period by itself tells the same
    };
    // By a recording that starts at `from`, in seconds, while everyone is
    // playing steadily. None if there isn't enough of it.
    std::optional<std::vector<Found>> find(std::span<const float> recording, int recordingRate, double from) const;

    // Below this a peak may be the noise's own.
    static constexpr double surePeakDb = 19.5;

private:
    std::vector<int> owners_; // by frequency; speakers() stands for nobody
    std::vector<std::vector<float>> sounds_;
};

} // namespace WebRemote
