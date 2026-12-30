#include "PopupPanel.h"

#include <QCloseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QPropertyAnimation>

#include "PopupWindow.h"
#include "Radius.h"
#include "Shadow.h"
#include "Style.h"
#include "Tokens.h"

namespace Ui {

namespace {

// Room around the panel for its shadow, as for menus (Theme::CloudMusStyle).
constexpr int kShadowReach = 12;
// Stronger over glass, as for menus.
Theme::PopupShadow shadow() { return { kShadowReach, 2, Theme::glassEnabled() ? 56 : 32 }; }
#ifdef Q_OS_WIN
constexpr int kFadeMs = 150;
#endif

} // namespace

PopupPanel::PopupPanel(QWidget* parent)
    // No native drop shadow (popupWindowFlags()): Windows would put a
    // rectangular one around the whole window, shadow margin included;
    // paintEvent() draws ours — except with Windows 11's own popup look.
    : QWidget(parent, Theme::popupWindowFlags(Qt::Popup | Qt::FramelessWindowHint))
{
    Theme::preparePopup(this, /*clickThrough=*/false);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_DeleteOnClose);
}

int PopupPanel::shadowMargin() { return Theme::popupShadowMargin(kShadowReach); }

void PopupPanel::popup(QWidget* button)
{
    button_ = button;
    adjustSize();
    place();
#ifdef Q_OS_WIN
    // windowOpacity, not painting with opacity like ThemedToolTip: that
    // wouldn't reach the child widgets. Windows only — Wayland has no
    // window opacity, and Linux compositors animate popups themselves.
    // On Windows 11 as menus fade there (Theme::PopupFade::Window).
    if (Theme::popupFade() == Theme::PopupFade::None) {
        show();
        return;
    }
    fade_ = new QPropertyAnimation(this, "windowOpacity", this);
    fade_->setDuration(kFadeMs);
    fade_->setEasingCurve(QEasingCurve::OutCubic);
    // A shadow window of its own (Theme::PopupLook::Clipped) fades along.
    connect(fade_, &QPropertyAnimation::valueChanged, this,
        [this](const QVariant& value) { Theme::setPopupOpacity(this, value.toReal()); });
    connect(fade_, &QPropertyAnimation::finished, this, [this]() {
        if (fade_->endValue().toReal() <= 0.0) {
            fadedOut_ = true;
            close();
        }
    });
    setWindowOpacity(0.0);
    fade_->setStartValue(0.0);
    fade_->setEndValue(1.0);
    fade_->start();
#endif
    show();
}

void PopupPanel::place()
{
    if (!button_)
        return;
    const int margin = shadowMargin();
    move(Theme::dropRect(button_, size() - QSize(2 * margin, 2 * margin)).topLeft() - QPoint(margin, margin));
}

void PopupPanel::paintEvent(QPaintEvent*)
{
    QPainter painter(this);
    Theme::clearPopup(&painter, rect());
    painter.setRenderHint(QPainter::Antialiasing);
    const QRect panel = rect().adjusted(shadowMargin(), shadowMargin(), -shadowMargin(), -shadowMargin());
    Theme::paintSoftShadow(&painter, panel, shadowMargin(), shadow().offsetY, shadow().maxAlpha, Theme::Radius::md);
    const Theme::Palette& pal = Theme::palette();
    QPainterPath path;
    path.addRoundedRect(QRectF(panel).adjusted(0.5, 0.5, -0.5, -0.5), Theme::Radius::md, Theme::Radius::md);
    painter.setPen(QPen(pal.border, 1));
    painter.setBrush(Theme::glass(pal.surface200));
    painter.drawPath(path);
}

void PopupPanel::showEvent(QShowEvent* event)
{
    QWidget::showEvent(event);
    const QRect panel = rect().adjusted(shadowMargin(), shadowMargin(), -shadowMargin(), -shadowMargin());
    Theme::setUpPopup(this, panel, Theme::Radius::md, shadow());
}

void PopupPanel::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    // The glass's shape follows the panel's (on show it's set up anyway).
    if (isVisible()) {
        const QRect panel = rect().adjusted(shadowMargin(), shadowMargin(), -shadowMargin(), -shadowMargin());
        Theme::setUpPopup(this, panel, Theme::Radius::md, shadow());
    }
}

void PopupPanel::closeEvent(QCloseEvent* event)
{
#ifdef Q_OS_WIN
    // Fade out first, then close for real (fade_'s finished()). A click
    // outside while fading asks again — nothing to do, already going.
    if (fade_ && !fadedOut_) {
        event->ignore();
        if (fade_->endValue().toReal() > 0.0) {
            fade_->stop();
            fade_->setStartValue(windowOpacity());
            fade_->setEndValue(0.0);
            fade_->start();
        }
        return;
    }
#endif
    closed();
    QWidget::closeEvent(event);
}

} // namespace Ui
