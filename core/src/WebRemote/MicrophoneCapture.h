#pragma once

#include <QString>
#include <QVariantList>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>
#include <vector>

#include "SoundTimeline.h"

namespace WebRemote {

// What a microphone's meter shows by the peaks taken from it: 0 to 1, by
// decibels, up at once and back slowly.
class MicrophoneMeter {
public:
    void add(float peak)
    {
        constexpr double floorDb = -60;
        constexpr double fall = 0.12;
        const double now = peak > 0 ? std::clamp(1 - 20 * std::log10(double(peak)) / floorDb, 0.0, 1.0) : 0;
        level_ = std::max(now, level_ - fall);
    }
    void reset() { level_ = 0; }
    double level() const { return level_; }

private:
    double level_ = 0;
};

class MicrophoneCapture {
public:
    struct Recording {
        std::vector<float> samples;
        Playback::SoundTimeline::Clock::time_point firstSample;
        int sampleRate = 0;
        bool interrupted = false;
    };

    virtual ~MicrophoneCapture() = default;
    virtual QVariantList devices() = 0;
    virtual bool requiresPermission() const { return false; }
    virtual QString start(const QString& id, double maximumSeconds) = 0;
    virtual bool interrupted() const = 0;
    // The largest sample since the last call, 1 at full scale.
    virtual float takePeak() = 0;
    // A copy of what there is so far.
    virtual Recording recorded() const = 0;
    virtual Recording stop() = 0;

    // What only the platform's own code can tell; Android has to give it.
    struct Access {
        // devices(), each with its `nativeId` too.
        std::function<QVariantList()> inputs;
        // The error to fail with at once, empty when recording is possible.
        std::function<QString()> refusal;
    };
    // Null where there's no way to record.
    static std::unique_ptr<MicrophoneCapture> create(Access access = { });
};

} // namespace WebRemote
