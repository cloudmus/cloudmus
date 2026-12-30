#pragma once

#include <atomic>
#include <optional>
#include <span>
#include <vector>

namespace WebRemote {

// Finds the speakers' hidden codes (HiddenCode) in a recording of the music.
// The music is known, so it's taken out first: it's what the codes hide under.
class HiddenCodeSearch {
public:
    static constexpr int rate = 48000;

    struct Speaker {
        // As it comes out of the speaker, on the recording's time and as long:
        // what is looked for is how much later the microphone hears it.
        std::vector<float> music;
        std::vector<float> code;
        // How much later than the first speaker it was last time: of two ways
        // the sound comes, the same one.
        std::optional<double> before = std::nullopt;
    };
    struct Options {
        // How late or early it's looked for: a Bluetooth speaker's delay may
        // jump by some 100 ms.
        double reachSeconds = 0.12;
        // Over so long a stretch the way from the speaker to the microphone
        // counts as unchanged, clocks included.
        double steadySeconds = 3;
        // The room's echoes of the music that are taken out, as well.
        double echoSeconds = 0.107;
        double early = 0.03; // the music may come this much before expected
        // A speaker's clock against what is believed of it.
        double clockPpm = 320;
        double sure = 7.5;
        bool takeMusicOut = true;
        // Set by another thread, the rest isn't wanted any more.
        const std::atomic_bool* stop = nullptr;
    };
    struct Found {
        double lateSeconds = 0; // in the middle of the recording
        double certainty = 0; // of the peak: chance alone gives up to 6
        double driftPpm = 0;
        bool sure = false;
    };
    struct Result {
        std::vector<Found> speakers;
        double musicOutDb = 0; // how much quieter it got without the music
        std::vector<float> rest; // the recording without the music
    };

    // How much later than played the music as a whole is heard, up to so much
    // either way: where to look for the codes at all.
    static double arrival(std::span<const float> recording, std::span<const float> music, double reachSeconds);

    // Where a speaker plays that is further off than look() reaches: its music,
    // not taken out, stands out in the rest. Whose it is only the code can tell.
    static Found farOff(std::span<const float> rest, std::span<const float> music, double beyondSeconds,
        double reachSeconds, const Options& options);

    // By how much each speaker's clock is off what is believed of it, ppm: above
    // zero, its music is heard later and later. It has to be made up for before
    // look(): over a few seconds even that keeps the music from being taken out.
    static std::vector<double> drifts(
        std::span<const float> recording, const std::vector<std::vector<float>>& music, const Options& options);

    static Result look(std::span<const float> recording, const std::vector<Speaker>& speakers, const Options& options);
};

} // namespace WebRemote
