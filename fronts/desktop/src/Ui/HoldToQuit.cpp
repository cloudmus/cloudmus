#include "HoldToQuit.h"

#include <QApplication>
#include <QCursor>
#include <QFontMetrics>
#include <QGuiApplication>
#include <QPainter>
#include <QPainterPath>
#include <QScreen>
#include <QVariantAnimation>
#include <QWidget>
#include <QWindow>

#include "PopupWindow.h"
#include "Radius.h"
#include "Shadow.h"
#include "Spacing.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {
namespace {

// How long the key has to be held before the app quits: long enough that
// a stray tap doesn't stop the music, short enough not to feel like a
// chore — Chrome's own hold-to-quit is about this.
constexpr int kHoldMs = 1000;
// The hint's fade in and out, matching the other popups
// (ThemedToolTip's kAnimationMs).
constexpr int kFadeMs = 150;
// The hint's shadow: smaller and softer than a menu's, as ThemedToolTip's
// is, for the same reason — this popup is much smaller.
constexpr int kShadowReach = 8;
constexpr int kShadowOffsetY = 2;
constexpr int kShadowMaxAlpha = 40;
constexpr Theme::PopupShadow kShadow { kShadowReach, kShadowOffsetY, kShadowMaxAlpha };

// The margin reserved for the shadow — none unless it's painted in the
// hint's own window (Theme::PopupLook).
int shadowMargin() { return Theme::popupShadowMargin(kShadowReach); }

} // namespace

// The hint itself: ThemedToolTip's twin — a hand-painted popup window
// with Theme::PopupWindow's look, fading by painting opacity — minus the
// cursor chasing: it sits still in the middle of the screen the hold is
// happening on.
class HoldToQuitHint : public QWidget {
public:
    HoldToQuitHint()
        : QWidget(
              nullptr, Theme::popupWindowFlags(Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowTransparentForInput))
    {
        setObjectName(QStringLiteral("holdToQuitHint"));
        Theme::preparePopup(this, /*clickThrough=*/true);
        setAttribute(Qt::WA_TranslucentBackground); // real transparency outside the rounded shape
        setAttribute(Qt::WA_ShowWithoutActivating); // never takes focus from what held the key
        setAttribute(Qt::WA_TransparentForMouseEvents); // never intercepts clicks
        setFont(Theme::font(Theme::TextStyle::Body));

        // Fades as Theme::popupFade() says: by painting with opacity — not
        // by windowOpacity, as Wayland has no window opacity — or, where
        // the look wants it, by the window's own opacity
        // (Theme::setPopupOpacity()), as menus fade.
        opacityAnim_ = new QVariantAnimation(this);
        connect(opacityAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
            opacity_ = value.toReal();
            Theme::setPopupOpacity(this, opacity_);
            update();
        });
        opacityAnim_->setDuration(kFadeMs);
        opacityAnim_->setEasingCurve(QEasingCurve::OutCubic);
        connect(opacityAnim_, &QVariantAnimation::finished, this, [this]() {
            // Only actually hide after a *fade-out* — the same animation
            // object is reused for fading in, and its finished() fires
            // then too; without this check the hint would hide itself
            // immediately after every fade-in.
            if (opacityAnim_->endValue().toReal() <= 0.0) {
                hide();
                opacity_ = 0.0; // the next show fades in from nothing
            }
        });
    }

    void showText(const QString& text)
    {
        text_ = text;
        const QFontMetrics metrics(font());
        const QSize textSize = metrics.size(Qt::TextSingleLine, text_);
        const int padX = Theme::Spacing::space3;
        const int padY = Theme::Spacing::space2;
        const QSize contentSize(textSize.width() + padX * 2, textSize.height() + padY * 2);
        resize(contentSize.width() + shadowMargin() * 2, contentSize.height() + shadowMargin() * 2);
        centerOnActiveScreen();
        // Glass behind just the rounded panel, not the shadow margin.
        const QRect content = rect().adjusted(shadowMargin(), shadowMargin(), -shadowMargin(), -shadowMargin());
        Theme::setUpPopup(this, content, Theme::Radius::md, kShadow);

        // Shown at the fade's current opacity, not one opaque frame first.
        Theme::setPopupOpacity(this, opacity_);
        animateOpacityTo(1.0);
        if (QWidget* anchor = QApplication::activeWindow())
            Theme::attachToWindow(this, anchor);
        show();
        raise();
    }

    void fadeOutAndHide()
    {
        if (isVisible())
            animateOpacityTo(0.0);
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        QPainter painter(this);
        // See Theme::CloudMusStyle::drawPrimitive's identical comment: a
        // translucent top-level window's repaints must replace (Source),
        // not blend (SourceOver, the default) — otherwise repeated
        // repaints compound antialiased edge alpha into visibly "torn"
        // corners over time.
        Theme::clearPopup(&painter, rect());
        painter.setOpacity(Theme::popupFade() == Theme::PopupFade::Painted ? opacity_ : 1.0);
        painter.setRenderHint(QPainter::Antialiasing);

        const QRect contentRect = rect().adjusted(shadowMargin(), shadowMargin(), -shadowMargin(), -shadowMargin());
        Theme::paintSoftShadow(
            &painter, contentRect, shadowMargin(), kShadowOffsetY, kShadowMaxAlpha, Theme::Radius::md);

        const Theme::Palette& pal = Theme::palette();
        QPainterPath path;
        // -0.5 on the bottom/right: keeps the 1px border stroke fully
        // inside the content box instead of being clipped/antialiased
        // against its edge.
        path.addRoundedRect(QRectF(contentRect).adjusted(0.5, 0.5, -0.5, -0.5), Theme::Radius::md, Theme::Radius::md);
        painter.setPen(QPen(pal.border, 1));
        painter.setBrush(Theme::glass(pal.surface400));
        painter.drawPath(path);

        painter.setPen(pal.ink);
        painter.drawText(contentRect, Qt::AlignCenter, text_);
    }

