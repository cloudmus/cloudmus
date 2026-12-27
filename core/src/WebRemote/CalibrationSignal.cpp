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
// Two arrivals closer than this are one sound; it takes up the time around it.
constexpr double kSameStrike = 0.005;
constexpr double kTakenBefore = 0.06;
constexpr double kTakenAfter = 0.2;
constexpr double kSharpness = 5;
// Of the microphone's full scale. In a living room strikes at 100 to 130% all
// came at 0.44 to 0.48, whatever the volume: a limiter on the way.
constexpr double kLoudest = 0.3;
// With the direct sound shaded, only the room's reflections come, and their
// peak is hardly sharper than what another kind of sweep leaves. Such a strike
// is told by its time instead.
constexpr double kBlurredSharpness = 3;
constexpr double kPlayerOnTime = 0.15;
constexpr double kSameLateness = 0.03;
constexpr double kGuestEarliest = -0.15;
// A Bluetooth speaker sleeps through the start of a sound. These quiet notes
// before the first round wake it; nothing is measured by them.
struct WakeNote {
    double at;
    double hz;
};
constexpr std::array kWakeNotes { WakeNote { 1.35, 293.66 }, WakeNote { 2.7, 349.23 }, WakeNote { 4.65, 440 } };
constexpr double kWakeGain = 0.35;
constexpr double kHeardSeconds = 0.8;
constexpr double kSweepGain = 0.16;
constexpr double kStartHz = 1000;
constexpr double kSweepHzPerSecond = 100000;
// The melody of the sound logo, an octave down.
constexpr std::array kNoteHz { 220.0, 349.23, 329.63, 261.63, 293.66 };
constexpr std::array kChordHz { 220.0, 293.66, 349.23, 440.0 };
constexpr double kChordNoteGain = 0.45;
// A marimba's bar: its modes, then the same in the room, which answer a
// little later and longer. The mallet's knock leaves out what the sweep
// covers, or it would be found in place of the sweep.
struct Mode {
    double ratio;
    double gain;
    double decay;
    double rise = 0;
    double phase = 0;
};
constexpr std::array kModes { Mode { 1, 1, 0.3 }, Mode { 2, 0.6, 0.18 }, Mode { 3.95, 0.4, 0.09 },
    Mode { 1.003, 0.2, 0.2, 0.03, 1.3 }, Mode { 2.006, 0.12, 0.2, 0.03, 1.3 }, Mode { 3.962, 0.08, 0.2, 0.03, 1.3 } };
struct Knock {
    double hz;
    double gain;
    double phase;
};
constexpr std::array kKnocks { Knock { 230, 0.06, 0.4 }, Knock { 347, 0.06, 2.1 }, Knock { 512, 0.06, 4.4 },
    Knock { 701, 0.06, 1.2 }, Knock { 930, 0.06, 5.3 }, Knock { 6700, 0.18, 0.3 }, Knock { 7450, 0.18, 2.2 },
    Knock { 8300, 0.18, 4.9 }, Knock { 9200, 0.18, 1.1 }, Knock { 10150, 0.18, 5.7 }, Knock { 11200, 0.18, 3.4 },
    Knock { 12300, 0.18, 0.9 }, Knock { 13500, 0.18, 2.8 } };
constexpr double kMarimbaGain = 0.17;
constexpr double kKnockDecaySeconds = 0.009;
constexpr double kKnockSeconds = 0.08;
constexpr double kMarimbaAttackSeconds = 0.003;
constexpr double kMarimbaTailSeconds = 0.15;
// The chord rings on for longer than a strike.
constexpr double kChordRing = CalibrationSignal::chordSeconds / CalibrationSignal::strikeSeconds;
constexpr double kMaximumSpreadMs = 4;
constexpr int kMeasuredRounds = 4;

QByteArray number(double value) { return QByteArray::number(value, 'f', 9); }

QByteArray sweepExpression(const QByteArray& time)
{
    return "if(between(" + time + ",0," + number(CalibrationSignal::chirpSeconds) + ")," + number(kSweepGain)
        + "*pow(sin(PI*" + time + "/" + number(CalibrationSignal::chirpSeconds) + "),2)*sin(2*PI*" + time + "*("
        + number(kStartHz) + "+" + number(kSweepHzPerSecond / 2) + "*" + time + ")),0)";
}

