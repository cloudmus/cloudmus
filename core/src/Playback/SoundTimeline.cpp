#include "SoundTimeline.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace Playback {

namespace {

double seconds(AudiblePosition::Clock::duration duration) { return std::chrono::duration<double>(duration).count(); }

// Over this much time at essentially the same position, the device has
// stopped advancing. Short holds are normal for buffer-based clocks.
constexpr double kStationaryTolerance = 0.002;

// Readings are compared over this much time, one half of it with the other.
constexpr double kSettleWindow = 0.3;
constexpr double kContinuousSettleWindow = 0.12;
constexpr double kSettleTolerance = 0.004;
// Never quite steady: good enough then, unless it doesn't advance as it should.
constexpr double kSettleTimeout = 1.2;
constexpr double kRoughTolerance = 0.04;
// How long after settling a wrong start is still put right at once, and from
// what error on: a new start is heard as a short gap.
constexpr double kEarlySeconds = 8;
constexpr double kEarlyShift = 0.008;

double median(std::vector<double> values)
{
    const auto middle = values.begin() + std::ptrdiff_t(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}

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
    recent_.clear();
}

void SoundTimeline::clearObservationHistory()
{
    last_.reset();
    stationarySince_.reset();
    outlierDirection_ = 0;
    stalled_ = false;
    recent_.clear();
    firstReading_.reset();
    settledAt_.reset();
}

std::optional<SoundTimeline::Agreement> SoundTimeline::agreement(AudiblePosition reading)
{
    const double window = continuousOutput_ ? kContinuousSettleWindow : kSettleWindow;
    recent_.push_back(reading);
    while (seconds(reading.time - recent_.front().time) > window)
        recent_.pop_front();
    if (recent_.size() < 6 || seconds(reading.time - recent_.front().time) < window * 0.8)
        return std::nullopt;
    // Relative to this reading, for the numbers to stay small.
    std::vector<double> offsets;
    for (const auto& one : recent_)
        offsets.push_back(one.positionSeconds - reading.positionSeconds + seconds(reading.time - one.time) * rate_);
    const auto half = offsets.begin() + std::ptrdiff_t(offsets.size() / 2);
    const double apart = std::abs(median({ offsets.begin(), half }) - median({ half, offsets.end() }));
    const double waited = seconds(reading.time - firstReading_.value_or(reading.time));
    if (apart > (waited < kSettleTimeout ? kSettleTolerance : kRoughTolerance))
        return std::nullopt;
    return Agreement { median(offsets), apart <= kSettleTolerance };
}

void SoundTimeline::settle(AudiblePosition reading)
{
    if (!firstReading_)
        firstReading_ = reading.time;
    last_ = reading;
    if (const auto agreed = agreement(reading)) {
        startAt({ reading.positionSeconds + agreed->offsetSeconds, reading.time }, rate_);
        settledAt_ = reading.time;
    }
}

void SoundTimeline::discontinuity(bool continuousOutput)
{
    continuousOutput_ = continuousOutput;
    anchor_.reset();
    clearObservationHistory();
    rate_ = 1.0;
    ++revision_;
}

void SoundTimeline::advanceTrack(double trackSeconds)
{
    if (anchor_)
        anchor_->at.positionSeconds -= trackSeconds;
    clearObservationHistory();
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
    if (paused_) {
        if (!anchor_)
            startAt(reading, 0.0);
        return;
    }
    if (!anchor_) {
        settle(reading);
        return;
    }
    if (stalled_) {
        if (std::abs(reading.positionSeconds - anchor_->at.positionSeconds) > kStationaryTolerance) {
            // It starts anew, and has to settle again.
            clearObservationHistory();
            anchor_.reset();
            ++revision_;
            settle(reading);
        }
        return;
    }

    if (!last_) {
        last_ = reading;
        stationarySince_ = reading;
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
            // By two readings only: the next ones have their say as after a start.
            settledAt_ = reading.time;
        } else {
            outlierDirection_ = direction;
        }
        return;
    }
    outlierDirection_ = 0;

    const double age = settledAt_ ? seconds(reading.time - *settledAt_) : kEarlySeconds;
    if (age < kEarlySeconds) {
        const auto agreed = agreement(reading);
        const double shift = agreed ? reading.positionSeconds + agreed->offsetSeconds - predicted : 0;
        if (agreed && agreed->steady && std::abs(shift) >= kEarlyShift) {
            ++revision_;
            startAt({ predicted + shift, reading.time }, rate_);
            return;
        }
    }

    // A slow phase correction averages device jitter. The smaller integral
    // term learns hardware drift without deriving speed from noisy deltas.
    const double gain = -std::expm1(-std::min(dt, 0.25) / 3.0);
    rate_ = std::clamp(rate_ + gain * error / 20.0, 0.999, 1.001);
    anchor_ = Anchor { { predicted + gain * error, reading.time }, rate_ };
}

} // namespace Playback
