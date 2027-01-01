#include "ValueBubble.h"

#include <QEasingCurve>
#include <QFontMetrics>
#include <QPainter>
#include <QPainterPath>
#include <QPolygonF>
#include <QVariantAnimation>

#include "Radius.h"
#include "Shadow.h"
#include "Spacing.h"
#include "Tokens.h"

namespace Ui {

namespace {
constexpr int kBubbleAnimationMs = 140;
constexpr int kBubblePointer = 6; // pointer triangle height
constexpr int kBubbleShadow = 6;
} // namespace

ValueBubble::ValueBubble(QWidget* parent)
    : QWidget(parent)
{
    setAttribute(Qt::WA_TransparentForMouseEvents);
    setAttribute(Qt::WA_NoSystemBackground);
    anim_ = new QVariantAnimation(this);
    anim_->setDuration(kBubbleAnimationMs);
    connect(anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
        progress_ = v.toReal();
        update();
    });
    connect(anim_, &QVariantAnimation::finished, this, [this]() {
        if (progress_ <= 0.0)
            hide();
    });
    hide();
}

void ValueBubble::setContent(const QString& text, const QPoint& tip)
{
    text_ = text;
    const QFontMetrics metrics(font());
    displayText_ = maxTextWidth_ > 0 ? metrics.elidedText(text_, Qt::ElideRight, maxTextWidth_) : text_;
    const QSize chip(metrics.horizontalAdvance(displayText_) + 2 * Theme::Spacing::space2,
        metrics.height() + 2 * Theme::Spacing::space1);
    const QSize full(chip.width() + 2 * kBubbleShadow, chip.height() + kBubblePointer + 2 * kBubbleShadow);
    // Centered over the anchor, but kept inside the window near its
    // edges — the pointer then slides along the chip to stay on the anchor.
    int x = tip.x() - full.width() / 2;
    if (parentWidget() != nullptr)
        x = qBound(0, x, qMax(0, parentWidget()->width() - full.width()));
    const int minPointerX = kBubbleShadow + Theme::Radius::sm + kBubblePointer;
    pointerX_ = qBound(minPointerX, tip.x() - x, full.width() - minPointerX);
    setGeometry(x, tip.y() - full.height() + kBubbleShadow, full.width(), full.height());
    update();
}

void ValueBubble::pop()
{
    active_ = true;
    show();
    raise();
    animateTo(1.0, QEasingCurve::OutBack);
}

void ValueBubble::dismiss()
{
    active_ = false;
    animateTo(0.0, QEasingCurve::InCubic);
}

void ValueBubble::paintEvent(QPaintEvent*)
{
    if (progress_ <= 0.0)
        return;
    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);
    const Theme::Palette& pal = Theme::palette();
    const qreal t = qBound(0.0, progress_, 1.2); // OutBack overshoots slightly past 1

    // Grow from the pointer tip, rising a little as it appears.
    const QPointF tip(pointerX_, height() - kBubbleShadow);
    painter.setOpacity(qMin(1.0, t));
    painter.translate(tip + QPointF(0, (1.0 - t) * 4.0));
    const qreal scale = 0.6 + 0.4 * t;
    painter.scale(scale, scale);
    painter.translate(-tip);

    const QRect chip = rect().adjusted(kBubbleShadow, kBubbleShadow, -kBubbleShadow, -kBubbleShadow - kBubblePointer);
    Theme::paintSoftShadow(&painter, chip, kBubbleShadow, 1, 40, Theme::Radius::sm);
    QPainterPath shape;
    shape.addRoundedRect(QRectF(chip), Theme::Radius::sm, Theme::Radius::sm);
    QPolygonF pointer;
    pointer << QPointF(tip.x() - kBubblePointer, chip.bottom() + 0.5)
            << QPointF(tip.x() + kBubblePointer, chip.bottom() + 0.5)
            << QPointF(tip.x(), chip.bottom() + 0.5 + kBubblePointer);
    shape.addPolygon(pointer);
    shape = shape.simplified();
    painter.setPen(QPen(pal.border, 1));
    painter.setBrush(pal.surface400);
    painter.drawPath(shape);

    painter.setFont(font());
    painter.setPen(pal.ink);
    painter.drawText(chip, Qt::AlignCenter, displayText_);
}

void ValueBubble::animateTo(qreal target, QEasingCurve::Type curve)
{
    anim_->stop();
    anim_->setEasingCurve(curve);
    anim_->setStartValue(progress_);
    anim_->setEndValue(target);
    anim_->start();
}

} // namespace Ui
