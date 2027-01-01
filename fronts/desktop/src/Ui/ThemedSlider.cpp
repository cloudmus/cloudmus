#include "ThemedSlider.h"

#include <QEnterEvent>
#include <QPainter>
#include <QStyleOptionSlider>
#include <QVariantAnimation>

#include "FocusRing.h"
#include "Metrics.h"
#include "Tokens.h"
#include "Typography.h"
#include "ValueBubble.h"

namespace Ui {

namespace {

constexpr int kAnimationMs = 150;
constexpr qreal kGrooveHeight = Theme::Metrics::sliderGrooveHeight;
// Vertical room for the full-size handle, so it never gets clipped.
constexpr int kHeight = 16;

constexpr int kBubbleGap = 4; // between the bubble's pointer tip and the handle's top

QColor mix(const QColor& from, const QColor& to, qreal t)
{
    return QColor::fromRgbF(from.redF() + (to.redF() - from.redF()) * t,
        from.greenF() + (to.greenF() - from.greenF()) * t, from.blueF() + (to.blueF() - from.blueF()) * t,
        from.alphaF() + (to.alphaF() - from.alphaF()) * t);
}

} // namespace

ThemedSlider::ThemedSlider(Scheme scheme, HandleVisibility handleVisibility, QWidget* parent)
    : QSlider(Qt::Horizontal, parent)
    , scheme_(scheme)
    , handleVisibility_(handleVisibility)
{
    setAttribute(Qt::WA_Hover, true);

    engagedAnim_ = new QVariantAnimation(this);
    engagedAnim_->setDuration(kAnimationMs);
    engagedAnim_->setEasingCurve(QEasingCurve::OutCubic);
    connect(engagedAnim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        engagedProgress_ = v.toReal();
        update();
    });

    // Stay engaged while dragging even after the cursor leaves the widget.
    connect(this, &QSlider::sliderPressed, this, &ThemedSlider::refreshEngaged);
    connect(this, &QSlider::sliderReleased, this, &ThemedSlider::refreshEngaged);
    connect(this, &QSlider::sliderPressed, this, &ThemedSlider::showBubble);
    connect(this, &QSlider::sliderMoved, this, &ThemedSlider::updateBubble);
    connect(this, &QSlider::valueChanged, this, [this]() {
        if (isSliderDown())
            updateBubble();
    });
    connect(this, &QSlider::sliderReleased, this, &ThemedSlider::hideBubble);
    connect(&Theme::notifier(), &Theme::Notifier::changed, this, qOverload<>(&QWidget::update));
}

void ThemedSlider::setScheme(Scheme scheme)
{
    scheme_ = scheme;
    update();
}

void ThemedSlider::setHandleVisibility(HandleVisibility handleVisibility)
{
    handleVisibility_ = handleVisibility;
    update();
}

void ThemedSlider::setValueBubble(BubbleFormatter format)
{
    bubbleFormat_ = std::move(format);
    if (!bubbleFormat_)
        hideBubble();
}

QPointF ThemedSlider::handleCenter() const
{
    QStyleOptionSlider opt;
    initStyleOption(&opt);
    const QRect handleRect = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);
    const qreal centerY = rect().center().y() + 0.5;
    if (orientation() != Qt::Horizontal || maximum() <= minimum())
        return { QRectF(handleRect).center().x(), centerY };
    // From the value itself, not the style's handle rect: that one is in
    // whole pixels, so a long track's seek bar (a few pixels a second) crept
    // along in visible one-pixel jumps. The same span the style uses: the
    // groove inset by half the handle at either end.
    const QRect grooveRect = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderGroove, this);
    const qreal inset = handleRect.width() / 2.0;
    qreal fraction = qBound(0.0, qreal(sliderPosition() - minimum()) / (maximum() - minimum()), 1.0);
    if (invertedAppearance() != (layoutDirection() == Qt::RightToLeft))
        fraction = 1.0 - fraction;
    return { grooveRect.left() + inset + (grooveRect.width() - 2.0 * inset) * fraction, centerY };
}

void ThemedSlider::showBubble()
{
    if (!bubbleFormat_)
        return;
    if (bubble_ == nullptr || bubble_->parentWidget() != window()) {
        delete bubble_.data();
        bubble_ = new ValueBubble(window());
        bubble_->setFont(Theme::tabularFont(Theme::TextStyle::Caption));
    }
    updateBubble();
    bubble_->pop();
}

void ThemedSlider::updateBubble()
{
    if (!bubbleFormat_ || bubble_ == nullptr)
        return;
    // sliderPosition(), not value(): with tracking off (or while a seek is
    // pending) value() lags the handle the user is actually dragging.
    const QPointF center = handleCenter();
    const int handleTop = qRound(center.y() - Theme::Metrics::sliderHandleDiameter / 2.0);
    const QPoint tip = mapTo(window(), QPoint(qRound(center.x()), handleTop - kBubbleGap));
    bubble_->setContent(bubbleFormat_(sliderPosition()), tip);
}

