#include "PictureOverlay.h"

#include <QApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QVariantAnimation>

#include <algorithm>
#include <cmath>

#include "Icons.h"
#include "Radius.h"
#include "Spacing.h"
#include "Typography.h"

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
constexpr int kCaptionIcon = 14;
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
    setMouseTracking(true);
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
    picture_ = picture;
    place_ = from;
    from_ = fittedIn(from);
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
    // Its shape is known now, maybe only now.
    from_ = fittedIn(place_);
    update();
}

QRect PictureOverlay::fittedIn(const QRect& place) const
{
    if (!fitsPlace_ || picture_.isNull() || place.isEmpty())
        return place;
    const QSize shape = picture_.size();
    QRect fitted(QPoint(), QSize(shape).scaled(place.size(), Qt::KeepAspectRatio).expandedTo({ 1, 1 }));
    fitted.moveCenter(place.center());
    return fitted;
}

void PictureOverlay::dismiss(const QRect& from)
{
    if (!open_)
        return;
    open_ = false;
    zooming_->stop();
    if (from.isValid()) {
        place_ = from;
        from_ = fittedIn(from);
    }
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
    if (const qreal radius = from_ != place_ ? 0 : placeRadius_ * (1 - t); radius > 0.5) {
        QPainterPath clip;
        clip.addRoundedRect(target, radius, radius);
        painter.setClipPath(clip);
    }
    painter.drawPixmap(target, picture_, source);
    painter.setClipping(false);
    painter.setOpacity(std::clamp(t / kMelting, 0.0, 1.0));
    paintCaption(painter);
}

void PictureOverlay::setCaption(const Covers::ImageCaption& caption)
{
    caption_ = caption.lines();
    hoveredLine_ = -1;
    update();
}

namespace {
QFont captionFont(int line)
{
    return Theme::font(line == 0 ? Theme::TextStyle::Title : Theme::TextStyle::BodySecondary);
}
} // namespace

PictureOverlay::CaptionLayout PictureOverlay::captionLayout() const
{
    CaptionLayout layout;
    if (caption_.isEmpty())
        return layout;
    // Room for the shadow around the text, no plate under it.
    constexpr int pad = Theme::Spacing::space2;
    const int outer = Theme::Spacing::space5;
    const int room = std::max(1, width() - 2 * outer - 2 * pad - kCaptionIcon - Theme::Spacing::space2);
    int textWidth = 0;
    int height = 0;
    QList<QSize> sizes;
    for (int i = 0; i < caption_.size(); ++i) {
        const QFontMetrics metrics(captionFont(i));
        // A little over what the text measures: a line that's just short of it is cut.
        const int w = std::min(room, metrics.horizontalAdvance(caption_[i].text) + Theme::Spacing::space1);
        sizes.append({ w, std::max(metrics.height(), kCaptionIcon) });
        textWidth = std::max(textWidth, w);
        height += sizes.last().height();
    }
    height += (caption_.size() - 1) * Theme::Spacing::space1 / 2;
    const QSize plate(textWidth + kCaptionIcon + Theme::Spacing::space2 + 2 * pad, height + 2 * pad);
    layout.plate = QRect(QPoint(outer, this->height() - outer - plate.height()), plate);
    int y = layout.plate.top() + pad;
    for (const QSize& size : sizes) {
        // All the plate's width: the text has what the longest line has.
        layout.lines.append(
            QRect(layout.plate.left() + pad, y, kCaptionIcon + Theme::Spacing::space2 + textWidth, size.height()));
        y += size.height() + Theme::Spacing::space1 / 2;
    }
    return layout;
}

int PictureOverlay::captionLineAt(const QPointF& pos) const
{
    const CaptionLayout layout = captionLayout();
    for (int i = 0; i < layout.lines.size(); ++i)
        if (layout.lines[i].contains(pos.toPoint()))
            return i;
    return -1;
}

void PictureOverlay::paintCaption(QPainter& painter) const
{
    const CaptionLayout layout = captionLayout();
    if (layout.lines.isEmpty())
        return;
    // White text and icons with no plate under them, as little over the picture
    // as can be: drawn apart first, for a soft shadow of them to go under.
    const qreal ratio = devicePixelRatioF();
    QImage ink(layout.plate.size() * ratio, QImage::Format_ARGB32_Premultiplied);
    ink.setDevicePixelRatio(ratio);
    ink.fill(Qt::transparent);
    {
        QPainter at(&ink);
        at.setRenderHint(QPainter::Antialiasing);
        at.translate(-layout.plate.topLeft());
        for (int i = 0; i < layout.lines.size(); ++i) {
            const QRect line = layout.lines[i];
            QPixmap icon = Theme::icon(caption_[i].icon, Theme::IconColor::Ink, kCaptionIcon)
                               .pixmap(QSize(kCaptionIcon, kCaptionIcon), ratio);
            {
                QPainter tint(&icon);
                tint.setCompositionMode(QPainter::CompositionMode_SourceIn);
                tint.fillRect(icon.rect(), Qt::white);
            }
            at.drawPixmap(
                QRect(line.left(), line.top() + (line.height() - kCaptionIcon) / 2, kCaptionIcon, kCaptionIcon), icon);
            QFont font = captionFont(i);
            font.setUnderline(i == hoveredLine_);
            at.setFont(font);
            const QRect text(line.left() + kCaptionIcon + Theme::Spacing::space2, line.top(),
                line.width() - kCaptionIcon - Theme::Spacing::space2, line.height());
            at.setPen(i == 0 ? QColor(Qt::white) : QColor(255, 255, 255, 230));
            at.drawText(text, Qt::AlignLeft | Qt::AlignVCenter,
                QFontMetrics(font).elidedText(caption_[i].text, Qt::ElideRight, text.width()));
        }
    }
    // The shadow: the same shapes in black, blurred by going small and back.
    QImage shadow = ink;
    {
        QPainter dark(&shadow);
        dark.setCompositionMode(QPainter::CompositionMode_SourceIn);
        dark.fillRect(shadow.rect(), Qt::black);
    }
    constexpr int blur = 4;
    shadow = shadow.scaled(shadow.size() / blur, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                 .scaled(shadow.size(), Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
    shadow.setDevicePixelRatio(ratio);
    painter.save();
    const qreal opacity = painter.opacity() * progress_;
    painter.setOpacity(opacity * 0.9);
    painter.drawImage(layout.plate.topLeft() + QPoint(0, 1), shadow);
    painter.drawImage(layout.plate.topLeft() + QPoint(0, 1), shadow);
    painter.setOpacity(opacity);
    painter.drawImage(layout.plate.topLeft(), ink);
    painter.restore();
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
    pressedLine_ = captionLineAt(event->position());
}

void PictureOverlay::mouseMoveEvent(QMouseEvent* event)
{
    event->accept();
    if (!pressed_) {
        const int line = captionLineAt(event->position());
        if (line != hoveredLine_) {
            hoveredLine_ = line;
            setCursor(line >= 0 ? Qt::PointingHandCursor : zoom_ > 1 ? Qt::OpenHandCursor : Qt::ArrowCursor);
            update();
        }
        return;
    }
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
    else if (pressedLine_ >= 0 && pressedLine_ == captionLineAt(event->position())) {
        if (onCaptionClicked)
            onCaptionClicked(caption_[pressedLine_].target);
    } else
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
