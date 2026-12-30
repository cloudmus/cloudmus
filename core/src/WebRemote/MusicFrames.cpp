#include "MusicFrames.h"

#include <algorithm>
#include <cmath>
#include <numbers>

namespace WebRemote {

MusicFrames::MusicFrames(int size, int hop, int firstBin, int lastBin)
    : size_(size)
    , hop_(hop)
    , first_(firstBin)
    , last_(lastBin)
    , window_(size)
    , fourier_(size)
{
    for (int index = 0; index < size; ++index)
        window_[index] = float(std::sin(std::numbers::pi * (index + 0.5) / size));
}

Bins MusicFrames::split(std::span<const float> samples)
{
    const int frames = count(samples.size());
    Bins result(size_t(frames) * bins());
    Bins pair(size_);
    // Two real sounds go through one transform.
    for (int frame = 0; frame < frames; frame += 2) {
        const auto* one = samples.data() + size_t(frame) * hop_;
        const bool both = frame + 1 < frames;
        for (int index = 0; index < size_; ++index)
            pair[index] = { one[index] * window_[index], both ? one[index + hop_] * window_[index] : 0 };
        fourier_(pair, false);
        for (int bin = first_; bin < last_; ++bin) {
            const auto here = pair[bin];
            const auto mirrored = std::conj(pair[size_ - bin]);
            result[size_t(frame) * bins() + bin - first_] = (here + mirrored) * 0.5f;
            if (both)
                result[size_t(frame + 1) * bins() + bin - first_] = (here - mirrored) * Bin(0, -0.5f);
        }
    }
    return result;
}

std::vector<float> MusicFrames::join(const Bins& frames, size_t samples)
{
    std::vector<float> result(samples);
    const int total = int(frames.size() / bins());
    // The windows of the frames over a sample, squared, add up to this.
    const float scale = float(hop_) / (size_ / 2.f) / float(size_);
    Bins pair(size_);
    for (int frame = 0; frame < total; frame += 2) {
        const bool both = frame + 1 < total;
        std::fill(pair.begin(), pair.end(), Bin());
        for (int bin = first_; bin < last_; ++bin) {
            const auto one = frames[size_t(frame) * bins() + bin - first_];
            const auto two = both ? frames[size_t(frame + 1) * bins() + bin - first_] : Bin();
            pair[bin] = one + Bin(0, 1) * two;
            pair[size_ - bin] = std::conj(one) + Bin(0, 1) * std::conj(two);
        }
        fourier_(pair, true);
        const size_t at = size_t(frame) * hop_;
        for (int index = 0; index < size_; ++index) {
            if (at + index < samples)
                result[at + index] += pair[index].real() * window_[index] * scale;
            if (both && at + hop_ + index < samples)
                result[at + hop_ + index] += pair[index].imag() * window_[index] * scale;
        }
    }
    return result;
}

EarBands::EarBands(const MusicFrames& frames)
{
    constexpr double kShare = 0.12; // of its frequency
    constexpr double kLeastBins = 1.5;
    constexpr double kReach = 2.5;
    for (int bin = 0; bin < frames.bins(); ++bin) {
        const double width = std::max(kLeastBins, kShare * (frames.firstBin() + bin));
        const int first = std::max(0, bin - int(kReach * width));
        const int last = std::min(frames.bins(), bin + int(kReach * width) + 1);
        Band band { first, {} };
        double sum = 0;
        for (int other = first; other < last; ++other) {
            const double weight = std::exp(-0.5 * std::pow((other - bin) / width, 2));
            sum += weight;
            band.weights.push_back(float(weight));
        }
        for (auto& weight : band.weights)
            weight = float(weight / sum);
        bands_.push_back(std::move(band));
    }
}

void EarBands::smooth(const Bin* frame, float* power) const
{
    thread_local std::vector<float> each;
    each.resize(bands_.size());
    for (size_t bin = 0; bin < bands_.size(); ++bin)
        each[bin] = std::norm(frame[bin]);
    for (size_t bin = 0; bin < bands_.size(); ++bin) {
        const auto& band = bands_[bin];
        float sum = 0;
        for (size_t index = 0; index < band.weights.size(); ++index)
            sum += band.weights[index] * each[band.first + index];
        power[bin] = sum;
    }
}

} // namespace WebRemote