void ThemedSlider::hideBubble()
{
    if (bubble_ != nullptr)
        bubble_->dismiss();
}

QSize ThemedSlider::sizeHint() const { return { QSlider::sizeHint().width(), kHeight }; }

QSize ThemedSlider::minimumSizeHint() const { return { QSlider::minimumSizeHint().width(), kHeight }; }

void ThemedSlider::setBufferedValue(int value, bool repaint)
{
    if (bufferedValue_ == value)
        return;
    bufferedValue_ = value;
    if (repaint)
        update();
}

void ThemedSlider::setValueShownDisabled(bool shown)
{
    valueShownDisabled_ = shown;
    update();
}

void ThemedSlider::paintEvent(QPaintEvent*)
{
    QStyleOptionSlider opt;
    initStyleOption(&opt);
    const QRect grooveRect = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderGroove, this);
    const QRect handleRect = style()->subControlRect(QStyle::CC_Slider, &opt, QStyle::SC_SliderHandle, this);

    const Theme::Palette& pal = Theme::palette();
    const qreal t = engagedProgress_;
    const bool focusRing = hasFocus() && Theme::focusVisible(this);
    const bool accent = scheme_ == Scheme::Accent;
    const QColor groove = accent ? Theme::progressTrough() : mix(pal.border, pal.borderStrong, t);
    const QColor fill = !isEnabled() ? pal.inkTertiary
        : accent ? mix(pal.accent, pal.accentHover, t) : mix(pal.inkSecondary, pal.ink, t);

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    painter.setPen(Qt::NoPen);

    const qreal centerY = rect().center().y() + 0.5;
    const qreal radius = kGrooveHeight / 2.0;
    // Inset by half the handle on each side, so the line ends exactly under
    // the handle's center at either extreme instead of poking out past it.
    const qreal inset = handleRect.width() / 2.0;
    const QRectF grooveF(grooveRect.left() + inset, centerY - radius, grooveRect.width() - 2.0 * inset, kGrooveHeight);
    painter.setBrush(groove);
    painter.drawRoundedRect(grooveF, radius, radius);

    if (!isEnabled() && !valueShownDisabled_)
        return;

    if (bufferedValue_ > minimum() && maximum() > minimum()) {
        const qreal fraction = qMin(1.0, qreal(bufferedValue_ - minimum()) / (maximum() - minimum()));
        painter.setBrush(Theme::progressBuffered());
        painter.drawRoundedRect(
            QRectF(grooveF.left(), grooveF.top(), grooveF.width() * fraction, kGrooveHeight), radius, radius);
    }

    const qreal handleX = handleCenter().x();
    if (handleX > grooveF.left()) {
        painter.setBrush(fill);
        painter.drawRoundedRect(
            QRectF(grooveF.left(), grooveF.top(), handleX - grooveF.left(), kGrooveHeight), radius, radius);
    }

    // An OnHover handle grows in from nothing (and fades) as the slider
    // engages; an Always handle is simply there at full size.
    // Keyboard focus shows the handle even on an OnHover slider, so there is
    // something to ring.
    const qreal handleScale = (handleVisibility_ == HandleVisibility::Always || focusRing) ? 1.0 : t;
    if (handleScale <= 0.0)
        return;
    QColor handleColor = isEnabled() ? pal.ink : pal.inkSecondary;
    handleColor.setAlphaF(handleColor.alphaF() * handleScale);
    const qreal handleRadius = Theme::Metrics::sliderHandleDiameter / 2.0 * handleScale;
    painter.setBrush(handleColor);
    painter.drawEllipse(QPointF(handleX, centerY), handleRadius, handleRadius);
    if (focusRing) {
        const qreal ringRadius = handleRadius + 1; // the slider is only 16px tall
        Theme::paintFocusRing(
            &painter, QRectF(handleX - ringRadius, centerY - ringRadius, 2 * ringRadius, 2 * ringRadius), ringRadius);
    }
}

void ThemedSlider::enterEvent(QEnterEvent* event)
{
    QSlider::enterEvent(event);
    refreshEngaged();
}

void ThemedSlider::leaveEvent(QEvent* event)
{
    QSlider::leaveEvent(event);
    refreshEngaged();
}

void ThemedSlider::refreshEngaged()
{
    const qreal target = (underMouse() || isSliderDown()) ? 1.0 : 0.0;
    if (engagedAnim_->endValue().toReal() == target && engagedAnim_->state() == QAbstractAnimation::Running)
        return;
    if (engagedAnim_->state() != QAbstractAnimation::Running && engagedProgress_ == target)
        return;
    engagedAnim_->stop();
    engagedAnim_->setStartValue(engagedProgress_);
    engagedAnim_->setEndValue(target);
    engagedAnim_->start();
}

} // namespace Ui
