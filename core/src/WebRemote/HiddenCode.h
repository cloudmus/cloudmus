#pragma once

#include <QByteArray>

#include <array>
#include <cstdint>
#include <span>
#include <vector>

namespace WebRemote {

// A noise of a speaker's own that hides under its music: at every moment and
// frequency it's quieter than the music there by the same amount, so the ear
// doesn't make it out, while a long enough look at a recording does
// (HiddenCodeSearch). Whatever stretch of a track it's made for, it's the same.
class HiddenCode {
public:
    static constexpr int rate = 48000;
    static constexpr int lowestHz = 1000;
    static constexpr int highestHz = 9000;
    // So many samples of the music it needs on either side.
    static constexpr int margin = 2048;

    // For the track's samples from `first` on: `music` is what the speaker
    // plays then, with the margin before and after, silent beyond the track.
    // As loud as the music, for the caller to turn down.
    static std::vector<float> make(int speaker, std::int64_t first, std::span<const float> music);

    // How much of each channel a speaker plays, both of its own together.
    using Weights = std::array<double, 2>;
    // What it plays of stereo, 48 kHz, 16 bits.
    static std::vector<float> mixed(const QByteArray& stereo, const Weights& weights);
    // The sound with the code under it, for the speaker that plays the channels
    // by those weights: `stereo` has the margins, what is returned doesn't.
    static QByteArray under(
        const QByteArray& stereo, int speaker, std::int64_t first, const Weights& weights, double levelDb);
};

} // namespace WebRemote
