#include "DeliveryLoad.h"

#include "PcmDecoder.h"

#include <algorithm>
#include <cmath>

namespace WebRemote {

void DeliveryLoad::report(const DeliveryReport& report, Clock::time_point time)
{
    prune(time);
    if (!lastReportTime_ || *lastReportTime_ + window < time) {
        highLoad_ = false;
        highSince_.reset();
    }
    lastReportTime_ = time;
    bufferMs_ = std::max(0, report.bufferMs);

    const qint64 misses = std::max<qint64>(0, report.misses);
    // First report sets the baseline; a smaller count means the page started anew.
    if (lastMisses_ && misses > *lastMisses_)
        losses_.push_back({ time, misses - *lastMisses_ });
    lastMisses_ = misses;

    if (report.tookMs) {
        deliveries_.push_back({
            time,
            std::max(0, *report.tookMs),
            std::max<qint64>(0, report.gotFrames),
            std::max<qint64>(0, report.bytes),
        });
    }
    updateStrain(computePercent(), time);
}

std::optional<DeliveryLoad::State> DeliveryLoad::state(Clock::time_point time)
{
    prune(time);
    if (!lastReportTime_ || *lastReportTime_ + window < time) {
        highLoad_ = false;
        highSince_.reset();
        return std::nullopt;
    }

    const int percent = computePercent();
    updateStrain(percent, time);

    double mbps = 0;
    if (!deliveries_.empty()) {
        qint64 bytes = 0;
        for (const auto& delivery : deliveries_)
            bytes += delivery.bytes;
        const auto start = deliveries_.front().time - std::chrono::milliseconds(deliveries_.front().tookMs);
        const double seconds
            = std::clamp(std::chrono::duration<double>(time - start).count(), 1.0, double(window.count()));
        mbps = double(bytes) * 8.0 / (seconds * 1'000'000.0);
    }

    qint64 missed = 0;
    for (const auto& loss : losses_)
        missed += loss.count;
    const bool losing = missed > 0;

    return State { percent, mbps, losing, highLoad_, bufferMs_, missed };
}

void DeliveryLoad::prune(Clock::time_point time)
{
    while (!deliveries_.empty() && deliveries_.front().time + window < time)
        deliveries_.pop_front();
    while (!losses_.empty() && losses_.front().time + window < time)
        losses_.pop_front();
}

int DeliveryLoad::computePercent() const
{
    if (deliveries_.empty())
        return 0;
    qint64 tookMs = 0;
    qint64 gotFrames = 0;
    for (const auto& delivery : deliveries_) {
        tookMs += delivery.tookMs;
        gotFrames += delivery.gotFrames;
    }
    if (gotFrames <= 0)
        return 100;
    const double soundMs = double(gotFrames) * 1000.0 / Playback::PcmDecoder::sampleRate;
    return std::clamp(int(std::lround(double(tookMs) * 100.0 / soundMs)), 0, 100);
}

void DeliveryLoad::updateStrain(int percent, Clock::time_point time)
{
    if (percent < strainedEnterPercent)
        highSince_.reset();
    else if (!highSince_)
        highSince_ = time;
    if (highSince_ && time - *highSince_ >= strainedAfter)
        highLoad_ = true;
    else if (percent < strainedLeavePercent)
        highLoad_ = false;
}

} // namespace WebRemote
