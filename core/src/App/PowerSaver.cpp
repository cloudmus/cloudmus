#include "PowerSaver.h"

#include <QtMath>

#include <algorithm>
#include <cstdlib>

namespace App {

PowerSaver::PowerSaver(QObject* parent)
    : QObject(parent)
{
}

PowerSaver& PowerSaver::instance()
{
    static PowerSaver saver;
    return saver;
}

QList<int> PowerSaver::fpsChoices() { return { 2, 5, 10, 15, 30, 60 }; }

void PowerSaver::setMode(Mode mode)
{
    if (mode_ == mode)
        return;
    mode_ = mode;
    emit changed();
}

void PowerSaver::setFps(int fps)
{
    // Any whole rate will do; the settings only offer a few. At least one
    // frame a second, so the interval stays finite.
    fps = std::clamp(fps, kMinFps, kMaxFps);
    if (fps_ == fps)
        return;
    fps_ = fps;
    emit changed();
}

void PowerSaver::setSystemSaving(bool saving)
{
    if (systemSaving_ == saving)
        return;
    systemSaving_ = saving;
    emit changed();
}

int PowerSaver::ambientIntervalMs() const { return active() ? qRound(1000.0 / fps_) : 0; }

int PowerSaver::ambientInterval(int normalMs) const
{
    return active() ? std::max(normalMs, ambientIntervalMs()) : normalMs;
}

} // namespace App
