#include "CalibrationTuning.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace WebRemote {

namespace {

constexpr double kLevelToleranceDb = 1.25;
constexpr double kLevelOutlierDb = 3;
constexpr double kDelayToleranceMs = 4;
// Once corrected: a sound may reach the microphone by two ways a few
// milliseconds apart, now one the clearer, now the other. The ear doesn't care.
constexpr double kCorrectedToleranceMs = 7;
constexpr double kRaiseUnheardDb = 10;
constexpr double kReduceClippedDb = 4;
constexpr double kClipHeadroomDb = 3;
// Too loud a sound is held back by a limiter, so it's further over than it
// seems. A bang over it shouldn't silence everyone, though.
constexpr double kLoudToleranceDb = 0.5;
constexpr double kLimiterRatio = 2;
constexpr double kReduceLoudDb = 10;
constexpr double kQuietReductionDb = 6;
// Enough for one already heard, perhaps turned down since to a faint one, and
// for one at its maximum, which won't be heard any better.
constexpr double kFaintSignalDb = 6;
// The noise itself differs from round to round by a few dB. Following it
// would keep everyone moving, so only a real lack of signal raises the target.
constexpr double kSignalSlackDb = 4;

double sliderDb(int volume)
{
    return 20 * std::log10(speakerVolumeGain(volume));
}

double enoughSignalDb(const CalibrationTuning::Speaker& speaker)
{
    return speaker.heard || speaker.volume == CalibrationTuning::maxVolume ? kFaintSignalDb
                                                                          : CalibrationSignal::goodSignalDb;
}

int changedVolume(int volume, double db)
{
    // Clip before rounding, even if the room noise calls for a huge change.
    return int(std::lround(std::clamp(volume * std::pow(10.0, db / 60), 1.0, double(CalibrationTuning::maxVolume))));
}

} // namespace

CalibrationTuning::CalibrationTuning(qsizetype speakers, int volume, double minCorrectionMs, double maxCorrectionMs)
    : speakers_(speakers, Speaker { volume })
    , history_(speakers)
    , minCorrectionMs_(minCorrectionMs)
    , maxCorrectionMs_(maxCorrectionMs)
{
    speakers_.first().delayConfirmed = true;
}

