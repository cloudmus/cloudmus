#include "AmbientClock.h"

#include "PowerSaver.h"

namespace Power {

AmbientClock& AmbientClock::instance()
{
    static AmbientClock clock;
    return clock;
}

AmbientClock::AmbientClock(QObject* parent)
    : QObject(parent)
{
    clock_.start();
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, [this] { emit tick(nowMs()); });
    connect(&Power::PowerSaver::instance(), &Power::PowerSaver::changed, this, &AmbientClock::sync);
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
    const auto& saver = Power::PowerSaver::instance();
    if (holders_ > 0 && saver.active())
        timer_.start(saver.ambientIntervalMs());
    else
        timer_.stop();
}

} // namespace Power
