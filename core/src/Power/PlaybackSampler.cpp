#include "PlaybackSampler.h"

#include <algorithm>

#include "AmbientClock.h"
#include "PowerSaver.h"

namespace Power {

PlaybackSampler::PlaybackSampler(QObject* parent)
    : QObject(parent)
{
    connect(&AmbientClock::instance(), &AmbientClock::tick, this, &PlaybackSampler::frame);
    connect(&PowerSaver::instance(), &PowerSaver::changed, this, &PlaybackSampler::flush);
}

PlaybackSampler::~PlaybackSampler()
{
    if (held_)
        AmbientClock::instance().release();
}

void PlaybackSampler::setEnabled(bool enabled)
{
    if (enabled_ == enabled)
        return;
    enabled_ = enabled;
    if (dirty_)
        schedule();
    else
        sync();
}

void PlaybackSampler::setPosition(qint64 positionMs, qint64 durationMs)
{
    moveTo(positionMs);
    duration_ = durationMs;
    if (seekPending_) {
        seekPending_ = false;
        flush();
        emit resetApplied();
    } else {
        schedule();
    }
}

void PlaybackSampler::setDuration(qint64 durationMs)
{
    duration_ = durationMs;
    schedule();
}

void PlaybackSampler::setBuffered(qint64 bufferedMs)
{
    buffered_ = bufferedMs;
    schedule();
}

void PlaybackSampler::setPlaying(bool playing)
{
    // Go on from where the estimate got to, not from the last report.
    moveTo(playing_ && extrapolating_ ? position_ + qint64(AmbientClock::instance().nowMs() - reportedAt_) : position_);
    playing_ = playing;
    flush();
    emit resetApplied();
}

void PlaybackSampler::seek(qint64 positionMs)
{
    seekPending_ = true;
    moveTo(positionMs);
    flush();
    emit resetApplied();
}

void PlaybackSampler::reset(qint64 positionMs, qint64 durationMs, qint64 bufferedMs, bool playing)
{
    seekPending_ = false;
    moveTo(positionMs);
    duration_ = durationMs;
    buffered_ = bufferedMs;
    playing_ = playing;
    flush();
    emit resetApplied();
}

void PlaybackSampler::frame()
{
    if (enabled_ && (dirty_ || (playing_ && extrapolating_)))
        flush();
}

void PlaybackSampler::moveTo(qint64 positionMs)
{
    position_ = positionMs;
    reportedAt_ = AmbientClock::instance().nowMs();
}

void PlaybackSampler::schedule()
{
    dirty_ = true;
    if (enabled_ && !PowerSaver::instance().active())
        flush();
    else
        sync();
}

void PlaybackSampler::flush()
{
    shownPosition_ = position_;
    if (extrapolating_) {
        if (playing_)
            shownPosition_ += qint64(AmbientClock::instance().nowMs() - reportedAt_);
        shownPosition_ = std::clamp(shownPosition_, qint64(0), std::max(qint64(0), duration_));
    }
    shownDuration_ = duration_;
    shownBuffered_ = buffered_;
    dirty_ = false;
    sync();
    emit positionReady(shownPosition_, shownDuration_, shownBuffered_);
}

void PlaybackSampler::sync()
{
    const bool hold = enabled_ && PowerSaver::instance().active() && (playing_ || dirty_);
    if (hold == held_)
        return;
    held_ = hold;
    if (held_)
        AmbientClock::instance().acquire();
    else
        AmbientClock::instance().release();
}

} // namespace Power
