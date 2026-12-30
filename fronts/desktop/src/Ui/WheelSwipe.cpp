#include "WheelSwipe.h"

#include <QApplication>
#include <QWheelEvent>
#include <QWidget>

#include <cmath>
#include <utility>

namespace Ui {

namespace {
// Where the system doesn't tell the fingers were lifted: this long without a
// move. Shorter, and a pause in a slow swipe would end it.
constexpr int kIdleMs = 200;
constexpr int kNotch = 120;
// How far a notch's worth of angle is on a touchpad that tells no pixels: what
// Windows scrolls by, and libinput's scroll distance under X11.
#ifdef Q_OS_WIN
constexpr qreal kNotchPx = 100;
#else
constexpr qreal kNotchPx = 15;
#endif

QPointF distanceOf(const QWheelEvent& event)
{
    if (!event.pixelDelta().isNull())
        return event.pixelDelta();
    return QPointF(event.angleDelta()) * kNotchPx / kNotch;
}

bool isMouseWheel(const QWheelEvent& event)
{
    const QPoint angle = event.angleDelta();
    return event.phase() == Qt::NoScrollPhase && angle.x() % kNotch == 0 && angle.y() % kNotch == 0;
}
} // namespace

WheelSwipe::WheelSwipe(QWidget* viewport)
    : QObject(viewport)
    , viewport_(viewport)
    , idle_(kIdleMs, [this]() { end(true); })
{
    viewport_->installEventFilter(this);
}

bool WheelSwipe::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == viewport_ && event->type() == QEvent::Wheel && take(*static_cast<QWheelEvent*>(event))) {
        event->accept();
        return true;
    }
    return QObject::eventFilter(watched, event);
}

bool WheelSwipe::take(const QWheelEvent& event)
{
    switch (event.phase()) {
        case Qt::ScrollBegin:
            end(false);
            coasting_ = false;
            break;
        case Qt::ScrollMomentum:
            if (way_ == Way::Sideways) {
                end(false);
                coasting_ = true;
            }
            return coasting_;
        case Qt::ScrollEnd: {
            const bool ours = way_ == Way::Sideways || coasting_;
            end(false);
            coasting_ = false;
            return ours;
        }
        default:
            break;
    }

    if (way_ == Way::None && (event.modifiers() != Qt::NoModifier || isMouseWheel(event)))
        return false;
    if (event.phase() == Qt::NoScrollPhase)
        idle_.trigger();
    if (way_ == Way::Other)
        return false;

    gone_ += distanceOf(event);
    if (way_ == Way::None) {
        if (gone_.manhattanLength() < QApplication::startDragDistance())
            return false;
        way_ = std::abs(gone_.x()) > std::abs(gone_.y()) ? Way::Sideways : Way::Other;
        if (way_ == Way::Other)
            return false;
        emit began(event.position().toPoint());
    }
    emit moved(gone_.x());
    return true;
}

void WheelSwipe::end(bool assumed)
{
    idle_.cancel();
    gone_ = { };
    if (std::exchange(way_, Way::None) == Way::Sideways)
        emit released(assumed);
}

} // namespace Ui
