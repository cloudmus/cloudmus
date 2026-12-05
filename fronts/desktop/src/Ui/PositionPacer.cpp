#include "PositionPacer.h"

#include "PowerSaver.h"

namespace Ui {

PositionPacer::PositionPacer(QObject* parent)
    : QObject(parent)
    , ticker_(this)
{
    connect(&ticker_, &AmbientTicker::frame, this, &PositionPacer::onFrame);
}

void PositionPacer::setPosition(qint64 positionMs, qint64 durationMs)
{
    positionMs_ = positionMs;
    durationMs_ = durationMs;
    schedule();
}

void PositionPacer::setBuffered(qint64 bufferedMs)
{
    bufferedMs_ = bufferedMs;
    schedule();
}

void PositionPacer::schedule()
{
    dirty_ = true;
    if (App::PowerSaver::instance().active())
        ticker_.start();
    else
        flush();
}

void PositionPacer::setPlaying(bool playing)
{
    playing_ = playing;
    flush();
    if (playing_ && App::PowerSaver::instance().active())
        ticker_.start();
}

void PositionPacer::resetTrack(qint64 durationMs)
{
    positionMs_ = 0;
    durationMs_ = durationMs;
    bufferedMs_ = -1;
    flush();
}

void PositionPacer::seek(qint64 positionMs)
{
    positionMs_ = positionMs;
    flush();
}

void PositionPacer::flush()
{
    dirty_ = false;
    if (!playing_ || !App::PowerSaver::instance().active())
        ticker_.stop();
    emit positionReady(positionMs_, durationMs_, bufferedMs_);
}

void PositionPacer::onFrame()
{
    if (dirty_)
        flush();
    if (!playing_ || !App::PowerSaver::instance().active())
        ticker_.stop();
}

} // namespace Ui
