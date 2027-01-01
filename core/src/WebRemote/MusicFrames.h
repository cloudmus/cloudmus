#pragma once

#include <span>
#include <vector>

#include "Fourier.h"

namespace WebRemote {

// Overlapping stretches of a sound and their frequencies from the first to
// the last bin wanted; the other way it gives the sound back.
class MusicFrames {
public:
    MusicFrames(int size, int hop, int firstBin, int lastBin);

    int size() const { return size_; }
    int hop() const { return hop_; }
    int bins() const { return last_ - first_; }
    int firstBin() const { return first_; }
    int count(size_t samples) const { return samples < size_t(size_) ? 0 : int((samples - size_) / hop_) + 1; }
    // One after another, bins() of each.
    Bins split(std::span<const float> samples);
    std::vector<float> join(const Bins& frames, size_t samples);

private:
    int size_;
    int hop_;
    int first_;
    int last_;
    std::vector<float> window_;
    Fourier fourier_;
};

// The power around every bin, over about the width the ear tells apart.
class EarBands {
public:
    explicit EarBands(const MusicFrames& frames);
    void smooth(const Bin* frame, float* power) const;

private:
    struct Band {
        int first;
        std::vector<float> weights;
    };
    std::vector<Band> bands_;
};

} // namespace WebRemote
