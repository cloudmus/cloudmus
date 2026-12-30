#include "PlayedPace.h"

#include <QJsonArray>

#include <algorithm>
#include <cmath>

namespace WebRemote {

namespace {
constexpr double kKeptMs = 120'000;
constexpr qsizetype kMostPoints = 100;
constexpr double kLargestGapMs = 2000;
// Reports from around a stretch help to tell the clocks apart.
constexpr double kAroundMs = 4000;
constexpr double kStrayMs = 12;
constexpr size_t kLeastReadings = 5;
constexpr double kRateSpanMs = 10'000;
// Clocks differ by less, a guess at it from noisy readings by more.
constexpr double kLargestDrift = 300e-6;

std::optional<Pace::Point> point(const QJsonValue& value)
{
    const auto pair = value.toArray();
    if (pair.size() != 2 || !pair[0].isDouble() || !pair[1].isDouble() || !std::isfinite(pair[0].toDouble())
        || !std::isfinite(pair[1].toDouble()))
        return std::nullopt;
    return Pace::Point { pair[0].toDouble() * 1000, pair[1].toDouble() };
}

double median(std::vector<double> values)
{
    const auto middle = values.begin() + std::ptrdiff_t(values.size() / 2);
    std::nth_element(values.begin(), middle, values.end());
    return *middle;
}
} // namespace

double Pace::frameAt(double ms) const
{
    auto after = std::upper_bound(
        points_.begin(), points_.end(), ms, [](double value, const Point& point) { return value < point.ms; });
    after = std::clamp(after, points_.begin() + 1, points_.end() - 1);
    const auto before = after - 1;
    return before->frame + (ms - before->ms) * (after->frame - before->frame) / (after->ms - before->ms);
}

std::optional<ClockLine> ClockLine::through(const std::vector<Pace::Point>& readings, double rate)
{
    if (readings.size() < kLeastReadings)
        return std::nullopt;
    std::vector<double> offsets;
    for (const auto& reading : readings)
        offsets.push_back(reading.frame - reading.ms * rate);
    const double usual = median(offsets);
    std::vector<Pace::Point> good;
    for (size_t index = 0; index < readings.size(); ++index) {
        if (std::abs(offsets[index] - usual) <= kStrayMs * std::abs(rate))
            good.push_back({ readings[index].ms, offsets[index] });
    }
    if (good.size() < kLeastReadings || good.size() * 4 < readings.size() * 3)
        return std::nullopt;
    // By medians throughout: an output may tell its position in steps of 10 ms,
    // more often the right one than the other, and their mean is neither.
    const auto middle = [&good](size_t from, size_t to, double drift) {
        std::vector<double> values;
        for (size_t index = from; index < to; ++index)
            values.push_back(good[index].frame - drift * (good[index].ms - good.front().ms));
        return median(std::move(values));
    };
    double drift = 0;
    if (good.back().ms - good.front().ms >= kRateSpanMs) {
        const size_t third = std::max<size_t>(good.size() / 3, 1);
        const double apart = good[good.size() - 1 - third / 2].ms - good[third / 2].ms;
        const double most = kLargestDrift * std::abs(rate);
        drift = std::clamp(
            (middle(good.size() - third, good.size(), 0) - middle(0, third, 0)) / apart, -most, most);
    }
    const double from = good.front().ms;
    return ClockLine { from, from * rate + middle(0, good.size(), drift), rate + drift };
}

bool PlayedPace::add(const QJsonObject& report)
{
    const auto clock = point(report.value("clock"));
    const auto points = report.value("points").toArray();
    Report made { report.value("stream").toString(), report.value("run").toInteger(-1), {}, {} };
    if (!clock || made.stream.isEmpty() || made.run < 0 || points.size() > kMostPoints)
        return false;
    // Only the context's time is in seconds.
    made.clock = { clock->ms, clock->frame };
    for (const auto& value : points) {
        const auto one = point(value);
        if (!one || (!made.points.empty() && one->ms <= made.points.back().ms))
            return false;
        made.points.push_back(*one);
    }
    if (!reports_.isEmpty()
        && (reports_.last().run != made.run || made.clock.ms < reports_.last().clock.ms
            || made.clock.frame < reports_.last().clock.frame - kStrayMs * 100))
        reports_.clear();
    reports_.append(std::move(made));
    reports_.removeIf([last = reports_.last().clock.ms](const Report& one) { return one.clock.ms < last - kKeptMs; });
    return true;
}

std::optional<Pace> PlayedPace::between(const QString& stream, double fromMs, double toMs) const
{
    std::vector<Pace::Point> clocks;
    for (const auto& report : reports_) {
        if (report.clock.frame >= fromMs - kAroundMs && report.clock.frame <= toMs + kAroundMs)
            clocks.push_back(report.clock);
    }
    const auto line = ClockLine::through(clocks);
    if (!line)
        return std::nullopt;
    std::vector<Pace::Point> played;
    for (const auto& report : reports_) {
        if (report.stream != stream)
            continue;
        for (const auto& one : report.points) {
            const double ms = (*line)(one.ms);
            if (ms < fromMs - kAroundMs || ms > toMs + kAroundMs)
                continue;
            if (!played.empty() && ms - played.back().ms > kLargestGapMs)
                return std::nullopt;
            if (played.empty() || ms > played.back().ms)
                played.push_back({ ms, one.frame });
        }
    }
    if (played.size() < 2 || played.front().ms > fromMs || played.back().ms < toMs)
        return std::nullopt;
    return Pace(std::move(played));
}

} // namespace WebRemote
