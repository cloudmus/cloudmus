#include "Snow.h"

#include <algorithm>

#include "PowerSaver.h"
#include "Season.h"

namespace Holiday {

namespace {
// After a stall it goes on from where it was, not a leap further.
constexpr qreal kLongestStepMs = 100;
}

Snow::Snow(QObject* parent)
    : QObject(parent)
{
    connect(&Power::PowerSaver::instance(), &Power::PowerSaver::changed, this, &Snow::update);
}

bool Snow::inSeason() { return isNow(); }

void Snow::setAllowed(bool allowed)
{
    if (allowed == allowed_)
        return;
    allowed_ = allowed;
    update();
}

void Snow::setShown(bool shown)
{
    if (shown == shown_)
        return;
    shown_ = shown;
    update();
}

void Snow::setPlaying(bool playing)
{
    if (playing == playing_)
        return;
    playing_ = playing;
    update();
}

void Snow::setTrack(const QString& track)
{
    if (track == track_)
        return;
    track_ = track;
    snowfall_.collapse();
    update();
}

void Snow::setScene(const QSizeF& size, const QRectF& cover, qreal headroom)
{
    snowfall_.setScene(size, cover, headroom);
    update();
}

void Snow::collapse()
{
    snowfall_.collapse();
    update();
}

void Snow::collapseAt(const QPointF& point)
{
    snowfall_.collapse(point.x());
    update();
}

void Snow::beat(float strength)
{
    if (wantsBeats_)
        snowfall_.beat(strength);
}

void Snow::update()
{
    using Mode = Snowfall::Mode;
    // The date is looked at anew on every change: a track is enough to notice
    // that the holidays are over.
    const bool on = allowed_ && !track_.isEmpty() && inSeason();
    snowfall_.setMode(!on                            ? Mode::Off
            : Power::PowerSaver::instance().active() ? Mode::Still
            : playing_                               ? Mode::Falling
                                                     : Mode::Resting);
    const bool run = shown_ && !snowfall_.isSettled();
    setRunning(run);
    const bool wants = run && snowfall_.mode() == Mode::Falling;
    if (wants != wantsBeats_) {
        wantsBeats_ = wants;
        emit wantsBeatsChanged(wants);
    }
    emit stateChanged();
    emit changed();
}

void Snow::setRunning(bool running)
{
    if (running == running_)
        return;
    running_ = running;
    if (running)
        clock_.start();
    emit runningChanged(running);
}

void Snow::frame()
{
    if (!running_)
        return;
    // Not in whole milliseconds: at 90 Hz the rounding alone would be a jerk.
    const qreal passedMs = clock_.nsecsElapsed() / 1000000.0;
    clock_.start();
    snowfall_.step(std::min(passedMs, kLongestStepMs));
    if (snowfall_.isSettled())
        setRunning(false);
    emit changed();
}

} // namespace Holiday
