#include "FrameClock.h"

#include <QGuiApplication>
#include <QScreen>

#include <algorithm>

#include "PowerSaver.h"

namespace Ui {

namespace {
constexpr qreal kMinRefreshHz = 60.0; // never slower than Qt's own default
constexpr qreal kMaxRefreshHz = 500.0; // guards against a bogus reported rate
} // namespace

std::chrono::nanoseconds displayFrameInterval()
{
    qreal hz = kMinRefreshHz;
    for (const QScreen* screen : QGuiApplication::screens())
        hz = std::max(hz, screen->refreshRate());
    hz = std::min(hz, kMaxRefreshHz);
    return std::chrono::nanoseconds(static_cast<qint64>(1e9 / hz));
}

DisplayAnimationDriver::DisplayAnimationDriver(QObject* parent)
    : QAnimationDriver(parent)
{
    // Precise: a coarse timer may fire up to 5% late, which at 6 ms frames
    // means regularly missing a refresh.
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QChronoTimer::timeout, this, &DisplayAnimationDriver::advance);
}

void DisplayAnimationDriver::start()
{
    // Read on every start, so a monitor plugged in or switched to another
    // mode is picked up by the next animation.
    timer_.setInterval(displayFrameInterval());
    timer_.start();
    QAnimationDriver::start();
}

void DisplayAnimationDriver::stop()
{
    timer_.stop();
    QAnimationDriver::stop();
}

AmbientClock& AmbientClock::instance()
{
    static AmbientClock clock;
    return clock;
}

AmbientClock::AmbientClock()
{
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, &AmbientClock::tick);
    connect(&App::PowerSaver::instance(), &App::PowerSaver::changed, this, &AmbientClock::sync);
}

void AmbientClock::acquire()
{
    if (++holders_ == 1)
        sync();
}

void AmbientClock::release()
{
    Q_ASSERT(holders_ > 0);
    if (--holders_ == 0)
        timer_.stop();
}

void AmbientClock::sync()
{
    const auto& saver = App::PowerSaver::instance();
    if (holders_ > 0 && saver.active())
        timer_.start(saver.ambientIntervalMs());
    else
        timer_.stop();
}

AmbientTicker::AmbientTicker(QObject* parent)
    : QObject(parent)
{
    connect(&AmbientClock::instance(), &AmbientClock::tick, this, [this]() {
        if (running_)
            emit frame();
    });
    connect(&display_, &FrameTicker::frame, this, &AmbientTicker::frame);
    connect(&App::PowerSaver::instance(), &App::PowerSaver::changed, this, &AmbientTicker::sync);
}

AmbientTicker::~AmbientTicker() { stop(); }

void AmbientTicker::start()
{
    if (running_)
        return;
    running_ = true;
    AmbientClock::instance().acquire();
    sync();
}

void AmbientTicker::stop()
{
    if (!running_)
        return;
    running_ = false;
    display_.stop();
    AmbientClock::instance().release();
}

void AmbientTicker::sync()
{
    if (!running_)
        return;
    if (App::PowerSaver::instance().active())
        display_.stop();
    else if (display_.state() != QAbstractAnimation::Running)
        display_.start();
}

} // namespace Ui
