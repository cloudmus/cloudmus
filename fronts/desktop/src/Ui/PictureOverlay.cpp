#include "PictureOverlay.h"

#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>

#include <algorithm>

#include "Spacing.h"

namespace Ui {

namespace {
// Out over the window and back, as on mobile.
constexpr int kGrowMs = 320;
constexpr qreal kBackdropAlpha = 0.94;

TransitionEffect effect(const LayerState& state) { return { kGrowMs, QEasingCurve::OutCubic, state }; }
} // namespace

PictureOverlay::PictureOverlay(QWidget* window, QWidget* returnFocus)
    : QWidget(window)
    , returnFocus_(returnFocus)
    , backdrop_(this, effect({ 0.0 }), effect({ 0.0 }))
    , picture_(this, effect({ }), effect({ }))
{
    setObjectName(QStringLiteral("pictureOverlay"));
    setFocusPolicy(Qt::StrongFocus);
    setCursor(Qt::PointingHandCursor);
    window->installEventFilter(this);
    setGeometry(window->rect());
    picture_.setOnSettled([this]() {
        if (!open_)
            deleteLater();
    });
}

void PictureOverlay::present(const QRect& from, const QPixmap& picture)
{
    open_ = true;
    from_ = from;
    show();
    raise();
    setFocus(Qt::PopupFocusReason);
    backdrop_.show(0);
    picture_.setEffects(effect(placedAt(from_, picture)), effect({ }));
    picture_.show(picture);
}

void PictureOverlay::setPicture(const QPixmap& picture)
{
    QPixmap* current = picture_.current();
    if (!open_ || current == nullptr || picture.isNull())
        return;
    *current = picture;
    update();
}

void PictureOverlay::dismiss(const QRect& from)
{
    if (!open_)
        return;
    open_ = false;
    if (from.isValid())
        from_ = from;
    // What's under it can be used again at once.
    setAttribute(Qt::WA_TransparentForMouseEvents);
    if (hasFocus() && returnFocus_ != nullptr && returnFocus_->isVisible())
        returnFocus_->setFocus(Qt::PopupFocusReason);
    backdrop_.hide();
    if (const QPixmap* current = picture_.current())
        picture_.setEffects(effect({ }), effect(placedAt(from_, *current)));
    picture_.hide();
}

QRect PictureOverlay::placeFor(const QSizeF& picture) const
{
    const QSizeF room = QSizeF(size()).shrunkBy(QMarginsF(
        Theme::Spacing::space5, Theme::Spacing::space5, Theme::Spacing::space5, Theme::Spacing::space5));
    QRect place(QPoint(), picture.scaled(room.expandedTo({ 1, 1 }), Qt::KeepAspectRatio).toSize().expandedTo({ 1, 1 }));
    place.moveCenter(rect().center());
    return place;
}

LayerState PictureOverlay::placedAt(const QRect& from, const QPixmap& picture) const
{
    const QRectF place(placeFor(picture.deviceIndependentSize()));
    // Covering its place, which may be square where the picture isn't.
    const qreal scale = std::min(from.width() / place.width(), from.height() / place.height());
    return { 1.0, scale, QRectF(from).center() - place.center() };
}

void PictureOverlay::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    backdrop_.forEach([&](int, const LayerState& state) {
        QColor shade(Qt::black);
        shade.setAlphaF(kBackdropAlpha * state.opacity);
        painter.fillRect(rect(), shade);
    });
    picture_.forEach([&](const QPixmap& pixmap, const LayerState& state) {
        const QRect place = placeFor(pixmap.deviceIndependentSize());
        painter.save();
        applyLayerState(painter, state, QRectF(place).center());
        painter.drawPixmap(place, pixmap);
        painter.restore();
    });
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

void PictureOverlay::mousePressEvent(QMouseEvent* event) { event->accept(); }

void PictureOverlay::mouseReleaseEvent(QMouseEvent* event)
{
    event->accept();
    if (event->button() == Qt::LeftButton)
        requestClose();
}

void PictureOverlay::wheelEvent(QWheelEvent* event) { event->accept(); }

} // namespace Ui
