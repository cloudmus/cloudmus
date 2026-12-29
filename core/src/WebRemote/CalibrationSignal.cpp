#include "CalibrationSignal.h"

#include <QtEndian>

#include <algorithm>
#include <array>
#include <cmath>
#include <mutex>
#include <numbers>

#include "PcmDecoder.h"

namespace WebRemote {

namespace {

constexpr int kRate = CalibrationCode::rate;
static_assert(kRate == Playback::PcmDecoder::sampleRate);
constexpr double kPeriod = CalibrationCode::periodSeconds;
constexpr double kFadeInFrom = 0.4;
constexpr double kFadeInSeconds = 0.8;
constexpr double kCodeGain = 0.036;
// Of the microphone's full scale. In a living room sweeps at 100 to 130% all
// came at 0.44 to 0.48, whatever the volume: a limiter on the way.
constexpr double kLoudest = 0.3;
// The code's peaks and the knocks over its mean level.
constexpr double kCrest = 7;
constexpr double kClipped = 0.998;
constexpr double kClippedShare = 0.0005;
// What two periods of all the frequencies tell over a single one of them.
constexpr double kGatheredDb = 20;
constexpr double kDoubtfulPeakDb = 19;
// So little may as well be what the others leave on its frequencies.
constexpr double kLeastSignalDb = 5;

// A knock on wood: the lower of its two tones is an octave down. Each speaker
// has strokes of its own.
constexpr double kKnockGain = 0.14;
constexpr double kKnockLowGain = 0.5;
constexpr double kKnockAttack = 0.002;
constexpr double kKnockDecay = 0.045;
constexpr double kKnockSeconds = 0.33;
constexpr double kKnockHeard = 0.22;
constexpr std::array<std::array<double, 3>, 5> kKnocks { { { 0, 0.79, 1.5 }, { 0.29, 1, 1.79 }, { 0.5, 1.29, 1.75 },
    { 0, 0.5, 1.29 }, { 0.79, 1, 1.5 } } };
constexpr std::array kKnockHz { 440.0, 523.25, 587.33, 698.46, 783.99, 880.0, 1046.5, 1174.66, 1396.91 };
static_assert(kKnockHz.size() == CalibrationSignal::Melody::top + 1);
static_assert(kKnockHz.back() < CalibrationCode::lowestHz);
constexpr double kBeat = 0.5;
constexpr double kBeforeBeat = 0.1;

constexpr std::array kChordHz { 220.0, 293.66, 349.23, 440.0 };
constexpr double kChordNoteGain = 0.45;
// A marimba's bar: its modes, then the same in the room, which answer a
// little later and longer.
struct Mode {
    double ratio;
    double gain;
    double decay;
    double rise = 0;
    double phase = 0;
};
constexpr std::array kModes { Mode { 1, 1, 0.3 }, Mode { 2, 0.6, 0.18 }, Mode { 3.95, 0.4, 0.09 },
    Mode { 1.003, 0.2, 0.2, 0.03, 1.3 }, Mode { 2.006, 0.12, 0.2, 0.03, 1.3 }, Mode { 3.962, 0.08, 0.2, 0.03, 1.3 } };
constexpr double kMarimbaGain = 0.17;
constexpr double kMarimbaAttackSeconds = 0.003;
constexpr double kMarimbaTailSeconds = 0.15;
// How long the bar rings against its modes' decay.
constexpr double kRing = CalibrationSignal::chordSeconds;

QByteArray number(double value) { return QByteArray::number(value, 'f', 9); }

double marimba(double seconds, double hz)
{
    using std::numbers::pi;
    double value = 0;
    for (const auto& mode : kModes) {
        const double level = std::exp(-seconds / (kRing * mode.decay)) - (mode.rise > 0 ? std::exp(-seconds / mode.rise) : 0);
        value += mode.gain * level * std::sin(2 * pi * mode.ratio * hz * seconds + mode.phase);
    }
    const double attack = 0.5 - 0.5 * std::cos(pi * std::min(1.0, seconds / kMarimbaAttackSeconds));
    const double tail = std::min(1.0, (CalibrationSignal::chordSeconds - seconds) / kMarimbaTailSeconds);
    return kMarimbaGain * attack * tail * value;
}

// The same for mpv's aeval. `time` is evaluated many times over, so it'd
// better be short.
QByteArray marimbaExpression(const QByteArray& time, const QByteArray& hz)
{
    QByteArray modes;
    for (const auto& mode : kModes) {
        modes += (modes.isEmpty() ? "" : "+") + number(mode.gain) + "*(exp(-" + time + "/" + number(kRing * mode.decay) + ")"
            + (mode.rise > 0 ? "-exp(-" + time + "/" + number(mode.rise) + ")" : QByteArray()) + ")*sin(2*PI*"
            + number(mode.ratio) + "*" + hz + "*" + time + "+" + number(mode.phase) + ")";
    }
    return number(kMarimbaGain) + "*(0.5-0.5*cos(PI*min(1," + time + "/" + number(kMarimbaAttackSeconds) + ")))*min(1,("
        + number(CalibrationSignal::chordSeconds) + "-" + time + ")/" + number(kMarimbaTailSeconds) + ")*(" + modes + ")";
}

double knock(double seconds, double hz)
{
    if (seconds < 0 || seconds >= kKnockSeconds)
        return 0;
    const double angle = std::numbers::pi * hz * seconds;
    return kKnockGain * std::min(1.0, seconds / kKnockAttack) * std::exp(-seconds / kKnockDecay)
        * (std::sin(2 * angle) + kKnockLowGain * std::sin(angle));
}

double fadeIn(double seconds) { return std::clamp((seconds - kFadeInFrom) / kFadeInSeconds, 0.0, 1.0); }

const std::array<double, 3>& knocksOf(qsizetype speaker) { return kKnocks[size_t(speaker) % kKnocks.size()]; }

// How long ago the speaker's last stroke was.
double sinceStroke(qsizetype speaker, double seconds)
{
    double since = kPeriod;
    for (const double stroke : knocksOf(speaker))
        since = std::min(since, seconds - stroke - kPeriod * std::floor((seconds - stroke) / kPeriod));
    return since;
}

struct Prepared {
    std::mutex mutex;
    std::shared_ptr<const CalibrationCode> code; // the last one
};
Prepared& preparedCode()
{
    static Prepared prepared;
    return prepared;
}

std::shared_ptr<const CalibrationCode> codeFor(qsizetype speakers)
{
    auto& prepared = preparedCode();
    const std::scoped_lock lock(prepared.mutex);
    if (!prepared.code || prepared.code->speakers() != speakers)
        prepared.code = std::make_shared<CalibrationCode>(int(speakers));
    return prepared.code;
}

// lavfi sees the track's timestamps, after an exact seek too.
QByteArray generator(const QByteArray& expression)
{
    return "lavfi=[aformat=sample_rates=48000,aeval=exprs='" + expression + "':c=mono,pan=stereo|c0=c0|c1=c0]";
}

} // namespace

CalibrationSignal::Melody::Melody()
    : steps_ { { 0, 0 } }
{
}

int CalibrationSignal::Melody::levelAt(double seconds) const
{
    int level = steps_.first().level;
    for (const auto& step : steps_) {
        if (step.from <= seconds)
            level = step.level;
    }
    return level;
}

void CalibrationSignal::Melody::head(double from, int level)
{
    level = std::clamp(level, 0, top);
    int now = levelAt(from);
    while (steps_.size() > 1 && steps_.last().from >= from)
        steps_.removeLast();
    // Clear of the strokes: they are compared by their own time.
    double at = std::ceil((from + kBeforeBeat) / kBeat) * kBeat - kBeforeBeat;
    for (; now != level; at += kBeat) {
        now += now < level ? 1 : -1;
        steps_.append({ at, now });
    }
}

CalibrationSignal::CalibrationSignal(QList<Speaker> speakers)
    : speakers_(std::move(speakers))
    , code_(codeFor(speakers_.size()))
{
}

void CalibrationSignal::prepare(qsizetype speakers) { codeFor(speakers); }

bool CalibrationSignal::prepared(qsizetype speakers)
{
    auto& prepared = preparedCode();
    const std::unique_lock lock(prepared.mutex, std::try_to_lock);
    return lock && prepared.code && prepared.code->speakers() == speakers;
}

double CalibrationSignal::duration(int windows) { return firstWindow + windows * windowSpacing; }

bool CalibrationSignal::sounds(qsizetype speaker, double seconds)
{
    return seconds >= kFadeInFrom && sinceStroke(speaker, seconds) < kKnockHeard;
}

double CalibrationSignal::value(qsizetype speaker, double seconds, const Melody& melody) const
{
    const double loudness = fadeIn(seconds);
    if (loudness <= 0)
        return 0;
    // Between the samples of a shifted source a straight line would dull it.
    const auto frame = std::llround(seconds * kRate) % CalibrationCode::periodFrames;
    const double since = sinceStroke(speaker, seconds);
    return loudness
        * (kCodeGain * code_->sound(int(speaker))[size_t(frame)]
            + knock(since, kKnockHz[size_t(melody.levelAt(seconds - since))]));
}

double CalibrationSignal::chord(double seconds)
{
    if (seconds < 0 || seconds >= chordSeconds)
        return 0;
    double value = 0;
    for (const double hz : kChordHz)
        value += kChordNoteGain * marimba(seconds, hz);
    return value;
}

QByteArray CalibrationSignal::testSound()
{
    constexpr std::array notes { 440.0, 587.33 };
    constexpr double apart = 0.2;
    QByteArray sound(qsizetype((apart + chordSeconds) * kRate) * 2, '\0');
    for (qsizetype frame = 0; frame * 2 < sound.size(); ++frame) {
        double value = 0;
        for (size_t note = 0; note < notes.size(); ++note) {
            const double seconds = double(frame) / kRate - double(note) * apart;
            value += seconds >= 0 && seconds < chordSeconds ? marimba(seconds, notes[note]) : 0;
        }
        qToLittleEndian(qint16(std::lround(32767 * value)), sound.data() + frame * 2);
    }
    return sound;
}

QByteArray CalibrationSignal::playerChordFilter(double at)
{
    QByteArray notes;
    for (const double hz : kChordHz)
        notes += (notes.isEmpty() ? "" : "+") + marimbaExpression("ld(0)", number(hz));
    return generator("st(0,t-" + number(at) + ");if(between(ld(0),0," + number(chordSeconds) + "),"
        + number(kChordNoteGain) + "*(" + notes + "),0)");
}

QByteArray CalibrationSignal::pcm(
    qsizetype speaker, qint64 first, qint64 count, const Melody& melody, std::optional<double> chordAt) const
{
    QByteArray output(count * 4, '\0');
    for (qint64 frame = 0; frame < count; ++frame) {
        const double seconds = double(first + frame) / kRate - speakers_[speaker].sourceShiftSeconds;
        const auto sample = qint16(std::lround(32767 * (chordAt ? chord(seconds - *chordAt) : value(speaker, seconds, melody))));
        auto* bytes = output.data() + frame * 4;
        qToLittleEndian(sample, bytes);
        qToLittleEndian(sample, bytes + 2);
    }
    return output;
}

CalibrationSignal::Detection CalibrationSignal::detect(std::span<const float> samples, int rate, double fromInRecording,
    double from, const QList<double>& correctionsMs) const
{
    Detection result { QList<Arrival>(speakers_.size()) };
    const auto found = code_->find(samples, rate, fromInRecording);
    if (!found)
        return result;

    const auto begin = samples.begin() + std::ptrdiff_t(fromInRecording * rate);
    const auto window = std::span(begin, size_t(CalibrationCode::windowSeconds * rate));
    const auto atLimit = std::count_if(window.begin(), window.end(), [](float sample) { return std::abs(sample) >= kClipped; });
    // Everyone at once: a loud voice or a clap in the room isn't theirs.
    double together = 0;
    for (const auto& speaker : *found)
        together += speaker.peakDb >= CalibrationCode::surePeakDb ? speaker.power : 0;
    const double peak = kCrest * std::sqrt(together);
    const double overDb = std::max(0.0, 20 * std::log10(std::max(peak, 1e-6) / kLoudest));
    const bool clipped = double(atLimit) > kClippedShare * double(window.size()) && overDb > 0;

    for (qsizetype index = 0; index < speakers_.size(); ++index) {
        const auto& speaker = (*found)[size_t(index)];
        auto& arrival = result.arrivals[index];
        arrival.peakDb = speaker.peakDb;
        const double signalDb
            = 10 * std::log10(std::max(speaker.power, 1e-20) / std::max(speaker.noisePower, speaker.power * 1e-6 + 1e-20)) + kGatheredDb;
        if (speaker.peakDb < CalibrationCode::surePeakDb || signalDb < kLeastSignalDb) {
            arrival.doubtful = speaker.peakDb >= kDoubtfulPeakDb && signalDb >= kLeastSignalDb;
            continue;
        }
        const double correction = correctionsMs.value(index) / 1000;
        const double late = std::fmod(from + speaker.lateSeconds - earliest, kPeriod) + earliest;
        arrival.delayMs = (late - correction) * 1000;
        arrival.steady = speaker.steady;
        arrival.power = std::max(speaker.power, 1e-20);
        arrival.signalDb = signalDb;
        arrival.overDb = overDb;
        arrival.clipped = clipped;
    }
    return result;
}

} // namespace WebRemote
