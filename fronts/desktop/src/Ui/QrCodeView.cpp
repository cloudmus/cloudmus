#include "QrCodeView.h"

#include <QCoreApplication>
#include <QPainter>
#include <QThreadPool>
#include <QVariantAnimation>

#include <algorithm>

#include "FocusRing.h"
#include "Icons.h"
#include "PictureOverlay.h"
#include "QrPicture.h"
#include "Tokens.h"

namespace Ui {

namespace {
// A picture has no size of its own to hint: large enough for a phone to read
// it at arm's length, small enough to sit in a card.
constexpr int kSide = 240;
// The round "this gets larger" badge on the code's corner, small enough to stay
// in the code's blank margin.
constexpr int kBadgeSide = 32;
constexpr int kBadgeOverhang = 8;
constexpr int kBadgeIconSize = 20;
constexpr qreal kPressedScale = 0.97;
constexpr int kPressMs = 150;
// The picture's rounded corners, as a share of its side (Qr::picture's).
constexpr qreal kCornerShare = 0.1;

// `content` drawn sharp for `side` logical pixels on a screen of this density.
QPixmap drawCode(const QString& content, int side, qreal ratio)
{
    QPixmap pixmap = QPixmap::fromImage(Qr::picture(content, qRound(side * ratio)));
    pixmap.setDevicePixelRatio(ratio);
    return pixmap;
}
} // namespace

QrCodeView::QrCodeView(QWidget* parent)
    : QAbstractButton(parent)
    , press_(new QVariantAnimation(this))
{
    setSizePolicy(QSizePolicy::Fixed, QSizePolicy::Fixed);
    setCursor(Qt::PointingHandCursor);
    setFocusPolicy(Qt::StrongFocus);
    setAccessibleName(tr("QR code"));
    press_->setDuration(kPressMs);
    connect(press_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
        pressScale_ = value.toReal();
        update();
    });
    const auto pressTo = [this](qreal scale) {
        press_->stop();
        press_->setStartValue(pressScale_);
        press_->setEndValue(scale);
        press_->start();
    };
    connect(this, &QAbstractButton::pressed, this, [pressTo]() { pressTo(kPressedScale); });
    connect(this, &QAbstractButton::released, this, [pressTo]() { pressTo(1.0); });
    connect(this, &QAbstractButton::clicked, this, &QrCodeView::expand);
    connect(&Theme::notifier(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
}

// The overlay is the window's child, not this widget's: it goes with it.
QrCodeView::~QrCodeView() { delete overlay_.data(); }

void QrCodeView::setContent(const QString& content)
{
    if (content == content_)
        return;
    content_ = content;
    picture_ = { };
    if (content_.isEmpty())
        collapse();
    else if (overlay_ != nullptr)
        redrawLarge();
    update();
}

bool QrCodeView::isExpanded() const { return overlay_ != nullptr && overlay_->isOpen(); }

QSize QrCodeView::sizeHint() const { return { kSide + kBadgeOverhang, kSide + kBadgeOverhang }; }

QRect QrCodeView::pictureRect() const
{
    const int side = std::max(0, std::min(width(), height()) - kBadgeOverhang);
    return { 0, 0, side, side };
}

void QrCodeView::expand()
{
    if (content_.isEmpty() || isExpanded())
        return;
    // One on its way back gives way to the new one.
    delete overlay_.data();
    overlay_ = new PictureOverlay(window(), this);
    overlay_->onCloseRequested = [this]() { collapse(); };
    overlay_->onResized = [this]() { redrawLarge(); };
    const QRect place = pictureRect();
    overlay_->present(QRect(mapTo(window(), place.topLeft()), place.size()),
        picture_.isNull() ? drawCode(content_, place.width(), devicePixelRatioF()) : picture_);
    redrawLarge();
    update();
}

void QrCodeView::redrawLarge()
{
    if (!isExpanded())
        return;
    // Off the UI thread: at a window's size it takes long enough to hold the
    // animation up.
    QThreadPool::globalInstance()->start([self = QPointer<QrCodeView>(this), request = ++request_, content = content_,
                                             side = overlay_->placeFor({ 1, 1 }).width(),
                                             ratio = devicePixelRatioF()] {
        const QImage image = Qr::picture(content, qRound(side * ratio));
        // The application as the context: the view may be gone, and only its
        // own thread may ask.
        QMetaObject::invokeMethod(
            qApp,
            [self, request, image, ratio] {
                // Not one the window has been resized past.
                if (!self || request != self->request_ || !self->isExpanded())
                    return;
                QPixmap pixmap = QPixmap::fromImage(image);
                pixmap.setDevicePixelRatio(ratio);
                self->overlay_->setPicture(pixmap);
            },
            Qt::QueuedConnection);
    });
}

void QrCodeView::collapse()
{
    if (!isExpanded())
        return;
    // Gone from its place (signed in, say), it returns to where it last was.
    overlay_->dismiss(isVisible() ? QRect(mapTo(window(), pictureRect().topLeft()), pictureRect().size()) : QRect());
    // In its place again once the other has landed.
    connect(overlay_, &QObject::destroyed, this, qOverload<>(&QWidget::update));
}

void QrCodeView::hideEvent(QHideEvent* event)
{
    QAbstractButton::hideEvent(event);
    // Minimizing isn't going away; neither is being hidden and shown again at
    // once, as a card does while it lays itself out anew.
    if (event->spontaneous())
        return;
    QMetaObject::invokeMethod(
        this,
        [this]() {
            if (!isVisible())
                collapse();
        },
        Qt::QueuedConnection);
}

void QrCodeView::paintEvent(QPaintEvent*)
{
    const QRect place = pictureRect();
    // The one over the window is this one, moved.
    if (content_.isEmpty() || place.isEmpty() || overlay_ != nullptr)
        return;
    const int pixels = qRound(place.width() * devicePixelRatioF());
    if (picture_.width() != pixels || picture_.devicePixelRatio() != devicePixelRatioF())
        picture_ = drawCode(content_, place.width(), devicePixelRatioF());

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setRenderHint(QPainter::SmoothPixmapTransform);
    painter.save();
    painter.translate(QRectF(place).center());
    painter.scale(pressScale_, pressScale_);
    painter.translate(-QRectF(place).center());
    painter.drawPixmap(place, picture_);
    painter.restore();

    const QRect badge(width() - kBadgeSide, height() - kBadgeSide, kBadgeSide, kBadgeSide);
    painter.setPen(Qt::NoPen);
    painter.setBrush(Theme::palette().accent);
    painter.drawEllipse(badge);
    QRect glyph(0, 0, kBadgeIconSize, kBadgeIconSize);
    glyph.moveCenter(badge.center());
    Theme::icon(QStringLiteral("fullscreen"), Theme::IconColor::OnAccent, kBadgeIconSize).paint(&painter, glyph);

    if (Theme::focusVisible(this)) {
        const qreal radius = place.width() * kCornerShare;
        Theme::paintFocusRing(&painter, QRectF(place), radius);
    }
}

} // namespace Ui
