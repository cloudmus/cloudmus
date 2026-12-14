#include "ViewSession.h"

#include <ctime>

#include "Core.h"

namespace ViewModel {

namespace {
// Not QElapsedTimer: its monotonic clock stands still while the device sleeps,
// and an hour-old notice would look fresh.
qint64 bootTimeMs()
{
    timespec time { };
    clock_gettime(CLOCK_BOOTTIME, &time);
    return qint64(time.tv_sec) * 1000 + time.tv_nsec / 1000000;
}
} // namespace

ViewSession::ViewSession(App::Core& core, QObject* parent)
    : QObject(parent)
    , clock_(bootTimeMs)
{
    connect(&core.messages(), &Messages::posted, this,
        [this](Messages::Kind kind, const QString& text, const QString& details) { post(int(kind), text, details); });
}

void ViewSession::show(int serial)
{
    shown_ = true;
    emit pausedChanged(false);
    const qint64 now = clock_();
    const QList<Notice> held = std::exchange(held_, { });
    for (const Notice& notice : held) {
        if (now - notice.at <= noticeLifetimeMs)
            emit message(notice.kind, notice.text, notice.details);
    }
    if (shownSerial_ == serial)
        return;
    shownSerial_ = serial;
    emit shownSerialChanged();
}

void ViewSession::hide()
{
    shown_ = false;
    emit pausedChanged(true);
}

void ViewSession::post(int kind, const QString& text, const QString& details)
{
    if (shown_) {
        emit message(kind, text, details);
        return;
    }
    // Said again: once, as of now.
    held_.removeIf(
        [&](const Notice& held) { return held.kind == kind && held.text == text && held.details == details; });
    held_.append({ kind, text, details, clock_() });
    if (held_.size() > maxNotices)
        held_.removeFirst();
}

} // namespace ViewModel
