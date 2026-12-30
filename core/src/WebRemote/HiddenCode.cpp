#include "HiddenCode.h"

#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <numbers>

#include "MusicFrames.h"

namespace WebRemote {

namespace {

constexpr int kSize = 1024;
constexpr int kHop = kSize / 2;
constexpr int kFirstBin = HiddenCode::lowestHz * kSize / HiddenCode::rate + 1;
constexpr int kLastBin = HiddenCode::highestHz * kSize / HiddenCode::rate;
// Where the music starts anew it doesn't hide what came just before.
constexpr float kRise = 1.5f;
static_assert(HiddenCode::margin >= kSize + 2 * kHop);

std::uint64_t scrambled(std::uint64_t value)
{
    value += 0x9e3779b97f4a7c15;
    value = (value ^ (value >> 30)) * 0xbf58476d1ce4e5b9;
    value = (value ^ (value >> 27)) * 0x94d049bb133111eb;
    return value ^ (value >> 31);
}

std::int64_t floorDivided(std::int64_t value, std::int64_t by)
{
    return value / by - (value % by < 0);
}

const Bins& directions()
{
    static const Bins values = [] {
        Bins all(1024);
        for (size_t index = 0; index < all.size(); ++index)
            all[index] = Bin(std::polar(1.0, 2 * std::numbers::pi * double(index) / double(all.size())));
        return all;
    }();
    return values;
}

} // namespace

std::vector<float> HiddenCode::make(int speaker, std::int64_t first, std::span<const float> music)
{
    if (music.size() <= size_t(2 * margin))
        return {};
    const size_t count = music.size() - 2 * margin;
    MusicFrames frames(kSize, kHop, kFirstBin, kLastBin);
    const EarBands bands(frames);
    const int bins = frames.bins();
    // Frames are counted from the track's start, so that they are the same
    // whichever stretch is asked for.
    const std::int64_t from = floorDivided(first - kSize, kHop) + 1;
    const std::int64_t to = floorDivided(first + std::int64_t(count) - 1, kHop) + 1;
    const auto begin = size_t((from - 1) * kHop - (first - margin));
    const auto heard = frames.split(music.subspan(begin, size_t(to - from + 1) * kHop + kSize));
    std::vector<float> power(heard.size());
    for (size_t frame = 0; frame < heard.size() / bins; ++frame)
        bands.smooth(heard.data() + frame * bins, power.data() + frame * bins);

    Bins code(size_t(to - from) * bins);
    for (std::int64_t frame = from; frame < to; ++frame) {
        const auto* now = power.data() + size_t(frame - from + 1) * bins;
        auto* made = code.data() + size_t(frame - from) * bins;
        std::uint64_t random = scrambled(std::uint64_t(frame) * 64 + std::uint64_t(speaker));
        for (int bin = 0; bin < bins; ++bin) {
            if (bin % 6 == 0 && bin)
                random = scrambled(random);
            const float level = std::sqrt(std::min({ now[bin], now[bin - bins] * kRise * kRise, now[bin + bins] }));
            made[bin] = directions()[(random >> (bin % 6 * 10)) & 1023] * (level * std::numbers::sqrt2_v<float>);
        }
    }
    const size_t skipped = size_t(first - from * kHop);
    auto sound = frames.join(code, skipped + count);
    sound.erase(sound.begin(), sound.begin() + std::ptrdiff_t(skipped));
    return sound;
}

std::vector<float> HiddenCode::mixed(const QByteArray& stereo, const Weights& weights)
{
    std::vector<float> result(size_t(stereo.size()) / 4);
    for (size_t frame = 0; frame < result.size(); ++frame) {
        const auto* at = stereo.constData() + frame * 4;
        result[frame] = float((weights[0] * qFromLittleEndian<qint16>(at) + weights[1] * qFromLittleEndian<qint16>(at + 2)) / 32768);
    }
    return result;
}

QByteArray HiddenCode::under(
    const QByteArray& stereo, int speaker, std::int64_t first, const Weights& weights, double levelDb)
{
    QByteArray sound = stereo.mid(margin * 4, std::max<qsizetype>(0, stereo.size() - 2 * margin * 4));
    const double total = std::abs(weights[0]) + std::abs(weights[1]);
    if (total <= 0)
        return sound;
    const auto code = make(speaker, first, mixed(stereo, weights));
    const double gain = 32768 * std::pow(10, levelDb / 20) / total;
    for (size_t frame = 0; frame < code.size(); ++frame) {
        for (int channel = 0; channel < 2; ++channel) {
            // With the weight's sign, for the shares to add up in the speaker.
            const double sign = weights[channel] < 0 ? -1 : weights[channel] > 0 ? 1 : 0;
            auto* at = sound.data() + frame * 4 + channel * 2;
            const double value = qFromLittleEndian<qint16>(at) + sign * gain * code[frame];
            qToLittleEndian(qint16(std::lround(std::clamp(value, -32768.0, 32767.0))), at);
        }
    }
    return sound;
}

} // namespace WebRemote
