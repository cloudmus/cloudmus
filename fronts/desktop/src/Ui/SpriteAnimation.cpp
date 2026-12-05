#include "SpriteAnimation.h"
#include <QPainter>

#include "PowerSaver.h"

namespace Ui {

SpriteAnimation::SpriteAnimation(
    const QString& strip, int frameCount, int frameMs, QSize size, bool pixelArt, QWidget* parent)
    : QWidget(parent)
    , strip_(strip)
    , frameCount_(qMax(1, frameCount))
    , size_(size)
    , pixelArt_(pixelArt)
    , frameMs_(qMax(1, frameMs))
{
    // A picture of a set size, not something a layout should stretch.
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    timer_.setInterval(frameMs_);
    connect(&App::PowerSaver::instance(), &App::PowerSaver::changed, this, &SpriteAnimation::syncClock);
    connect(&timer_, &QTimer::timeout, this, &SpriteAnimation::tick);
    connect(&ticker_, &AmbientTicker::frame, this, &SpriteAnimation::tick);
}

void SpriteAnimation::syncClock()
{
    if (!isVisible())
        return;
    if (App::PowerSaver::instance().active()) {
        timer_.stop();
        ticker_.start();
    } else {
        ticker_.stop();
        timer_.start();
    }
}

void SpriteAnimation::tick()
{
    const int frame = int((elapsedMs_ + clock_.elapsed()) / frameMs_ % frameCount_);
    if (frame == frame_)
        return;
    frame_ = frame;
    update();
}

void SpriteAnimation::paintEvent(QPaintEvent*)
{
    if (strip_.isNull())
        return;
    const int frameWidth = strip_.width() / frameCount_;
    const QRect source(frame_ * frameWidth, 0, frameWidth, strip_.height());
    // Kept to the frame's proportions, centered.
    const QSize drawn = source.size().scaled(size(), Qt::KeepAspectRatio);
    const QRect target(QPoint((width() - drawn.width()) / 2, (height() - drawn.height()) / 2), drawn);
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform, !pixelArt_);
    painter.drawPixmap(target, strip_, source);
}

void SpriteAnimation::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    clock_.start();
    syncClock();
}

void SpriteAnimation::hideEvent(QHideEvent* event)
{
    QWidget::hideEvent(event);
    elapsedMs_ += clock_.elapsed();
    timer_.stop();
    ticker_.stop();
}

} // namespace Ui
