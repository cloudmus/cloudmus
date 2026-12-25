#include "CalibrationSignal.h"

#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <vector>

#include "PcmDecoder.h"

namespace WebRemote {

namespace {

// The anchor and the browser's playback clock need time to settle after
// switching streams and waking audio outputs.
constexpr double kFirstSlot = 6;
// Changing the spacing separates a late neighbour from a speaker whose own
// lateness stays the same. The first round has only the slots to go on.
constexpr std::array kSpacing { 1.65, 1.2, 1.35, 1.5, 1.25, 1.4, 1.55, 1.3 };
constexpr double kRoundGap = 3.2;
// A browser with a Bluetooth speaker can be late by most of a second.
constexpr double kEarliest = -0.8;
constexpr double kLatest = 1.6;
constexpr double kEarliestAlone = -0.5;
constexpr double kLatestAlone = 1.2;
constexpr double kCell = 0.01;
constexpr double kSharpness = 5;
constexpr std::array kWakeTimes { 1.35, 2.7, 4.65 };
constexpr double kWakeGain = 0.2;
constexpr double kSweepGain = 0.16;
constexpr double kStartHz = 1000;
constexpr double kSweepHzPerSecond = 100000;
constexpr std::array kNoteHz { 440.0, 698.46, 659.26, 523.25, 587.33 };
constexpr double kNoteGain = 0.24;
constexpr double kOctaveShare = 0.35;
constexpr double kNoteAttackSeconds = 0.004;
constexpr double kNoteDecaySeconds = 0.18;
constexpr double kNoteTailSeconds = 0.05;
constexpr double kMaximumSpreadMs = 4;
constexpr int kMeasuredRounds = 4;

QByteArray number(double value) { return QByteArray::number(value, 'f', 9); }

QByteArray sweepExpression(const QByteArray& time, double level)
{
    return "if(between(" + time + ",0," + number(CalibrationSignal::chirpSeconds) + ")," + number(level * kSweepGain)
        + "*pow(sin(PI*" + time + "/" + number(CalibrationSignal::chirpSeconds) + "),2)*sin(2*PI*" + time + "*("
        + number(kStartHz) + "+" + number(kSweepHzPerSecond / 2) + "*" + time + ")),0)";
}

QByteArray noteExpression(const QByteArray& time, double hz)
{
    const auto phase = "(2*PI*" + number(hz) + "*" + time + ")";
    return "if(between(" + time + ",0," + number(CalibrationSignal::strikeSeconds) + "),"
        "(0.5-0.5*cos(PI*min(1," + time + "/" + number(kNoteAttackSeconds) + ")))"
        "*min(1,(" + number(CalibrationSignal::strikeSeconds) + "-" + time + ")/" + number(kNoteTailSeconds) + ")"
        "*" + number(kNoteGain) + "*exp(-" + time + "/" + number(kNoteDecaySeconds) + ")"
        "*(sin(" + phase + ")+" + number(kOctaveShare) + "*exp(-" + time + "/" + number(kNoteDecaySeconds)
        + ")*sin(2*" + phase + ")),0)";
}

double noteFrequency(qsizetype speaker, int round, qsizetype speakers)
{
    return kNoteHz[(round * speakers + speaker) % kNoteHz.size()];
}

struct Bin {
    float real;
    float imaginary;
};

void transform(std::vector<Bin>& values, const std::vector<Bin>& roots, bool inverse)
{
    const auto size = values.size();
    auto* bins = values.data();
    const auto* rotations = roots.data();
    for (size_t index = 1, reversed = 0; index < size; ++index) {
        auto bit = size / 2;
        for (; reversed & bit; bit >>= 1)
            reversed ^= bit;
        reversed ^= bit;
        if (index < reversed)
            std::swap(bins[index], bins[reversed]);
    }
    for (size_t width = 2; width <= size; width *= 2) {
        const auto half = width / 2;
        for (size_t bin = 0; bin < half; ++bin) {
            const auto rotation = rotations[bin * (size / width)];
            const float imaginary = inverse ? rotation.imaginary : -rotation.imaginary;
            for (size_t index = bin; index < size; index += width) {
                const auto left = bins[index];
                const auto operand = bins[index + half];
                const float real = rotation.real * operand.real - imaginary * operand.imaginary;
                const float imag = rotation.real * operand.imaginary + imaginary * operand.real;
                bins[index] = { left.real + real, left.imaginary + imag };
                bins[index + half] = { left.real - real, left.imaginary - imag };
            }
        }
    }
}

// Around the place where the speaker's chirps were found: [first, last).
std::optional<double> firstPeak(const std::vector<Bin>& correlation, int count, int first, int last, int rate)
{
    const auto magnitude = [&](int index) { return std::abs(correlation[index].real); };
    std::vector<float> background;
    float strongest = 0;
    double energy = 0;
    first = std::max(1, first);
    last = std::min(count - 1, last);
    if (first >= last)
        return std::nullopt;
    for (int index = 0; index < count; ++index) {
        const float value = magnitude(index);
        if (index >= first && index < last) {
            strongest = std::max(strongest, value);
            energy += double(value) * value;
        }
        if (index % (rate / 1000) == 0)
            background.push_back(value);
    }
    // The chirp itself gives a narrow peak. What one of the other kind leaves
    // here is as long as the two together.
    if (strongest < kSharpness * std::sqrt(energy / (last - first)))
        return std::nullopt;
    auto middle = background.begin() + background.size() / 2;
    std::nth_element(background.begin(), middle, background.end());
    // A short spike of correlation can be the first arrival even if most
    // energy comes back later from the room. The peak floor bounds sidelobes.
    const float threshold = std::max({ *middle * 12, strongest * 0.035f, 0.000001f });
    for (int index = first; index < last; ++index) {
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
            sum += double(correlation[index].real) * correlation[index].real;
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

} // namespace

CalibrationSignal::CalibrationSignal(QList<Speaker> speakers, int rounds)
    : speakers_(std::move(speakers))
    , rounds_(std::clamp(rounds, 1, maxRounds))
{
}

double CalibrationSignal::slot(qsizetype speaker, int round) const
{
    double seconds = kFirstSlot + kSpacing[round] * double(speaker);
    for (int before = 0; before < round; ++before)
        seconds += kSpacing[before] * double(speakers_.size() - 1) + kRoundGap;
    return seconds;
}

double CalibrationSignal::duration() const
{
    double end = slot(speakers_.size() - 1, rounds_ - 1) + kLatest;
    for (qsizetype index = 0; index < speakers_.size(); ++index)
        end = std::max(end, slot(index, rounds_ - 1) + speakers_[index].sourceShiftSeconds);
    return end + strikeSeconds;
}

double CalibrationSignal::roundReadyAt(int round, const Corrections& corrections) const
{
    double last = slot(speakers_.size() - 1, round);
    if (!corrections.isEmpty()) {
        last = slot(0, round);
        for (qsizetype speaker = 0; speaker < speakers_.size(); ++speaker)
            last = std::max(last, slot(speaker, round) + corrections[speaker][round].value_or(0) / 1000);
    }
    // The early room reflections and the start of the note are also recorded.
    return last + kLatest + chirpSeconds + 0.05;
}

double CalibrationSignal::chirp(double seconds, qsizetype speaker)
{
    if (seconds < 0 || seconds >= chirpSeconds)
        return 0;
    if (speaker)
        seconds = chirpSeconds - seconds;
    const double edge = std::sin(std::numbers::pi * seconds / chirpSeconds);
    return kSweepGain * edge * edge
        * std::sin(2 * std::numbers::pi * seconds * (kStartHz + kSweepHzPerSecond / 2 * seconds));
}

double CalibrationSignal::strike(double seconds, qsizetype speaker, int round) const
{
    if (seconds < 0 || seconds >= strikeSeconds)
        return 0;
    const double phase = 2 * std::numbers::pi * noteFrequency(speaker, round, speakers_.size()) * seconds;
    const double attack = 0.5 - 0.5 * std::cos(std::numbers::pi * std::min(1.0, seconds / kNoteAttackSeconds));
    const double decay = std::exp(-seconds / kNoteDecaySeconds);
    const double tail = std::min(1.0, (strikeSeconds - seconds) / kNoteTailSeconds);
    return chirp(seconds, speaker) + kNoteGain * attack * decay * tail
        * (std::sin(phase) + kOctaveShare * decay * std::sin(2 * phase));
}

QByteArray CalibrationSignal::playerFilter(double trackStart) const
{
    // lavfi sees the original track timestamps, including after an exact
    // seek. A single expression is broadcast to both channels by aeval.
    QByteArray signal;
    for (const double wake : kWakeTimes)
        signal += sweepExpression("(t-" + number(trackStart + wake) + ")", kWakeGain) + '+';
    for (int round = 0; round < rounds_; ++round) {
        const auto time = "(t-" + number(trackStart + slot(0, round)) + ")";
        signal += sweepExpression(time, 1) + '+' + noteExpression(time, noteFrequency(0, round, speakers_.size())) + '+';
    }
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
    const auto pulse = [&](double seconds, std::optional<int> round) {
        const double start = trackStart + (seconds + speakers_[speaker].sourceShiftSeconds) * rate;
        const auto begin = std::max(first, qint64(std::ceil(start)));
        const auto end = std::min(first + count, qint64(std::ceil(start + (round ? strikeSeconds : chirpSeconds) * rate)));
        for (auto frame = begin; frame < end; ++frame) {
            const double time = (frame - start) / rate;
            const auto sample = qint16(std::lround(32767 * (round ? strike(time, speaker, *round) : kWakeGain * chirp(time, speaker))));
            auto* bytes = output.data() + (frame - first) * 4;
            qToLittleEndian(sample, bytes);
            qToLittleEndian(sample, bytes + 2);
        }
    };
    for (const double wake : kWakeTimes)
        pulse(wake, std::nullopt);
    for (int round = 0; round < rounds_; ++round)
        pulse(slot(speaker, round), round);
    return output;
}

CalibrationSignal::Detection CalibrationSignal::detect(
    std::span<const float> samples, int rate, double startInRecording, const Corrections& corrections, int completedRounds) const
{
    Detection result { QList<Arrival>(speakers_.size()) };
    auto& arrivals = result.arrivals;
    if (rate < 16000 || rate > 192000)
        return result;

    const int referenceFrames = int(std::ceil(chirpSeconds * rate));
    size_t size = 1;
    while (size < size_t(std::ceil((kLatest - kEarliest) * rate)) + 2 * referenceFrames)
        size *= 2;

    std::vector<Bin> roots(size / 2);
    for (size_t index = 0; index < roots.size(); ++index) {
        const double phase = 2 * std::numbers::pi * double(index) / double(size);
        roots[index] = { float(std::cos(phase)), float(std::sin(phase)) };
    }
    struct Window {
        int round;
        double expected; // the slot, in frames of the recording
        qint64 begin;
        int count;
        std::vector<Bin> correlation;
    };
    const int endRound = std::min(rounds_, completedRounds);
    const auto cells = size_t(std::lround((kLatest - kEarliest) / kCell));
    for (qsizetype speaker = 0; speaker < speakers_.size(); ++speaker) {
        std::vector<Bin> reference(size);
        for (int index = 0; index < referenceFrames; ++index)
            reference[index].real = float(chirp(double(index) / rate, speaker));
        transform(reference, roots, false);

        std::vector<Window> windows;
        // By how late the chirp would be: how far it stands out in all rounds.
        std::vector<double> score(cells);
        for (int round = std::max(0, endRound - kMeasuredRounds); round < endRound; ++round) {
            const auto correction = corrections.isEmpty() ? std::optional(0.0) : corrections[speaker][round];
            if (!correction)
                continue;
            const double expected = (startInRecording + slot(speaker, round) + *correction / 1000) * rate;
            const auto begin = std::max<qint64>(0, std::llround(expected + kEarliest * rate));
            const auto end
                = std::min<qint64>(samples.size(), std::llround(expected + kLatest * rate) + referenceFrames);
            const auto count = int(end - begin) - referenceFrames + 1;
            if (count < 3)
                continue;
            std::vector<Bin> correlation(size);
            for (qint64 index = 0; index < end - begin; ++index)
                correlation[index].real = samples[begin + index];
            transform(correlation, roots, false);
            for (size_t index = 0; index < size; ++index) {
                const auto input = correlation[index];
                const auto ref = reference[index];
                correlation[index] = { input.real * ref.real + input.imaginary * ref.imaginary,
                    input.imaginary * ref.real - input.real * ref.imaginary };
            }
            transform(correlation, roots, true);

            std::vector<float> peaks(cells);
            for (int index = 0; index < count; ++index) {
                const auto cell = std::clamp((double(begin + index) - expected) / rate - kEarliest, 0.0, kLatest - kEarliest);
                auto& peak = peaks[std::min(cells - 1, size_t(cell / kCell))];
                peak = std::max(peak, std::abs(correlation[index].real));
            }
            auto sorted = peaks;
            std::nth_element(sorted.begin(), sorted.begin() + cells / 2, sorted.end());
            const double usual = std::max(sorted[cells / 2], 1e-6f);
            for (size_t cell = 0; cell < cells; ++cell) {
                // The neighbours too: it wanders a little from round to round.
                const auto from = peaks.begin() + (cell ? cell - 1 : 0);
                const auto to = peaks.begin() + std::min(cells, cell + 2);
                score[cell] += std::log(std::max(1.0, *std::max_element(from, to) / usual));
            }
            windows.push_back({ round, expected, begin, count, std::move(correlation) });
        }
        if (windows.empty())
            continue;

        const auto cellAt = [](double seconds) { return std::lround((seconds - kEarliest) / kCell); };
        const bool alone = windows.size() == 1;
        const auto first = score.begin() + (alone ? cellAt(kEarliestAlone) : 0);
        const auto last = alone ? score.begin() + cellAt(kLatestAlone) : score.end();
        const double late = kEarliest + (double(std::max_element(first, last) - score.begin()) + 0.5) * kCell;
        for (const auto& window : windows) {
            // The direct sound can come well before the strongest reflection.
            constexpr double around = 0.06;
            const double center = window.expected + late * rate - double(window.begin);
            const auto peak = firstPeak(window.correlation, window.count, int(center - around * rate),
                int(center + around * rate), rate);
            if (!peak)
                continue;
            auto& arrival = arrivals[speaker];
            const auto power = chirpPower(window.correlation, window.count, *peak, rate);
            const double onset = double(window.begin) + *peak;
            arrival.delayMs[window.round] = (onset - window.expected) * 1000 / rate;
            if (power) {
                arrival.power[window.round] = power->power;
                arrival.signalDb[window.round] = power->signalDb;
            }
            // A clap between the chirps does no harm.
            const auto start = samples.begin() + std::clamp<qint64>(std::llround(onset), 0, samples.size());
            const auto stop = start + std::min<qint64>(samples.end() - start, referenceFrames + rate / 20);
            arrival.clipped[window.round] = std::any_of(start, stop, [](float sample) { return std::abs(sample) >= 0.998f; });
        }
    }
    return result;
}

CalibrationSignal::Measurement CalibrationSignal::measure(const Arrival& arrival, const Arrival* reference)
{
    // Two rounds that agree are enough: in one another speaker may chirp right
    // over it, or somebody make a noise.
    std::vector<double> differences;
    for (int round = 0; round < maxRounds; ++round) {
        if (arrival.delayMs[round] && (!reference || reference->delayMs[round]))
            differences.push_back(*arrival.delayMs[round] - (reference ? *reference->delayMs[round] : 0));
    }
    if (differences.size() < 2)
        return { Quality::NotHeard };
    std::ranges::sort(differences);
    const auto whole = differences.back() - differences.front();
    if (whole <= kMaximumSpreadMs) {
        const auto middle = (differences[(differences.size() - 1) / 2] + differences[differences.size() / 2]) / 2;
        return { Quality::Stable, middle, whole };
    }
    size_t closest = 0;
    for (size_t index = 1; index + 1 < differences.size(); ++index) {
        if (differences[index + 1] - differences[index] < differences[closest + 1] - differences[closest])
            closest = index;
    }
    const auto spread = differences[closest + 1] - differences[closest];
    const auto middle = (differences[closest] + differences[closest + 1]) / 2;
    return spread > kMaximumSpreadMs ? Measurement { Quality::Unsteady, middle, whole }
                                     : Measurement { Quality::Stable, middle, spread };
}

} // namespace WebRemote
