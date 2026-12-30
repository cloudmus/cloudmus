#pragma once

#include <QElapsedTimer>
#include <QSvgRenderer>

#include "FrameClock.h"
#include <QWidget>

namespace ViewModel {
class AudioPulse;
class LogoSound;
}

namespace Ui {

// The CloudMus logo that swells on each beat of the music. Painted from the
// SVG at the current scale (sharp, not a stretched pixmap), inside a widget
// with room for the largest swell — so growing neither clips it nor moves
// the layout around it. A click plays the logo's sound, and it swells hard
// on each of the sound's strikes.
class PulsingLogo : public QWidget {
    Q_OBJECT

public:
    // `side`: the logo's resting size.
    PulsingLogo(ViewModel::AudioPulse& pulse, ViewModel::LogoSound& sound, int side,
        bool holidayMood, QWidget* parent = nullptr);

    // Where the logo's center is, in this widget's parent's coordinates.
    QPoint centerInParent() const { return geometry().center(); }

protected:
    void paintEvent(QPaintEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;

private:
    void sample();
    void requestFrame();
    ViewModel::AudioPulse& pulse_;
    ViewModel::LogoSound& sound_;
    QSvgRenderer renderer_;
    QSvgRenderer hat_; // loaded only for the holidays
    int side_;
    FrameTicker ticker_;
    QElapsedTimer clock_;
    qint64 beatMs_ = -1000;
    qint64 strikeMs_ = -1000;
    qreal beat_ = 0;
    qreal strike_ = 0;
    qreal scale_ = 1;
};

} // namespace Ui
