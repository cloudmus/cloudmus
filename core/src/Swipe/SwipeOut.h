#pragma once

#include <QObject>

#include <cmath>

namespace Swipe {

// When a queue row swiped sideways leaves the queue, once for both fronts (the
// desktop's Ui::QueueListView, the mobile's MainPage.qml).

// Let go past this share of its width, it leaves.
constexpr double kWidthShare = 1.0 / 3;
// Or thrown the way it has gone, faster than this, in px/s at a scale of 1.
constexpr double kThrowVelocity = 1200;
// How long it takes to leave, or to come back, and the rest to close up.
constexpr int kSettleMs = 160;

inline bool leaves(double distance, double width, double velocity, double scale = 1)
{
    const bool thrown = std::abs(velocity) > kThrowVelocity * scale && velocity * distance > 0;
    return std::abs(distance) > width * kWidthShare || thrown;
}

// The same for QML, which has no constexprs.
class OutRule : public QObject {
    Q_OBJECT
    Q_PROPERTY(int settleMs READ settleMs CONSTANT)

public:
    explicit OutRule(QObject* parent = nullptr)
        : QObject(parent)
    {
    }
    static OutRule& instance()
    {
        static OutRule rule;
        return rule;
    }
    int settleMs() const { return kSettleMs; }
    Q_INVOKABLE bool leaves(double distance, double width, double velocity, double scale) const
    {
        return Swipe::leaves(distance, width, velocity, scale);
    }
};

} // namespace Swipe
