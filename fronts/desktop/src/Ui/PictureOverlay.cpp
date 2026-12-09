#include "PictureOverlay.h"

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVariantAnimation>

#include <algorithm>
#include <cmath>

#include "Spacing.h"

namespace Ui {

namespace {
// Out over the window and back, as on mobile.
constexpr int kGrowMs = 320;
constexpr qreal kBackdropAlpha = 1;
constexpr qreal kMaxZoom = 8;
// A notch of the wheel eased into, and short enough to keep up with the next.
constexpr int kZoomMs = 180;
// Of the way, the last part by its place, where a photo melts into it.
constexpr qreal kMelting = 0.35;
} // namespace

PictureOverlay::PictureOverlay(QWidget* window, QWidget* returnFocus)
    : QWidget(window)
    , returnFocus_(returnFocus)
    , motion_(new QVariantAnimation(this))
    , zooming_(new QVariantAnimation(this))
{
    zooming_->setDuration(kZoomMs);
    zooming_->setEasingCurve(QEasingCurve::OutCubic);
    zooming_->setStartValue(0.0);
    zooming_->setEndValue(1.0);
    connect(zooming_, &QVariantAnimation::valueChanged, this,
        [this](const QVariant& value) { zoomStep(value.toReal()); });
    setObjectName(QStringLiteral("pictureOverlay"));
    setFocusPolicy(Qt::StrongFocus);
    // It paints what's under it from a picture of it (under_): repainting
    // the window under it for each frame of the way and of zooming is what
    // made them stutter.
    setAttribute(Qt::WA_OpaquePaintEvent);
    window->installEventFilter(this);
    setGeometry(window->rect());
    motion_->setEasingCurve(QEasingCurve::OutCubic);
    connect(motion_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        progress_ = value.toReal();
        update();
    });
    connect(motion_, &QVariantAnimation::finished, this, [this]() {
        if (!open_)
            deleteLater();
    });
}

void PictureOverlay::goTo(qreal progress)
{
    motion_->stop();
    motion_->setDuration(kGrowMs);
    motion_->setStartValue(progress_);
    motion_->setEndValue(progress);
    motion_->start();
}

void PictureOverlay::present(const QRect& from, const QPixmap& picture)
{
    open_ = true;
    from_ = from;
    picture_ = picture;
    grabUnder();
    show();
    raise();
    setFocus(Qt::PopupFocusReason);
    goTo(1);
}

void PictureOverlay::setPicture(const QPixmap& picture)
{
    if (!open_ || picture.isNull())
        return;
    picture_ = picture;
    update();
}

void PictureOverlay::dismiss(const QRect& from)
{
    if (!open_)
        return;
    open_ = false;
    zooming_->stop();
    if (from.isValid())
        from_ = from;
    // What's under it can be used again at once (it shows as it is now, and
    // as it was left once the overlay's gone).
    setAttribute(Qt::WA_TransparentForMouseEvents);
    grabUnder();
    if (hasFocus() && returnFocus_ != nullptr && returnFocus_->isVisible())
        returnFocus_->setFocus(Qt::PopupFocusReason);
    goTo(0);
}

void PictureOverlay::grabUnder()
{
    // The window without this: its own background, then each of the other
    // widgets on it, bottom to top.
    QWidget* window = parentWidget();
    const qreal ratio = window->devicePixelRatioF();
    under_ = QPixmap(window->size() * ratio);
    under_.setDevicePixelRatio(ratio);
    under_.fill(Qt::transparent);
    QPainter painter(&under_);
    window->render(&painter, { }, { }, QWidget::DrawWindowBackground);
    for (QObject* child : window->children()) {
        auto* widget = qobject_cast<QWidget*>(child);
        if (widget != nullptr && widget != this && !widget->isWindow() && widget->isVisible())
            // As over the window: the window's background, not one of its own.
            widget->render(&painter, widget->pos(), { }, QWidget::DrawChildren);
    }
}

QRect PictureOverlay::placeFor(const QSizeF& picture) const
{
    const QSizeF room = QSizeF(size()).shrunkBy(QMarginsF(
        Theme::Spacing::space5, Theme::Spacing::space5, Theme::Spacing::space5, Theme::Spacing::space5));
    QRect place(QPoint(), picture.scaled(room.expandedTo({ 1, 1 }), Qt::KeepAspectRatio).toSize().expandedTo({ 1, 1 }));
    place.moveCenter(rect().center());
    return place;
}