double marimba(double seconds, double hz, double ring = 1)
{
    using std::numbers::pi;
    double value = 0;
    for (const auto& mode : kModes) {
        const double level = std::exp(-seconds / (ring * mode.decay)) - (mode.rise > 0 ? std::exp(-seconds / mode.rise) : 0);
        value += mode.gain * level * std::sin(2 * pi * mode.ratio * hz * seconds + mode.phase);
    }
    if (seconds < kKnockSeconds) {
        for (const auto& knock : kKnocks)
            value += knock.gain * std::exp(-seconds / kKnockDecaySeconds) * std::sin(2 * pi * knock.hz * seconds + knock.phase);
    }
    const double attack = 0.5 - 0.5 * std::cos(pi * std::min(1.0, seconds / kMarimbaAttackSeconds));
    const double tail = std::min(1.0, (ring * CalibrationSignal::strikeSeconds - seconds) / kMarimbaTailSeconds);
    return kMarimbaGain * attack * tail * value;
}

// The same for mpv's aeval. `time` and `hz` are evaluated many times over, so
// they'd better be short.
QByteArray marimbaExpression(const QByteArray& time, const QByteArray& hz, double ring = 1)
{
    QByteArray modes;
    for (const auto& mode : kModes) {
        modes += (modes.isEmpty() ? "" : "+") + number(mode.gain) + "*(exp(-" + time + "/" + number(ring * mode.decay) + ")"
            + (mode.rise > 0 ? "-exp(-" + time + "/" + number(mode.rise) + ")" : QByteArray()) + ")*sin(2*PI*"
            + number(mode.ratio) + "*" + hz + "*" + time + "+" + number(mode.phase) + ")";
    }
    QByteArray knocks;
    for (const auto& knock : kKnocks)
        knocks += (knocks.isEmpty() ? "" : "+") + number(knock.gain) + "*sin(2*PI*" + number(knock.hz) + "*" + time + "+"
            + number(knock.phase) + ")";
    return number(kMarimbaGain) + "*(0.5-0.5*cos(PI*min(1," + time + "/" + number(kMarimbaAttackSeconds) + ")))*min(1,("
        + number(ring * CalibrationSignal::strikeSeconds) + "-" + time + ")/" + number(kMarimbaTailSeconds) + ")*(" + modes
        + "+if(lt(" + time + "," + number(kKnockSeconds) + "),exp(-" + time + "/" + number(kKnockDecaySeconds) + ")*("
        + knocks + "),0))";
}