void CalibrationTuning::update(const CalibrationSignal::Detection& detection)
{
    clipped_ = false;
    double totalDb = 0;
    int heard = 0;
    double noiseTarget = -std::numeric_limits<double>::infinity();
    double attainable = std::numeric_limits<double>::infinity();
    QList<std::optional<double>> relative(speakers_.size());
    referenceSteady_ = false;
    const auto clearLevels = [&](qsizetype index, int volume) {
        if (volume != speakers_[index].volume) {
            history_[index].levels.clear();
            speakers_[index].volume = volume;
        }
    };
    const auto goodDelay = [&](qsizetype speaker) -> std::optional<double> {
        const auto& arrival = detection.arrivals[speaker];
        return arrival.signalDb.value_or(0) >= enoughSignalDb(speakers_[speaker]) ? arrival.delayMs
                                                                                       : std::nullopt;
    };
    // The player's own barely changes, so missing it once costs nothing.
    if (const auto delay = goodDelay(0)) {
        referenceMs_ = delay;
        referenceSteady_ = detection.arrivals.first().steady;
    }
    for (qsizetype index = 0; index < speakers_.size(); ++index) {
        auto& speaker = speakers_[index];
        auto& history = history_[index];
        const auto& arrival = detection.arrivals[index];
        const auto power = arrival.power;
        speaker.signalDb = arrival.signalDb.value_or(0);
        speaker.levelDb = power ? 10 * std::log10(*power) : -std::numeric_limits<double>::infinity();
        history.level.reset();
        if (speaker.givenUp)
            continue;
        speaker.levelMatched = false;
        if (index && referenceMs_) {
            if (const auto delay = goodDelay(index))
                relative[index] = *delay - *referenceMs_;
        }
        if (arrival.clipped) {
            clipped_ = true;
            if (power) {
                const double ceiling = speaker.levelDb - kClipHeadroomDb;
                clipCeiling_ = std::min(clipCeiling_.value_or(ceiling), ceiling);
            }
            history.missedAtMaximum = 0;
            clearLevels(index, changedVolume(speaker.volume, -kReduceClippedDb));
            continue;
        }
        if (!power || speaker.signalDb < enoughSignalDb(speaker)) {
            if (history.known) {
                const double changeDb = sliderDb(speaker.volume) - sliderDb(history.knownVolume);
                const Level expected { history.known->db + changeDb, history.known->signalDb + changeDb };
                // It was heard well and would be now: it was lost to something,
                // not too quiet. Louder would be wrong.
                if (expected.signalDb >= CalibrationSignal::goodSignalDb) {
                    history.level = expected;
                    ++heard;
                    totalDb += expected.db;
                    attainable = std::min(attainable, expected.db + sliderDb(maxVolume) - sliderDb(speaker.volume));
                    continue;
                }
            }
            // Once, it's worth another try before getting louder.
            if (arrival.doubtful && !std::exchange(history.doubted, true))
                continue;
            if (speaker.volume == maxVolume)
                speaker.givenUp = ++history.missedAtMaximum >= 2;
            else {
                const int louder = changedVolume(speaker.volume, kRaiseUnheardDb);
                clearLevels(index, louder >= maxVolume - 1 ? maxVolume : louder);
            }
            continue;
        }

        speaker.heard = true;
        history.missedAtMaximum = 0;
        history.levels.append({ speaker.levelDb, speaker.signalDb });
        if (history.levels.size() > 3)
            history.levels.removeFirst();
        auto levels = history.levels;
        std::sort(levels.begin(), levels.end(), [](const Level& a, const Level& b) { return a.db < b.db; });
        auto level = levels[levels.size() / 2];
        // With a single disagreement, wait for a third measurement at this volume.
        const bool disagree = levels.size() == 2 && levels.last().db - levels.first().db > kLevelOutlierDb;
        if (disagree)
            level = history.levels.first();
        else {
            history.level = level;
            history.known = level;
            history.knownVolume = speaker.volume;
        }
        ++heard;
        totalDb += level.db;
        // Levels can't be compared through a limiter, and getting louder
        // changes nothing there, so everyone gets quieter instead.
        if (const double over = arrival.overDb; over > kLoudToleranceDb) {
            const double ceiling = level.db - std::min(over * kLimiterRatio, kReduceLoudDb);
            clipCeiling_ = std::min(clipCeiling_.value_or(ceiling), ceiling);
        }
        const double lack = CalibrationSignal::fullSignalDb - level.signalDb;
        if (lack > kSignalSlackDb)
            noiseTarget = std::max(noiseTarget, level.db + lack);
        attainable = std::min(attainable, level.db + sliderDb(maxVolume) - sliderDb(speaker.volume));
    }

    if (heard) {
        double target = std::min(std::max(totalDb / heard, noiseTarget), attainable);
        if (clipCeiling_)
            target = std::min(target, *clipCeiling_);
        for (qsizetype index = 0; index < speakers_.size(); ++index) {
            const auto level = history_[index].level;
            if (!level)
                continue;
            auto& speaker = speakers_[index];
            speaker.levelMatched = std::abs(target - level->db) <= kLevelToleranceDb;
            if (!speaker.levelMatched)
                clearLevels(index, changedVolume(speaker.volume, target - level->db));
        }
    }

    for (qsizetype index = 1; index < speakers_.size(); ++index) {
        if (!speakers_[index].givenUp)
            updateDelay(index, relative[index], referenceSteady_ && detection.arrivals[index].steady);
    }
}