private:
    // The screen the hold is happening on — the one the user is looking
    // at: the focused window's, else the cursor's, else the primary (all
    // three are up for grabs: the main window may be in the tray, and the
    // key may be held the moment its window has closed).
    void centerOnActiveScreen()
    {
        const QScreen* screen = nullptr;
        if (const QWindow* focus = QGuiApplication::focusWindow())
            screen = focus->screen();
        if (!screen)
            screen = QGuiApplication::screenAt(QCursor::pos());
        if (!screen)
            screen = QGuiApplication::primaryScreen();
        const QRect available = screen->availableGeometry();
        QRect frame(QPoint(0, 0), size());
        frame.moveCenter(available.center());
        setGeometry(frame);
    }

    void animateOpacityTo(qreal target)
    {
        if (Theme::popupFade() == Theme::PopupFade::None) {
            opacity_ = target;
            if (target <= 0.0)
                hide();
            update();
            return;
        }
        opacityAnim_->stop();
        opacityAnim_->setStartValue(opacity_);
        opacityAnim_->setEndValue(target);
        opacityAnim_->start();
    }

    QString text_;
    QVariantAnimation* opacityAnim_;
    qreal opacity_ = 0.0;
};

HoldToQuit::HoldToQuit(QObject* parent)
    : QObject(parent)
{
    // A plain single-shot timer: a pure timeout, nothing to coalesce (see
    // fronts/desktop/AGENTS.md's "Timing").
    holdTimer_.setSingleShot(true);
    holdTimer_.setInterval(kHoldMs);
    connect(&holdTimer_, &QTimer::timeout, this, [this]() {
        holding_ = false;
        if (hint_)
            static_cast<HoldToQuitHint*>(hint_)->fadeOutAndHide();
        emit quitRequested();
    });
}

void HoldToQuit::pressed()
{
    // Auto-repeats while the key is held (the caller filters most, but
    // they can slip through): restarting the clock on each would stretch
    // the hold forever.
    if (holding_)
        return;
    holding_ = true;
    if (!hint_)
        hint_ = new HoldToQuitHint; // no parent: a genuine top-level window
    static_cast<HoldToQuitHint*>(hint_)->showText(tr("Hold ⌘Q to Quit"));
    holdTimer_.start();
}

void HoldToQuit::released()
{
    if (!holding_)
        return;
    holding_ = false;
    holdTimer_.stop();
    if (hint_)
        static_cast<HoldToQuitHint*>(hint_)->fadeOutAndHide();
}

void HoldToQuit::cancel()
{
    // Same as letting go, for when the key-up will never arrive.
    released();
}

} // namespace Ui
