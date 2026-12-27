#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <optional>

namespace Playback {

struct AudiblePosition {
    using Clock = std::chrono::steady_clock;
    double positionSeconds;
    Clock::time_point time;
};

// Relates PCM track position to the same monotonic clock used to sample
// AudioPlayer. The caller supplies observations and actual playback state
// transitions in order. There is no clock reading or polling here.
//
// An output that has just started tells its position wrongly for a while
// (Android's by tens of milliseconds, until its timestamps come in). So there is
// no anchor until the readings agree with each other, and for some seconds
// after that one that turns out to be off is put right at once.
class SoundTimeline {
public:
    using Clock = AudiblePosition::Clock;

    struct Anchor {
        AudiblePosition at;
        double rate; // track seconds per clock second; zero while stopped
        double positionAt(Clock::time_point time) const;
    };

    // Tolerates isolated buffer steps. A position error this large on two
    // consecutive readings in the same direction starts a new revision.
    // Explicitly signalled discontinuities take effect immediately.
    explicit SoundTimeline(double jumpThresholdSeconds = 0.080);

    void observe(AudiblePosition reading);
    void setPaused(bool paused, Clock::time_point time);
    // Call on a seek, track change or output reset, then supply the next
    // valid readings once the change actually takes effect.
    void discontinuity(bool continuousOutput = false);
    // Keep the clock and revision at a prepared track boundary.
    void advanceTrack(double trackSeconds);

    // None until the readings after a start have settled.
    const std::optional<Anchor>& anchor() const { return anchor_; }
    bool hasReadings() const { return last_.has_value(); }
    std::uint64_t revision() const { return revision_; }

private:
    void startAt(AudiblePosition reading, double rate);
    void clearObservationHistory();
    // Takes the reading in; the offset between the track and the clock the
    // last ones have in common, if they do.
    struct Agreement {
        double offsetSeconds;
        bool steady;
    };
    std::optional<Agreement> agreement(AudiblePosition reading);
    void settle(AudiblePosition reading);

    double jumpThreshold_;
    std::optional<Anchor> anchor_;
    std::optional<AudiblePosition> last_;
    std::optional<AudiblePosition> stationarySince_;
    std::deque<AudiblePosition> recent_; // only while settling and early on
    std::optional<Clock::time_point> firstReading_;
    std::optional<Clock::time_point> settledAt_;
    std::uint64_t revision_ = 0;
    int outlierDirection_ = 0;
    double rate_ = 1.0;
    bool paused_ = false;
    bool stalled_ = false;
    bool continuousOutput_ = false;
};

} // namespace Playback
