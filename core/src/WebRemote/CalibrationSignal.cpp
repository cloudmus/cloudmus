#include "CalibrationSignal.h"

#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <complex>
#include <limits>
#include <numbers>
#include <vector>

#include "PcmDecoder.h"

namespace WebRemote {

namespace {

// The anchor and the browser's playback clock need time to settle after
// switching streams and waking audio outputs.
constexpr double kFirstSlot = 6;
constexpr double kSpacing = 1.2;
constexpr double kTail = 1.2;
constexpr std::array kWakeTimes { 1.35, 2.7, 4.65 };
constexpr double kWakeGain = 0.2;
constexpr double kGain = 0.23;
constexpr double kStartHz = 1000;
constexpr double kSweepHzPerSecond = 50000;
constexpr double kMaximumSpreadMs = 4;
constexpr double kMaximumLevelSpreadDb = 3;
constexpr double kMaximumTrimReductionDb = 12;
constexpr double kQuietToleranceDb = 0.5;

QByteArray number(double value) { return QByteArray::number(value, 'f', 9); }

QByteArray expression(double start, double level)
{
    const auto time = "(t-" + number(start) + ")";
    return "if(between(" + time + ",0," + number(CalibrationSignal::chirpSeconds) + ")," + number(level * kGain)
        + "*pow(sin(PI*" + time + "/" + number(CalibrationSignal::chirpSeconds) + "),2)*sin(2*PI*" + time + "*("
        + number(kStartHz) + "+" + number(kSweepHzPerSecond / 2) + "*" + time + ")),0)";
}

using Bin = std::complex<float>;

void transform(std::vector<Bin>& bins, bool inverse)
{
    const auto size = bins.size();
    for (size_t index = 1, reversed = 0; index < size; ++index) {
        auto bit = size / 2;
        for (; reversed & bit; bit >>= 1)
            reversed ^= bit;
        reversed ^= bit;
        if (index < reversed)
            std::swap(bins[index], bins[reversed]);
    }
    for (size_t width = 2; width <= size; width *= 2) {
        const auto angle = float(2 * std::numbers::pi / double(width)) * (inverse ? 1 : -1);
        for (size_t bin = 0; bin < width / 2; ++bin) {
            const auto rotation = std::polar(1.f, angle * float(bin));
            for (size_t index = bin; index < size; index += width) {
                const auto left = bins[index];
                const auto right = rotation * bins[index + width / 2];
                bins[index] = left + right;
                bins[index + width / 2] = left - right;
            }
        }
    }
}

std::optional<double> firstPeak(const std::vector<Bin>& correlation, int count, int rate)
{
    const auto magnitude = [&](int index) { return std::abs(correlation[index].real()); };
    std::vector<float> background;
    float strongest = 0;
    for (int index = 0; index < count; ++index) {
        const float value = magnitude(index);
        strongest = std::max(strongest, value);
        if (index % (rate / 1000) == 0)
            background.push_back(value);
    }
    auto middle = background.begin() + background.size() / 2;
    std::nth_element(background.begin(), middle, background.end());
    // A short spike of correlation can be the first arrival even if most
    // energy comes back later from the room. The peak floor bounds sidelobes.
    const float threshold = std::max({ *middle * 12, strongest * 0.035f, 0.000001f });
    for (int index = 1; index < count - 1; ++index) {
        if (magnitude(index) < threshold)
            continue;
        int peak = index;
        const int end = std::min(count - 1, index + rate / 1200);
        for (int next = index + 1; next < end; ++next) {
            if (magnitude(next) > magnitude(peak))
                peak = next;
        }
        const double l = magnitude(peak - 1);
        const double m = magnitude(peak);
        const double r = magnitude(peak + 1);
        const double curvature = 2 * m - l - r;
        return peak + (curvature > 0 ? std::clamp(0.5 * (r - l) / curvature, -0.5, 0.5) : 0);
    }
    return std::nullopt;
}

// The chirp's energy with the early room reflections, in arbitrary units. It's
// taken from the correlation rather than from the samples: that leaves out
// whatever isn't the chirp, and a fan or the street is often louder than a
// quiet speaker.
struct ChirpPower {
    double power;
    double signalDb;
};
std::optional<ChirpPower> chirpPower(const std::vector<Bin>& correlation, int count, double peak, int rate)
{
    const auto energy = [&](int first, int length) {
        double sum = 0;
        for (int index = first; index < first + length; ++index)
            sum += double(correlation[index].real()) * correlation[index].real();
        return sum;
    };
    const int start = std::max(0, int(peak) - rate / 1000);
    const int length = std::min(count - start, rate / 20);
    // The noise's share: from just before the arrival, or once the room is still.
    const int gap = rate / 100;
    const int before = start - gap - length;
    const int after = start + length + rate / 5;
    if (before < 0 && after + length > count)
        return std::nullopt;
    const double noise = energy(before >= 0 ? before : after, length);
    const double signal = energy(start, length) - noise;
    // Below 3 dB it may as well be the noise itself.
    if (signal <= 2 * noise)
        return std::nullopt;
    return ChirpPower { signal, 10 * std::log10(signal / std::max(noise, signal * 1e-6)) };
}

// The typical one of the rounds, as long as another agrees with it: a single
// noise in the room doesn't spoil the rest.
std::optional<double> steadyAmplitude(const CalibrationSignal::Arrival& arrival)
{
    QList<double> levels;
    for (const auto& power : arrival.power) {
        if (power && *power > 0)
            levels.append(10 * std::log10(*power));
    }
    if (levels.size() < 2)
        return std::nullopt;
    std::sort(levels.begin(), levels.end());
    double closest = levels[1] - levels[0];
    double level = (levels[0] + levels[1]) / 2;
    if (levels.size() > 2) {
        closest = std::min(closest, levels[2] - levels[1]);
        level = levels[1];
    }
    return closest <= kMaximumLevelSpreadDb ? std::optional(std::pow(10, level / 20)) : std::nullopt;
}

} // namespace

CalibrationSignal::CalibrationSignal(QList<Speaker> speakers)
    : speakers_(std::move(speakers))
{
}

double CalibrationSignal::slot(qsizetype speaker, int round) const
{
    return kFirstSlot + kSpacing * double(round * speakers_.size() + speaker);
}

double CalibrationSignal::duration() const { return slot(speakers_.size() - 1, rounds - 1) + kTail; }

double CalibrationSignal::chirp(double seconds)
{
    if (seconds < 0 || seconds >= chirpSeconds)
        return 0;
    const double edge = std::sin(std::numbers::pi * seconds / chirpSeconds);
    return kGain * edge * edge
        * std::sin(2 * std::numbers::pi * seconds * (kStartHz + kSweepHzPerSecond / 2 * seconds));
}

QByteArray CalibrationSignal::playerFilter(double trackStart) const
{
    // lavfi sees the original track timestamps, including after an exact
    // seek. A single expression is broadcast to both channels by aeval.
    QByteArray signal;
    for (const double wake : kWakeTimes)
        signal += expression(trackStart + wake, kWakeGain) + '+';
    for (int round = 0; round < rounds; ++round)
        signal += expression(trackStart + slot(0, round), 1) + '+';
    signal += '0';
    // Keep common playback rates. A low-rate source needs resampling before
    // aeval, otherwise its Nyquist limit would truncate the chirp.
    return "lavfi=[aformat=sample_rates=48000|44100|32000|24000|22050|16000|88200|96000|176400|192000"
           ":channel_layouts=stereo,aeval=exprs='"
        + signal + "':c=stereo]";
}

QByteArray CalibrationSignal::pcm(qsizetype speaker, qint64 trackStart, qint64 first, qint64 count) const
{
    constexpr int rate = Playback::PcmDecoder::sampleRate;
    QByteArray output(count * 4, '\0');
    const auto pulse = [&](double seconds, double gain) {
        const double start = trackStart + (seconds + speakers_[speaker].sourceShiftSeconds) * rate;
        const auto begin = std::max(first, qint64(std::ceil(start)));
        const auto end = std::min(first + count, qint64(std::ceil(start + chirpSeconds * rate)));
        for (auto frame = begin; frame < end; ++frame) {
            const auto sample = qint16(std::lround(32767 * gain * chirp((frame - start) / rate)));
            auto* bytes = output.data() + (frame - first) * 4;
            qToLittleEndian(sample, bytes);
            qToLittleEndian(sample, bytes + 2);
        }
    };
    for (const double wake : kWakeTimes)
        pulse(wake, kWakeGain);
    for (int round = 0; round < rounds; ++round)
        pulse(slot(speaker, round), 1);
    return output;
}

CalibrationSignal::Detection CalibrationSignal::detect(
    std::span<const float> samples, int rate, double startInRecording, int chirps) const
{
    Detection result { QList<Arrival>(speakers_.size()) };
    auto& arrivals = result.arrivals;
    if (rate < 16000 || rate > 192000)
        return result;

    // Windows stay within a slot. Center guest windows on the observed host
    // timing for their round to cancel the input's unknown fixed latency.
    constexpr double radius = 0.575;
    const int searchFrames = int(std::ceil(2 * radius * rate)) + 1;
    const int referenceFrames = int(std::ceil(chirpSeconds * rate));
    size_t size = 1;
    while (size < size_t(searchFrames + referenceFrames - 1))
        size *= 2;
    std::vector<Bin> reference(size);
    for (int index = 0; index < referenceFrames; ++index)
        reference[index] = float(chirp(double(index) / rate));
    transform(reference, false);

    std::vector<Bin> recording(size);
    for (int round = 0; round < rounds; ++round) {
        for (qsizetype speaker = 0; speaker < speakers_.size(); ++speaker) {
            if (round * speakers_.size() + speaker >= chirps)
                return result;
            const auto hostDelay = arrivals[0].delayMs[round];
            if (speaker && !hostDelay)
                break;
            const double expected = (startInRecording + slot(speaker, round)) * rate;
            const double center = expected + hostDelay.value_or(0) * rate / 1000;
            const auto begin = std::max<qint64>(0, std::llround(center - radius * rate));
            const auto end = std::min<qint64>(samples.size(), std::llround(center + radius * rate) + referenceFrames);
            const auto count = int(end - begin) - referenceFrames + 1;
            if (count < 3)
                continue;

            std::fill(recording.begin(), recording.end(), Bin());
            std::copy_n(samples.begin() + begin, end - begin, recording.begin());
            transform(recording, false);
            for (size_t index = 0; index < size; ++index)
                recording[index] *= std::conj(reference[index]);
            transform(recording, true);
            if (const auto peak = firstPeak(recording, count, rate)) {
                const double onset = begin + *peak;
                arrivals[speaker].delayMs[round] = (onset - expected) * 1000 / rate;
                if (const auto power = chirpPower(recording, count, *peak, rate)) {
                    arrivals[speaker].power[round] = power->power;
                    arrivals[speaker].signalDb[round] = power->signalDb;
                }
                // A clap between the chirps does no harm.
                const auto first = samples.begin() + std::clamp<qint64>(std::llround(onset), 0, samples.size());
                const auto last = first + std::min<qint64>(samples.end() - first, referenceFrames);
                result.clipped |= std::any_of(first, last, [](float sample) { return std::abs(sample) >= 0.998f; });
            }
        }
    }
    return result;
}

int CalibrationSignal::chirpsHeardBy(double seconds) const
{
    // Until right before the next one: an output may be late by nearly as much.
    const int over = int(std::floor((seconds - kFirstSlot) / kSpacing));
    return std::clamp(over, 0, int(rounds * speakers_.size()));
}

double CalibrationSignal::signalOverNoise(const Arrival& arrival, int finishedRounds)
{
    std::array<double, rounds> levels { };
    for (int round = 0; round < finishedRounds; ++round)
        levels[round] = std::max(0.0, arrival.signalDb[round].value_or(0));
    std::sort(levels.begin(), levels.begin() + finishedRounds);
    return finishedRounds ? levels[finishedRounds / 2] : 0;
}

CalibrationSignal::Measurement CalibrationSignal::measure(const Arrival& arrival, const Arrival* reference)
{
    std::array<double, rounds> differences;
    for (int round = 0; round < rounds; ++round) {
        if (!arrival.delayMs[round] || (reference && !reference->delayMs[round]))
            return { Quality::NotHeard };
        differences[round] = *arrival.delayMs[round] - (reference ? *reference->delayMs[round] : 0);
    }
    std::ranges::sort(differences);
    const auto spread = differences.back() - differences.front();
    return { spread > kMaximumSpreadMs ? Quality::Unsteady : Quality::Stable, differences[1], spread };
}

std::optional<CalibrationSignal::VolumeMatch> CalibrationSignal::matchVolumes(const Detection& detection)
{
    if (detection.clipped || detection.arrivals.size() < 2)
        return std::nullopt;

    QList<std::optional<double>> amplitudes;
    double weakest = std::numeric_limits<double>::max();
    double strongest = 0;
    int measured = 0;
    for (const auto& arrival : detection.arrivals) {
        const auto amplitude = steadyAmplitude(arrival);
        amplitudes.append(amplitude);
        if (!amplitude)
            continue;
        ++measured;
        weakest = std::min(weakest, *amplitude);
        strongest = std::max(strongest, *amplitude);
    }

    // Three powers of the slider fraction give the gain, so a limit in dB
    // becomes a limit in slider points before rounding to a whole trim.
    const int minimum = int(std::ceil(100 * std::pow(10.0, -kMaximumTrimReductionDb / 60)));
    const double target = std::max(weakest, strongest * speakerVolumeGain(minimum));

    VolumeMatch result;
    for (qsizetype index = 0; index < amplitudes.size(); ++index) {
        if (measured < 2 || !amplitudes[index]) {
            result.volumes.append(std::nullopt);
            if (!amplitudes[index])
                result.uneven.append(index);
            continue;
        }
        const double ratio = target / *amplitudes[index];
        const int volume = int(std::lround(100 * std::cbrt(std::min(1.0, ratio))));
        result.volumes.append(volume);
        if (20 * std::log10(ratio) > kQuietToleranceDb)
            result.quiet.append(index);
    }
    return result;
}

} // namespace WebRemote
