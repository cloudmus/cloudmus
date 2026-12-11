#pragma once

#include <QObject>
#include <QtMath>

namespace Loader {

// What the circular loader looks like and how it moves, once for both fronts
// (the desktop's Ui::CircularLoader, the mobile's CircularLoader.qml): to
// restyle it, change it here. Two modes: while there's nothing to measure
// (progress < 0) an arc goes round; otherwise the ring is filled clockwise
// from the top to the progress.

// One full turn of the arc, in ms.
constexpr double kSpinPeriodMs = 1000;
// How much of the circle the going-round arc covers, in degrees.
constexpr double kSpinSweepDeg = 110;
// The unfilled ring behind the arc: the arc's colour at this opacity.
constexpr double kTrackAlpha = 0.25;
// The line's width as a share of the loader's diameter, and its least, in px.
constexpr double kLineWidthShare = 0.07;
constexpr double kLineWidthMinPx = 2;
// How fast the shown progress follows the reported one (one response time in
// every view, the same at any frame rate).
constexpr double kEaseTimeConstantMs = 75;

// Degrees the arc's head has gone clockwise from the top at `nowMs`.
inline double spinAngleDeg(double nowMs)
{
    const double turns = nowMs / kSpinPeriodMs;
    return (turns - std::floor(turns)) * 360.0;
}

inline double lineWidthFor(double diameter) { return qMax(kLineWidthMinPx, diameter * kLineWidthShare); }

// The shown progress on its way to the reported value.
inline double easeProgress(double shown, double reported, double dtMs)
{
    return shown + (reported - shown) * (1 - std::exp(-dtMs / kEaseTimeConstantMs));
}

// The same for QML, which has no constexprs.
class Style : public QObject {
    Q_OBJECT
    Q_PROPERTY(double spinPeriodMs READ spinPeriodMs CONSTANT)
    Q_PROPERTY(double spinSweepDeg READ spinSweepDeg CONSTANT)
    Q_PROPERTY(double trackAlpha READ trackAlpha CONSTANT)

public:
    explicit Style(QObject* parent = nullptr)
        : QObject(parent)
    {
    }
    static Style& instance()
    {
        static Style style;
        return style;
    }
    double spinPeriodMs() const { return kSpinPeriodMs; }
    double spinSweepDeg() const { return kSpinSweepDeg; }
    double trackAlpha() const { return kTrackAlpha; }
    Q_INVOKABLE double spinAngle(double nowMs) const { return spinAngleDeg(nowMs); }
    Q_INVOKABLE double lineWidth(double diameter) const { return lineWidthFor(diameter); }
    Q_INVOKABLE double ease(double shown, double reported, double dtMs) const
    {
        return easeProgress(shown, reported, dtMs);
    }
};

} // namespace Loader