void CalibrationTuning::updateDelay(qsizetype index, std::optional<double> relativeMs, bool steady)
{
    auto& speaker = speakers_[index];
    auto& history = history_[index];
    if (!relativeMs)
        return;
    const double remaining = *relativeMs + speaker.correctionMs;
    if (speaker.hasCorrection && std::abs(remaining) <= kCorrectedToleranceMs) {
        speaker.delayConfirmed = true;
        history.missedDelayConfirmations = 0;
        history.delays.clear();
        return;
    }
    // Once confirmed, one stray arrival shouldn't replace a good correction.
    if (speaker.delayConfirmed && ++history.missedDelayConfirmations < 2) {
        history.delays = { *relativeMs };
        return;
    }
    speaker.delayConfirmed = false;
    // Each half of the window told the same: as good as two of them.
    std::optional<double> agreeing = steady ? relativeMs : std::nullopt;
    for (const double previous : history.delays) {
        const double spread = std::abs(previous - *relativeMs);
        if (!agreeing || spread < std::abs(*agreeing - *relativeMs))
            agreeing = previous;
    }
    if (agreeing)
        speaker.spreadMs = std::abs(*agreeing - *relativeMs);
    if (agreeing && speaker.spreadMs <= kDelayToleranceMs) {
        speaker.correctionMs = std::clamp(-(*agreeing + *relativeMs) / 2, minCorrectionMs_, maxCorrectionMs_);
        speaker.hasCorrection = true;
        history.delays.clear();
        history.missedDelayConfirmations = 0;
    } else {
        history.delays.append(*relativeMs);
        if (history.delays.size() > 2)
            history.delays.removeFirst();
    }
}

bool CalibrationTuning::finished() const
{
    for (qsizetype index = 0; index < speakers_.size(); ++index) {
        if (!speakers_[index].givenUp && (!speakers_[index].heard || unsteady(index)))
            return false;
    }
    return true;
}

bool CalibrationTuning::unsteady(qsizetype index) const
{
    const auto& speaker = speakers_[index];
    return !speaker.levelMatched || (!speakers_.first().givenUp && !speaker.delayConfirmed);
}

double CalibrationTuning::settled() const
{
    int done = 0;
    int all = 0;
    for (qsizetype index = 0; index < speakers_.size(); ++index) {
        const auto& speaker = speakers_[index];
        if (speaker.givenUp)
            continue;
        all += index ? 4 : 2;
        done += speaker.heard + speaker.levelMatched;
        if (index)
            done += speaker.hasCorrection + speaker.delayConfirmed;
    }
    return all ? double(done) / all : 0;
}

QList<std::optional<int>> CalibrationTuning::trims() const
{
    int highest = 1;
    for (const auto& speaker : speakers_) {
        if (speaker.heard && !speaker.givenUp)
            highest = std::max(highest, speaker.volume);
    }
    QList<std::optional<int>> values;
    for (const auto& speaker : speakers_) {
        values.append(speaker.heard && !speaker.givenUp
            ? std::optional(int(std::lround(100.0 * speaker.volume / highest))) : std::nullopt);
    }
    return values;
}

QList<int> CalibrationTuning::levels() const
{
    int highest = 1;
    for (const auto& speaker : speakers_) {
        if (!speaker.givenUp)
            highest = std::max(highest, speaker.volume);
    }
    QList<int> values;
    for (const auto& speaker : speakers_)
        values.append(std::min(100, int(std::lround(100.0 * speaker.volume / highest))));
    return values;
}

QList<qsizetype> CalibrationTuning::quiet() const
{
    QList<qsizetype> values;
    bool reduced = false;
    for (qsizetype index = 0; index < speakers_.size(); ++index) {
        const auto& speaker = speakers_[index];
        if (!speaker.heard || speaker.givenUp)
            continue;
        reduced |= sliderDb(maxVolume) - sliderDb(speaker.volume) >= kQuietReductionDb;
        if (speaker.volume == maxVolume)
            values.append(index);
    }
    return reduced ? values : QList<qsizetype>();
}

} // namespace WebRemote
