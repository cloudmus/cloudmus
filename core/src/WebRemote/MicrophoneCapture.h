#pragma once

#include <QString>
#include <QVariantList>

#include <functional>
#include <memory>
#include <vector>

#include "SoundTimeline.h"

namespace WebRemote {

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
