#pragma once

#include <QObject>
#include <QPoint>
#include <QPointF>

#include "Debounce.h"

class QWheelEvent;
class QWidget;

namespace Ui {

// Two fingers going sideways on a touchpad, over `viewport`, as a swipe. Which
// way they go is chosen once, as they start: up and down stays the list's
// scroll, and sideways nothing scrolls until they're lifted. A mouse's wheel,
// tilted or turned with a modifier held, is no swipe.
//
// To be made after whatever else takes the viewport's wheel (SmoothScroller):
// the last event filter installed is the first to run.
class WheelSwipe : public QObject {
    Q_OBJECT

public:
    explicit WheelSwipe(QWidget* viewport);

signals:
    void began(const QPoint& pos);
    // How far the content would have gone since the fingers came down, in px.
    void moved(qreal distance);
    // `assumed`: the system doesn't tell when fingers are lifted, they've just
    // been still for a while.
    void released(bool assumed);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum class Way {
        None,
        Sideways,
        Other
    };

    // Whether the event is the swipe's, and nobody else's.
    bool take(const QWheelEvent& event);
    // The fingers lifted, or taken to be.
    void end(bool assumed);

    QWidget* viewport_;
    Way way_ = Way::None;
    QPointF gone_;
    // What a touchpad goes on sending by itself after a swipe.
    bool coasting_ = false;
    Timing::Debounce idle_;
};

} // namespace Ui
