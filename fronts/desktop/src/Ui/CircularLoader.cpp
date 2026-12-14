#include "CircularLoader.h"

#include <QEvent>
#include <QPainter>

#include <cmath>

#include "FrameClock.h"
#include "Icons.h"
#include "LoaderStyle.h"
#include "PowerSaver.h"
#include "Tokens.h"

namespace Ui {

CircularLoader::CircularLoader(QWidget* parent)
    : QWidget(parent)
    , ticker_(new AmbientTicker(this))
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setFocusPolicy(Qt::NoFocus);
    hide();
    clock_.start();
    spinClock_.start();
    Theme::followTheme(this, [this]() { update(); });
    connect(ticker_, &AmbientTicker::frame, this, [this]() {
        if (pending_)
            apply();
        const double dtMs = clock_.restart();
        if (progress_ >= 0) {
            shown_ = Loader::easeProgress(shown_, progress_, dtMs);
            if (std::abs(progress_ - shown_) < 0.001)
                shown_ = progress_;
        }
        if (!needsAnimation())
            ticker_->stop();
        update();
    });
}

void CircularLoader::attachTo(QWidget* round)
{
    setParent(round);
    round->installEventFilter(this);
    setGeometry(round->rect());
    raise();
}

void CircularLoader::setColor(const std::optional<QColor>& color)
{
    color_ = color;
    update();
}

void CircularLoader::setActive(bool active, double progress)
{
    if (wantedActive_ == active && wantedProgress_ == progress)
        return;
    wantedActive_ = active;
    wantedProgress_ = progress;
    pending_ = true;
    if (Power::PowerSaver::instance().active()) {
        startTicker();
        return;
    }
    apply();
    if (needsAnimation())
        startTicker();
    else
        ticker_->stop();
    setVisible(active_);
    update();
}

void CircularLoader::apply()
{
    pending_ = false;
    // A report below what's shown (a new download) starts again rather than
    // drawing the ring back.
    if (!active_ || progress_ < 0 || wantedProgress_ < shown_)
        shown_ = qMax(0.0, wantedProgress_);
    active_ = wantedActive_;
    progress_ = wantedProgress_;
    setVisible(active_);
}

bool CircularLoader::needsAnimation() const
{
    return pending_ || (active_ && (progress_ < 0 || std::abs(progress_ - shown_) >= 0.001));
}

void CircularLoader::startTicker()
{
    if (!ticker_->isRunning()) {
        clock_.restart();
        ticker_->start();
    }
}

bool CircularLoader::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Resize && watched == parentWidget())
        setGeometry(parentWidget()->rect());
    return QWidget::eventFilter(watched, event);
}

void CircularLoader::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    if (needsAnimation())
        startTicker();
}

void CircularLoader::paintEvent(QPaintEvent*)
{
    if (!active_)
        return;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const double diameter = qMin(width(), height());
    const double lineWidth = Loader::lineWidthFor(diameter);
    // Inside the edge, so that the ring never leaves what it rings.
    const QRectF ring = QRectF(QPointF((width() - diameter) / 2, (height() - diameter) / 2), QSizeF(diameter, diameter))
                            .adjusted(lineWidth / 2, lineWidth / 2, -lineWidth / 2, -lineWidth / 2);
    QColor color = color_.value_or(Theme::palette().accent);
    QColor track = color;
    track.setAlphaF(color.alphaF() * Loader::kTrackAlpha);
    painter.setPen(QPen(track, lineWidth));
    painter.drawEllipse(ring);
    QPen arc(color, lineWidth);
    arc.setCapStyle(Qt::RoundCap);
    painter.setPen(arc);
    // Qt's angles: 1/16 degree, counter-clockwise from 3 o'clock; the loader's
    // go clockwise from 12.
    if (progress_ < 0) {
        const double head = Loader::spinAngleDeg(spinClock_.elapsed());
        painter.drawArc(ring, int((90.0 - head) * 16), -int(Loader::kSpinSweepDeg * 16));
    } else {
        painter.drawArc(ring, 90 * 16, -int(qBound(0.0, shown_, 1.0) * 360 * 16));
    }
}

} // namespace Ui
