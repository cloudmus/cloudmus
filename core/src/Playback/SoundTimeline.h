#pragma once

#include <chrono>
#include <cstdint>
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
    // valid reading once the change actually takes effect.
    void discontinuity();

    const std::optional<Anchor>& anchor() const { return anchor_; }
    std::uint64_t revision() const { return revision_; }

private:
    void startAt(AudiblePosition reading, double rate);
    void clearObservationHistory();

    double jumpThreshold_;
    std::optional<Anchor> anchor_;
    std::optional<AudiblePosition> last_;
    std::optional<AudiblePosition> stationarySince_;
    std::uint64_t revision_ = 0;
    int outlierDirection_ = 0;
    double rate_ = 1.0;
    bool paused_ = false;
    bool stalled_ = false;
};

} // namespace Playback