// Takes the place of the track's own sound. lavfi sees the track's timestamps,
// after an exact seek too. A low-rate source is resampled first: its Nyquist
// limit would fold the sweep and the knock back.
QByteArray generator(const QByteArray& expression)
{
    return "lavfi=[aformat=sample_rates=48000|44100|32000|88200|96000|176400|192000:channel_layouts=stereo,aeval=exprs='"
        + expression + "':c=mono,pan=stereo|c0=c0|c1=c0]";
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
std::optional<double> firstPeak(const std::vector<Bin>& correlation, int count, int first, int last, int rate,
    double sharpness = kSharpness)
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
    if (strongest < sharpness * std::sqrt(energy / (last - first)))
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

bool CalibrationSignal::sounds(qsizetype speaker, double seconds) const
{
    const auto during = [seconds](double start) { return seconds >= start && seconds < start + kHeardSeconds; };
    if (std::ranges::any_of(kWakeNotes, [&](const auto& note) { return during(note.at); }))
        return true;
    for (int round = 0; round < rounds_; ++round) {
        if (during(slot(speaker, round)))
            return true;
    }
    return false;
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
    return chirp(seconds, speaker) + marimba(seconds, noteFrequency(speaker, round, speakers_.size()));
}

double CalibrationSignal::chord(double seconds)
{
    if (seconds < 0 || seconds >= chordSeconds)
        return 0;
    double value = 0;
    for (const double hz : kChordHz)
        value += kChordNoteGain * marimba(seconds, hz, kChordRing);
    return value;
}

QByteArray CalibrationSignal::playerFilter(double trackStart) const
{
    // The note's time goes to the first variable, below 0 between the notes,
    // its pitch to the second and its loudness to the third.
    QByteArray time = "-1";
    QByteArray hz = "0";
    QByteArray level = "0";
    const auto add = [&](double at, double noteHz, double noteLevel) {
        const auto start = number(trackStart + at);
        const auto during = "if(between(t," + start + "," + number(trackStart + at + strikeSeconds) + "),";
        time = during + "t-" + start + "," + time + ")";
        hz = during + number(noteHz) + "," + hz + ")";
        level = during + number(noteLevel) + "," + level + ")";
    };
    for (const auto& note : kWakeNotes)
        add(note.at, note.hz, kWakeGain);
    for (int round = 0; round < rounds_; ++round)
        add(slot(0, round), noteFrequency(0, round, speakers_.size()), 1);
    // Only a strike has the sweep.
    const QByteArray signal = "st(0," + time + ");st(1," + hz + ");st(2," + level + ");if(gte(ld(0),0),ld(2)*"
        + marimbaExpression("ld(0)", "ld(1)") + "+if(eq(ld(2),1)," + sweepExpression("ld(0)") + ",0),0)";
    return generator(signal);
}

QByteArray CalibrationSignal::playerChordFilter(double trackSeconds)
{
    QByteArray notes;
    for (const double hz : kChordHz)
        notes += (notes.isEmpty() ? "" : "+") + marimbaExpression("ld(0)", number(hz), kChordRing);
    return generator("st(0,t-" + number(trackSeconds) + ");if(between(ld(0),0," + number(chordSeconds) + "),"
        + number(kChordNoteGain) + "*(" + notes + "),0)");
}

QByteArray CalibrationSignal::pcm(
    qsizetype speaker, qint64 trackStart, qint64 first, qint64 count, std::optional<double> chordAt) const
{
    constexpr int rate = Playback::PcmDecoder::sampleRate;
    QByteArray output(count * 4, '\0');
    const auto add = [&](double seconds, double length, auto&& value) {
        const double start = trackStart + (seconds + speakers_[speaker].sourceShiftSeconds) * rate;
        const auto begin = std::max(first, qint64(std::ceil(start)));
        const auto end = std::min(first + count, qint64(std::ceil(start + length * rate)));
        for (auto frame = begin; frame < end; ++frame) {
            const auto sample = qint16(std::lround(32767 * value((frame - start) / rate)));
            auto* bytes = output.data() + (frame - first) * 4;
            qToLittleEndian(sample, bytes);
            qToLittleEndian(sample, bytes + 2);
        }
    };
    if (chordAt) {
        add(*chordAt, chordSeconds, chord);
        return output;
    }
    for (const auto& note : kWakeNotes)
        add(note.at, strikeSeconds, [&](double time) { return kWakeGain * marimba(time, note.hz); });
    for (int round = 0; round < rounds_; ++round)
        add(slot(speaker, round), strikeSeconds, [&](double time) { return strike(time, speaker, round); });
    return output;
}

CalibrationSignal::Detection CalibrationSignal::detect(
    std::span<const float> samples, int rate, double startInRecording, const Corrections& corrections, int completedRounds) const
{
    Detection result { QList<Arrival>(speakers_.size()) };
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
    struct Found {
        Arrival arrival;
        double score = 0;
        std::array<std::optional<double>, maxRounds> onsets; // seconds of the recording
    };
    using Taken = std::array<std::vector<double>, maxRounds>;
    // `taken`: where another speaker's strikes were found.
    const auto search = [&](qsizetype speaker, const Taken& taken) {
        Found found;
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
            for (const double onset : taken[round]) {
                const auto from = std::clamp<qint64>(std::llround((onset - kTakenBefore) * rate) - begin, 0, count);
                const auto to = std::clamp<qint64>(std::llround((onset + kTakenAfter) * rate) - begin, 0, count);
                std::fill(correlation.begin() + from, correlation.begin() + to, Bin {});
            }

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
            return found;

        const auto cellAt = [](double seconds) { return std::lround((seconds - kEarliest) / kCell); };
        const bool alone = windows.size() == 1;
        const auto first = score.begin() + (alone ? cellAt(kEarliestAlone) : 0);
        const auto last = alone ? score.begin() + cellAt(kLatestAlone) : score.end();
        const auto best = std::max_element(first, last);
        found.score = *best;
        const double late = kEarliest + (double(best - score.begin()) + 0.5) * kCell;
        auto& arrival = found.arrival;
        const auto take = [&](const Window& window, double peak) {
            if (const auto power = chirpPower(window.correlation, window.count, peak, rate)) {
                arrival.power[window.round] = power->power;
                arrival.signalDb[window.round] = power->signalDb;
            }
            // A clap between the chirps does no harm.
            const auto start = samples.begin()
                + std::clamp<qint64>(std::llround(double(window.begin) + peak), 0, samples.size());
            const auto stop = start + std::min<qint64>(samples.end() - start, referenceFrames + rate / 20);
            float loudest = 0;
            for (auto sample = start; sample != stop; ++sample)
                loudest = std::max(loudest, std::abs(*sample));
            arrival.clipped[window.round] = loudest >= 0.998f;
            arrival.overDb[window.round] = std::max(0.0, 20 * std::log10(std::max(loudest, 1e-6f) / kLoudest));
        };
        struct Blurred {
            const Window* window;
            double peak;
            double late;
        };
        std::vector<Blurred> blurred;
        for (const auto& window : windows) {
            // The direct sound can come well before the strongest reflection.
            constexpr double around = 0.06;
            const double center = window.expected + late * rate - double(window.begin);
            const auto peakOf = [&](double sharpness) {
                return firstPeak(window.correlation, window.count, int(center - around * rate),
                    int(center + around * rate), rate, sharpness);
            };
            const auto lateness = [&](double peak) { return (double(window.begin) + peak - window.expected) / rate; };
            const auto peak = peakOf(kSharpness);
            if (!peak) {
                if (const auto rough = peakOf(kBlurredSharpness))
                    blurred.push_back({ &window, *rough, lateness(*rough) });
                const auto strongest = std::max_element(window.correlation.begin(), window.correlation.begin() + window.count,
                    [](const Bin& a, const Bin& b) { return std::abs(a.real) < std::abs(b.real); });
                arrival.strayMs[window.round]
                    = (double(window.begin + (strongest - window.correlation.begin())) - window.expected) * 1000 / rate;
                arrival.strayLevel[window.round] = std::abs(strongest->real);
                continue;
            }
            found.onsets[window.round] = (double(window.begin) + *peak) / rate;
            arrival.delayMs[window.round] = lateness(*peak) * 1000;
            take(window, *peak);
        }
        // Good for the loudness, not for the delay: what came first is lost.
        for (const auto& strike : blurred) {
            const bool own = speaker == 0 ? std::abs(strike.late) <= kPlayerOnTime
                                          : std::ranges::any_of(arrival.delayMs, [&](const auto& delay) {
                                                return delay && std::abs(*delay / 1000 - strike.late) <= kSameLateness;
                                            });
            if (own)
                take(*strike.window, strike.peak);
            else
                arrival.doubtful[strike.window->round] = speaker != 0 && strike.late >= kGuestEarliest;
        }
        return found;
    };

    QList<Found> all;
    for (qsizetype speaker = 0; speaker < speakers_.size(); ++speaker)
        all.append(search(speaker, {}));
    // The guests' sweeps are alike, so one that is silent may be given its
    // neighbour's strike. The rounds' spacing tells whose it is: only the
    // owner is as late in the other rounds.
    for (qsizetype speaker = 1; speaker < speakers_.size(); ++speaker) {
        Taken taken;
        bool mistaken = false;
        for (qsizetype other = 1; other < speakers_.size(); ++other) {
            if (other == speaker || all[other].score <= all[speaker].score)
                continue;
            for (int round = 0; round < endRound; ++round) {
                const auto onset = all[other].onsets[round];
                if (!onset)
                    continue;
                taken[round].push_back(*onset);
                mistaken |= all[speaker].onsets[round] && std::abs(*all[speaker].onsets[round] - *onset) < kSameStrike;
            }
        }
        if (mistaken)
            all[speaker] = search(speaker, taken);
    }
    for (qsizetype speaker = 0; speaker < speakers_.size(); ++speaker)
        result.arrivals[speaker] = all[speaker].arrival;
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
