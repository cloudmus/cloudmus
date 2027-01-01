#include "ScrollEdgeFade.h"

#include <QAbstractScrollArea>
#include <QEvent>
#include <QGraphicsEffect>
#include <QLinearGradient>
#include <QPainter>
#include <QScrollBar>
#include <QVariantAnimation>

namespace Ui {

namespace {

constexpr int kFadeHeight = 28;
constexpr int kAnimationMs = 180;

// One edge's fade strip: a gradient from the background color (at the
// view's edge) to transparent, times an animated opacity. Parented to the
// scroll area itself, NOT its viewport — see OverlayScrollBar's Handle for
// why a child of the viewport would get dragged along with every scroll.
class FadeStrip : public QWidget {
public:
    FadeStrip(QWidget* parent, bool atTop, std::function<QColor()> background)
        : QWidget(parent)
        , atTop_(atTop)
        , background_(std::move(background))
    {
        setAttribute(Qt::WA_TransparentForMouseEvents);
        setAttribute(Qt::WA_NoSystemBackground);
        anim_ = new QVariantAnimation(this);
        anim_->setDuration(kAnimationMs);
        anim_->setEasingCurve(QEasingCurve::OutCubic);
        connect(anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& v) {
            opacity_ = v.toReal();
            update();
        });
        show();
    }

    void setShown(bool shown)
    {
        const qreal target = shown ? 1.0 : 0.0;
        if (target == target_)
            return;
        target_ = target;
        anim_->stop();
        anim_->setStartValue(opacity_);
        anim_->setEndValue(target);
        anim_->start();
    }

protected:
    void paintEvent(QPaintEvent*) override
    {
        if (opacity_ <= 0.0)
            return;
        const QColor color = background_();
        const auto gradient = [&](const QColor& base) {
            const auto withAlpha = [&](qreal a) {
                QColor c = base;
                c.setAlphaF(base.alphaF() * a * opacity_);
                return c;
            };
            QLinearGradient result(0, atTop_ ? 0 : height(), 0, atTop_ ? height() : 0);
            result.setColorAt(0.0, withAlpha(1.0));
            result.setColorAt(0.5, withAlpha(0.55));
            result.setColorAt(1.0, withAlpha(0.0));
            return result;
        };
        // Blended toward the background rather than painted over it: what's
        // underneath gives way by the fade's amount, then the background
        // takes its place. The same as painting over for an opaque color,
        // but a see-through glass one would otherwise pile onto the glass
        // already under it, leaving a denser band at the edge.
        QPainter painter(this);
        painter.setCompositionMode(QPainter::CompositionMode_DestinationOut);
        painter.fillRect(rect(), gradient(Qt::black));
        painter.setCompositionMode(QPainter::CompositionMode_Plus);
        painter.fillRect(rect(), gradient(color));
    }

private:
    bool atTop_;
    std::function<QColor()> background_;
    QVariantAnimation* anim_;
    qreal opacity_ = 0.0;
    qreal target_ = 0.0;
};

// The viewport as it's drawn, its content thinned out toward the edges with
// more beyond.
class DissolvingEdges : public QGraphicsEffect {
public:
    explicit DissolvingEdges(QAbstractScrollArea* area)
        : QGraphicsEffect(area->viewport())
        , area_(area)
    {
        QScrollBar* bar = area->verticalScrollBar();
        connect(bar, &QScrollBar::valueChanged, this, [this]() { update(); });
        connect(bar, &QScrollBar::rangeChanged, this, [this]() { update(); });
    }

protected:
    void draw(QPainter* painter) override
    {
        const QScrollBar* bar = area_->verticalScrollBar();
        const auto share = [](int beyond) { return qBound(0.0, qreal(beyond) / kFadeHeight, 1.0); };
        const qreal top = share(bar->value() - bar->minimum());
        const qreal bottom = share(bar->maximum() - bar->value());
        const QRectF rect = area_->viewport()->rect();
        if ((top <= 0.0 && bottom <= 0.0) || rect.isEmpty()) {
            drawSource(painter);
            return;
        }
        QPoint offset;
        QPixmap content = sourcePixmap(Qt::LogicalCoordinates, &offset, QGraphicsEffect::NoPad);
        const qreal reach = qMin(0.5, kFadeHeight / rect.height());
        const auto kept = [](qreal amount) { return QColor::fromRgbF(0, 0, 0, float(1.0 - amount)); };
        QLinearGradient mask(rect.topLeft(), rect.bottomLeft());
        mask.setColorAt(0.0, kept(top));
        mask.setColorAt(reach / 2, kept(top * 0.55));
        mask.setColorAt(reach, kept(0.0));
        mask.setColorAt(1.0 - reach, kept(0.0));
        mask.setColorAt(1.0 - reach / 2, kept(bottom * 0.55));
        mask.setColorAt(1.0, kept(bottom));
        {
            QPainter masking(&content);
            masking.translate(-offset);
            masking.setCompositionMode(QPainter::CompositionMode_DestinationIn);
            masking.fillRect(rect, mask);
        }
        painter->drawPixmap(offset, content);
    }

private:
    QAbstractScrollArea* area_;
};

} // namespace

void ScrollEdgeFade::attachDissolving(QAbstractScrollArea* area)
{
    area->viewport()->setGraphicsEffect(new DissolvingEdges(area));
}

void ScrollEdgeFade::attach(QAbstractScrollArea* area, std::function<QColor()> background)
{
    new ScrollEdgeFade(area, std::move(background));
}

ScrollEdgeFade::ScrollEdgeFade(QAbstractScrollArea* area, std::function<QColor()> background)
    : QObject(area)
    , area_(area)
{
    top_ = new FadeStrip(area, /*atTop=*/true, background);
    bottom_ = new FadeStrip(area, /*atTop=*/false, background);
    area_->viewport()->installEventFilter(this);
    QScrollBar* bar = area_->verticalScrollBar();
    connect(bar, &QScrollBar::valueChanged, this, &ScrollEdgeFade::refresh);
    connect(bar, &QScrollBar::rangeChanged, this, &ScrollEdgeFade::refresh);
    reposition();
    refresh();
}

bool ScrollEdgeFade::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == area_->viewport() && (event->type() == QEvent::Resize || event->type() == QEvent::Move))
        reposition();
    return false; // observe only
}

void ScrollEdgeFade::reposition()
{
    // viewport()->geometry() is in the area's own coordinates (it's the
    // area's child), same as these strips.
    const QRect vp = area_->viewport()->geometry();
    const int h = qMin(kFadeHeight, vp.height() / 2);
    top_->setGeometry(vp.left(), vp.top(), vp.width(), h);
    bottom_->setGeometry(vp.left(), vp.bottom() + 1 - h, vp.width(), h);
}

void ScrollEdgeFade::refresh()
{
    const QScrollBar* bar = area_->verticalScrollBar();
    static_cast<FadeStrip*>(top_)->setShown(bar->value() > bar->minimum());
    static_cast<FadeStrip*>(bottom_)->setShown(bar->value() < bar->maximum());
}

} // namespace Ui
