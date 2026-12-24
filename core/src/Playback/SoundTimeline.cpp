#include "SoundTimeline.h"

#include <algorithm>
#include <cmath>

namespace Playback {

namespace {

double seconds(AudiblePosition::Clock::duration duration) { return std::chrono::duration<double>(duration).count(); }

// Over this much time at essentially the same position, the device has
// stopped advancing. Short holds are normal for buffer-based clocks.
constexpr double kStationaryTolerance = 0.002;

} // namespace

double SoundTimeline::Anchor::positionAt(Clock::time_point time) const
{
    return at.positionSeconds + seconds(time - at.time) * rate;
}

SoundTimeline::SoundTimeline(double jumpThresholdSeconds)
    : jumpThreshold_(jumpThresholdSeconds)
{
}

void SoundTimeline::startAt(AudiblePosition reading, double rate)
{
    anchor_ = Anchor { reading, rate };
    last_ = reading;
    stationarySince_ = reading;
    outlierDirection_ = 0;
}

void SoundTimeline::clearObservationHistory()
{
    last_.reset();
    stationarySince_.reset();
    outlierDirection_ = 0;
    stalled_ = false;
}

void SoundTimeline::discontinuity()
{
    anchor_.reset();
    clearObservationHistory();
    rate_ = 1.0;
    ++revision_;
}

void SoundTimeline::setPaused(bool paused, Clock::time_point time)
{
    if (paused_ == paused)
        return;
    paused_ = paused;
    clearObservationHistory();
    if (paused && anchor_)
        anchor_ = Anchor { { anchor_->positionAt(time), time }, 0.0 };
    else
        anchor_.reset();
    ++revision_;
}

void SoundTimeline::observe(AudiblePosition reading)
{
    if (!std::isfinite(reading.positionSeconds) || (last_ && reading.time <= last_->time))
        return;
    if (!anchor_) {
        startAt(reading, paused_ ? 0.0 : rate_);
        return;
    }
    if (paused_)
        return;
    if (stalled_) {
        if (std::abs(reading.positionSeconds - anchor_->at.positionSeconds) > kStationaryTolerance) {
            stalled_ = false;
            ++revision_;
            startAt(reading, rate_);
        }
        return;
    }

    if (std::abs(reading.positionSeconds - stationarySince_->positionSeconds) > kStationaryTolerance)
        stationarySince_ = reading;
    if (seconds(reading.time - stationarySince_->time) >= jumpThreshold_) {
        stalled_ = true;
        ++revision_;
        startAt(reading, 0.0);
        return;
    }

    const double predicted = anchor_->positionAt(reading.time);
    const double error = reading.positionSeconds - predicted;
    const double dt = seconds(reading.time - last_->time);
    last_ = reading;
    if (std::abs(error) >= jumpThreshold_) {
        const int direction = error > 0 ? 1 : -1;
        if (outlierDirection_ == direction) {
            ++revision_;
            startAt(reading, rate_);
        } else {
            outlierDirection_ = direction;
        }
        return;
    }
    outlierDirection_ = 0;

    // A slow phase correction averages device jitter. The smaller integral
    // term learns hardware drift without deriving speed from noisy deltas.
    const double gain = -std::expm1(-std::min(dt, 0.25) / 3.0);
    rate_ = std::clamp(rate_ + gain * error / 20.0, 0.999, 1.001);
    anchor_ = Anchor { { predicted + gain * error, reading.time }, rate_ };
}

} // namespace Playback