void PictureOverlay::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    // Source: on a see-through (glass) window it's as see-through as the window was.
    painter.setCompositionMode(QPainter::CompositionMode_Source);
    painter.drawPixmap(0, 0, under_);
    painter.setCompositionMode(QPainter::CompositionMode_SourceOver);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.setRenderHint(QPainter::Antialiasing);
    QColor shade(Qt::black);
    shade.setAlphaF(kBackdropAlpha * progress_);
    painter.fillRect(rect(), shade);
    if (picture_.isNull())
        return;

    const QRectF rest(placeFor(picture_.deviceIndependentSize()));
    const qreal t = progress_;
    const auto between = [t](qreal a, qreal b) { return a + (b - a) * t; };
    // Going back into its place, it goes back to its size too.
    const qreal zoom = between(1, zoom_);
    const QSizeF size(between(from_.width(), rest.width()) * zoom, between(from_.height(), rest.height()) * zoom);
    const QPointF center = QPointF(between(QRectF(from_).center().x(), rest.center().x()),
                               between(QRectF(from_).center().y(), rest.center().y()))
        + pan_ * t;
    const QRectF target(center - QPointF(size.width() / 2, size.height() / 2), size);

    // The part of the picture that fills it: the middle in a square place, all
    // of it over the window.
    const QSizeF whole(picture_.size());
    const QSizeF part = target.size().scaled(whole, Qt::KeepAspectRatio);
    const QRectF source(QPointF((whole.width() - part.width()) / 2, (whole.height() - part.height()) / 2), part);

    if (photo_)
        painter.setOpacity(std::clamp(t / kMelting, 0.0, 1.0));
    if (const qreal radius = placeRadius_ * (1 - t); radius > 0.5) {
        QPainterPath clip;
        clip.addRoundedRect(target, radius, radius);
        painter.setClipPath(clip);
    }
    painter.drawPixmap(target, picture_, source);
}

bool PictureOverlay::event(QEvent* event)
{
    // No shortcut (play/pause, closing a dialog) acts from under it.
    if (event->type() == QEvent::ShortcutOverride && open_) {
        event->accept();
        return true;
    }
    return QWidget::event(event);
}

bool PictureOverlay::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Resize && watched == parentWidget()) {
        setGeometry(parentWidget()->rect());
        grabUnder();
        panTo(pan_);
        if (onResized)
            onResized();
    }
    return QWidget::eventFilter(watched, event);
}

bool PictureOverlay::focusNextPrevChild(bool) { return false; }

void PictureOverlay::requestClose()
{
    if (onCloseRequested)
        onCloseRequested();
    else
        dismiss();
}

void PictureOverlay::zoomTo(qreal zoom, const QPointF& at)
{
    zoom = std::clamp(zoom, 1.0, kMaxZoom);
    if (!photo_ || !open_ || qFuzzyCompare(zoom, targetZoom_))
        return;
    // On from wherever it has got to.
    zooming_->stop();
    fromZoom_ = zoom_;
    fromPan_ = pan_;
    targetZoom_ = zoom;
    anchor_ = at - QRectF(rect()).center();
    zooming_->start();
}

void PictureOverlay::zoomStep(qreal progress)
{
    // The place follows the size in a straight line, for what's under the
    // mouse to stay there all the way.
    zoom_ = fromZoom_ + (targetZoom_ - fromZoom_) * progress;
    panTo(anchor_ - (anchor_ - fromPan_) * (zoom_ / fromZoom_));
    setCursor(zoom_ > 1 ? Qt::OpenHandCursor : Qt::ArrowCursor);
}

void PictureOverlay::panTo(const QPointF& pan)
{
    const QSizeF shown = QSizeF(placeFor(picture_.isNull() ? QSizeF(1, 1) : picture_.deviceIndependentSize()).size())
        * zoom_;
    const qreal roomX = std::max(0.0, (shown.width() - width()) / 2);
    const qreal roomY = std::max(0.0, (shown.height() - height()) / 2);
    pan_ = { std::clamp(pan.x(), -roomX, roomX), std::clamp(pan.y(), -roomY, roomY) };
    update();
}

void PictureOverlay::keyPressEvent(QKeyEvent* event)
{
    switch (event->key()) {
        case Qt::Key_Escape:
        case Qt::Key_Return:
        case Qt::Key_Enter:
        case Qt::Key_Space:
            requestClose();
            break;
        default:
            break;
    }
    event->accept();
}

void PictureOverlay::mousePressEvent(QMouseEvent* event)
{
    event->accept();
    if (event->button() != Qt::LeftButton)
        return;
    // A hand on it stops it where it is.
    zooming_->stop();
    targetZoom_ = zoom_;
    pressed_ = true;
    dragged_ = false;
    pressedAt_ = event->position();
    pressedPan_ = pan_;
}

void PictureOverlay::mouseMoveEvent(QMouseEvent* event)
{
    event->accept();
    if (!pressed_)
        return;
    const QPointF moved = event->position() - pressedAt_;
    if (!dragged_ && moved.manhattanLength() < QApplication::startDragDistance())
        return;
    dragged_ = true;
    if (zoom_ > 1) {
        setCursor(Qt::ClosedHandCursor);
        panTo(pressedPan_ + moved);
    }
}

void PictureOverlay::mouseReleaseEvent(QMouseEvent* event)
{
    event->accept();
    if (event->button() != Qt::LeftButton || !pressed_)
        return;
    pressed_ = false;
    if (dragged_)
        setCursor(zoom_ > 1 ? Qt::OpenHandCursor : Qt::ArrowCursor);
    else
        requestClose();
}

void PictureOverlay::wheelEvent(QWheelEvent* event)
{
    event->accept();
    // By what it turned, a touchpad's small steps included: a notch is 120.
    // From where it's heading: quick notches add up.
    zoomTo(targetZoom_ * std::pow(1.25, event->angleDelta().y() / 120.0), event->position());
}

} // namespace Ui
