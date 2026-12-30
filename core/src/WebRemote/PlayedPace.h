#pragma once

#include <QJsonObject>
#include <QList>
#include <QString>

#include <optional>
#include <vector>

namespace WebRemote {

// Which frame of a track sounds when, by the player's steady clock.
class Pace {
public:
    struct Point {
        double ms;
        double frame;
    };

    // In order of time, at least two.
    explicit Pace(std::vector<Point> points = {})
        : points_(std::move(points))
    {
    }
    const std::vector<Point>& points() const { return points_; }
    bool empty() const { return points_.size() < 2; }
    // Goes on past the ends as it went there.
    double frameAt(double ms) const;
    double firstMs() const { return points_.front().ms; }
    double lastMs() const { return points_.back().ms; }

private:
    std::vector<Point> points_;
};

// A line through readings of one clock by another, not minding a few stray
// ones: the readings waver by a millisecond or so, the clocks don't.
struct ClockLine {
    double from = 0;
    double to = 0;
    double rate = 1;
    double operator()(double value) const { return to + (value - from) * rate; }

    // None if there are too few, or if they don't make a line. `rate`: what it
    // is about.
    static std::optional<ClockLine> through(const std::vector<Pace::Point>& readings, double rate = 1);
};

// What a guest's page told of how it plays: a page changes its pace to stay in
// step, so what sounded when can't be worked out from the outside.
class PlayedPace {
public:
    // {stream, run, clock: [context s, ms it's heard at], points: [[context s,
    // frame], …]}. A run ends where the page starts its sound anew. False if it
    // makes no sense.
    bool add(const QJsonObject& report);
    void clear() { reports_.clear(); }
    // None unless it played on through all of that.
    std::optional<Pace> between(const QString& stream, double fromMs, double toMs) const;

private:
    struct Report {
        QString stream;
        qint64 run;
        Pace::Point clock; // ms of both
        std::vector<Pace::Point> points; // by the context's ms
    };
    QList<Report> reports_;
};

} // namespace WebRemote
