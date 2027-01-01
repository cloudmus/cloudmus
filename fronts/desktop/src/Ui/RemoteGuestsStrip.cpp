#include "RemoteGuestsStrip.h"

#include <QApplication>
#include <QEasingCurve>
#include <QFont>
#include <QFontMetrics>
#include <QKeyEvent>
#include <QMenu>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QSet>
#include <QVariantAnimation>
#include <QWheelEvent>

#include <algorithm>
#include <cmath>

#include "Icons.h"
#include "Radius.h"
#include "RemoteControl.h"
#include "Shadow.h"
#include "Spacing.h"
#include "Style.h"
#include "Tokens.h"
#include "Typography.h"
#include "ValueBubble.h"

namespace Ui {

namespace {

constexpr int kBadgeSize = 40;
constexpr int kRowGap = 6;
constexpr int kRowStep = kBadgeSize + kRowGap;
constexpr int kLiftHeadroom = 14;
constexpr int kPadX = 4;
constexpr int kPadBottom = 4;
constexpr int kGroupIconSize = 30;
constexpr int kMarkSize = 17;
constexpr qreal kLiftOffsetY = 0.0;
constexpr qreal kLiftScale = 1.42;
constexpr qreal kHoverScale = 1.12;
constexpr int kBubbleGap = 6;
constexpr int kBubbleMaxWidth = 240;

constexpr int kLayoutAnimMs = 220;
constexpr int kEnterAnimMs = 200;
constexpr int kLeaveAnimMs = 180;
constexpr int kLiftUpMs = 180;
constexpr int kLiftDownMs = 200;
constexpr int kHoverAnimMs = 120;
constexpr int kTrayOpenMs = 220;
constexpr int kTrayCloseMs = 180;

constexpr int kTrayShadow = 10;
constexpr int kTrayPad = 10;
constexpr int kTrayCellStep = kBadgeSize + 8;
constexpr int kTrayMaxCols = 6;
constexpr int kTrayMaxRows = 4;

qreal lerp(qreal a, qreal b, qreal t) { return a + (b - a) * t; }

QRectF lerpRect(const QRectF& a, const QRectF& b, qreal t)
{
    return QRectF(
        lerp(a.x(), b.x(), t), lerp(a.y(), b.y(), t), lerp(a.width(), b.width(), t), lerp(a.height(), b.height(), t));
}

QFont emojiFont()
{
    QFont font = Theme::font(Theme::TextStyle::Body);
    font.setPixelSize(28);
    return font;
}

// At the lower right of a badge: this guest plays the sound along; red while
// the network doesn't keep up. `shown`: 0..1, as it comes and goes.
struct SpeakerMark {
    qreal shown = 0.0;
    bool strained = false;
};

void paintSpeakerMark(QPainter& painter, const QRectF& badge, const SpeakerMark& mark)
{
    if (mark.shown <= 0.01)
        return;
    const qreal side = kMarkSize * mark.shown;
    const QPointF center(badge.right() - kMarkSize / 2.0, badge.bottom() - kMarkSize / 2.0);
    painter.setPen(QPen(QColor(255, 255, 255, 100), 1));
    painter.setBrush(mark.strained ? Theme::palette().danger : QColor(0, 0, 0, 204));
    painter.drawEllipse(center, side / 2, side / 2);
    const int glyph = qRound(side * 0.68);
    if (glyph > 0) {
        Theme::iconWithColor(QStringLiteral("speaker"), QColor(255, 255, 255), glyph)
            .paint(&painter, QRect(qRound(center.x() - glyph / 2.0), qRound(center.y() - glyph / 2.0), glyph, glyph));
    }
}

void paintBadge(QPainter& painter, const QRectF& rect, const QString& emoji, qreal scale, qreal opacity,
    bool highlighted, const SpeakerMark& mark, bool onSurface = false)
{
    if (opacity <= 0.001)
        return;
    painter.save();
    painter.setOpacity(qBound(0.0, opacity, 1.0));
    const QPointF center = rect.center();
    painter.translate(center);
    painter.scale(scale, scale);
    painter.translate(-center);

    const Theme::Palette& pal = Theme::palette();
    if (highlighted && onSurface) {
        painter.setPen(Qt::NoPen);
        painter.setBrush(pal.surface300);
        painter.drawRoundedRect(rect.adjusted(1, 1, -1, -1), Theme::Radius::md, Theme::Radius::md);
    }

    painter.setFont(emojiFont());
    painter.setPen(onSurface ? pal.ink : QColor(255, 255, 255));
    painter.drawText(rect, Qt::AlignCenter, emoji);
    paintSpeakerMark(painter, rect, mark);
    painter.restore();
}

void paintGroupIcon(QPainter& painter, const QRectF& rect, qreal scale, qreal opacity, const SpeakerMark& mark)
{
    if (opacity <= 0.001 || scale <= 0.01)
        return;
    painter.save();
    painter.setOpacity(qBound(0.0, opacity, 1.0));
    const QPointF center = rect.center();
    painter.translate(center);
    painter.scale(scale, scale);
    painter.translate(-center);
    const QRect iconRect(qRound(center.x() - kGroupIconSize / 2.0), qRound(center.y() - kGroupIconSize / 2.0),
        kGroupIconSize, kGroupIconSize);
    Theme::iconWithColor(QStringLiteral("group"), QColor(255, 255, 255), kGroupIconSize).paint(&painter, iconRect);
    paintSpeakerMark(painter, rect, mark);
    painter.restore();
}

} // namespace

// Floating child overlay inside window() that morphs smoothly out of the
// collapsed horizontal stack into a full guest grid and collapses back when
// closed. Keeping it as a child of window() (like ValueBubble) avoids
// per-frame top-level popup resizes on Wayland/Windows/macOS.
class RemoteGuestsStrip::TrayOverlay : public QWidget {
public:
    TrayOverlay(RemoteGuestsStrip* strip, QWidget* hostWindow)
        : QWidget(hostWindow)
        , strip_(strip)
    {
        setAttribute(Qt::WA_NoSystemBackground);
        setMouseTracking(true);
        anim_ = new QVariantAnimation(this);
        connect(anim_, &QVariantAnimation::valueChanged, this, [this](const QVariant& value) {
            progress_ = value.toReal();
            updateGeometryForProgress();
            update();
        });
        connect(anim_, &QVariantAnimation::finished, this, [this]() {
            if (closing_ && progress_ <= 0.001) {
                if (installedFilter_) {
                    qApp->removeEventFilter(this);
                    installedFilter_ = false;
                }
                hide();
                if (strip_)
                    strip_->onTrayClosed();
            }
        });
        hide();
    }

    ~TrayOverlay() override
    {
        if (installedFilter_ && qApp)
            qApp->removeEventFilter(this);
    }

    bool isOpenOrOpening() const { return isVisible() && !closing_; }

    void open()
    {
        if (!strip_ || !parentWidget())
            return;
        closing_ = false;
        scrollY_ = 0;
        hoveredIndex_ = -1;
        pressedIndex_ = -1;
        recomputeLayout();
        if (!installedFilter_) {
            qApp->installEventFilter(this);
            installedFilter_ = true;
        }
        updateGeometryForProgress();
        show();
        raise();
        anim_->stop();
        anim_->setDuration(kTrayOpenMs);
        anim_->setEasingCurve(QEasingCurve::OutCubic);
        anim_->setStartValue(progress_);
        anim_->setEndValue(1.0);
        anim_->start();
    }

    void closeAnimated()
    {
        if (!isVisible() || closing_)
            return;
        closing_ = true;
        anim_->stop();
        anim_->setDuration(kTrayCloseMs);
        anim_->setEasingCurve(QEasingCurve::InOutCubic);
        anim_->setStartValue(progress_);
        anim_->setEndValue(0.0);
        anim_->start();
    }

    void refresh()
    {
        if (!isVisible())
            return;
        recomputeLayout();
        updateGeometryForProgress();
        update();
    }

    QPoint bubbleTipForGuest(const QString& clientId) const
    {
        if (!strip_)
            return { };
        int index = 0;
        for (const auto& guest : strip_->guests_) {
            if (guest.leaving)
                continue;
            if (guest.id == clientId) {
                const QRectF r = badgeRectAt(index);
                const qreal lift = guest.lift.current;
                const qreal scaleGrow = r.height() * (kLiftScale - 1.0) * 0.5 * lift;
                const QPointF topCenter(r.center().x(), r.top() - lift * kLiftOffsetY - scaleGrow - kBubbleGap);
                return mapTo(parentWidget(), topCenter.toPoint());
            }
            ++index;
        }
        return { };
    }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override
    {
        if (!isVisible() || closing_ || !strip_)
            return false;
        if (strip_->menuOpen_)
            return false;
        if (event->type() == QEvent::MouseButtonPress) {
            const auto* mouse = static_cast<QMouseEvent*>(event);
            const QPoint local = mapFromGlobal(mouse->globalPosition().toPoint());
            if (!panelRectLocal().contains(local)) {
                closeAnimated();
            }
        } else if (event->type() == QEvent::KeyPress) {
            const auto* key = static_cast<QKeyEvent*>(event);
            if (key->key() == Qt::Key_Escape) {
                closeAnimated();
                return true;
            }
        } else if (event->type() == QEvent::WindowDeactivate && watched == parentWidget()) {
            closeAnimated();
        } else if (event->type() == QEvent::Resize && watched == parentWidget()) {
            refresh();
        }
        return false;
    }

    void paintEvent(QPaintEvent*) override
    {
        if (!strip_ || progress_ <= 0.001)
            return;

        QPainter painter(this);
        painter.setRenderHint(QPainter::Antialiasing);
        const Theme::Palette& pal = Theme::palette();
        const QRectF panel = panelRectLocal();

        // Rounded card background fades in as the stack expands.
        painter.save();
        painter.setOpacity(qBound(0.0, progress_, 1.0));
        Theme::paintSoftShadow(&painter, panel.toAlignedRect(), kTrayShadow, 2, 48, Theme::Radius::md);
        QPainterPath path;
        path.addRoundedRect(panel.adjusted(0.5, 0.5, -0.5, -0.5), Theme::Radius::md, Theme::Radius::md);
        painter.setPen(QPen(pal.border, 1));
        painter.setBrush(pal.surface400);
        painter.drawPath(path);
        painter.restore();

        // Clip badges to the animated panel area once mostly expanded and scrolling.
        painter.save();
        if (maxScrollY_ > 0 && progress_ > 0.85) {
            QPainterPath clip;
            clip.addRoundedRect(panel.adjusted(2, 2, -2, -2), Theme::Radius::md, Theme::Radius::md);
            painter.setClipPath(clip);
        }

        QList<int> activeIndices;
        for (int i = 0; i < strip_->guests_.size(); ++i) {
            if (!strip_->guests_[i].leaving)
                activeIndices.append(i);
        }

        // Paint active lifted badge last so it always sits in the foreground.
        QList<int> paintOrder;
        paintOrder.reserve(activeIndices.size());
        int liftedOrderPos = -1;
        for (int idx = 0; idx < activeIndices.size(); ++idx) {
            if (strip_->guests_[activeIndices[idx]].lift.current > 0.01)
                liftedOrderPos = idx;
            else
                paintOrder.append(idx);
        }
        if (liftedOrderPos >= 0)
            paintOrder.append(liftedOrderPos);

        for (const int idx : paintOrder) {
            const auto& guest = strip_->guests_[activeIndices[idx]];
            const QRectF rect = badgeRectAt(idx);
            const qreal lift = guest.lift.current;
            const bool isActive = lift > 0.01;
            const bool hovered = idx == hoveredIndex_;
            const qreal badgeOpacity = qBound(0.0, (progress_ - 0.1) / 0.9, 1.0);
            qreal badgeScale = lerp(0.45, 1.0, progress_);
            if (isActive)
                badgeScale *= lerp(1.0, kLiftScale, lift);
            else if (hovered)
                badgeScale *= kHoverScale;

            const QRectF drawRect = rect.translated(0, -lift * kLiftOffsetY);
            paintBadge(painter, drawRect, guest.emoji, badgeScale, badgeOpacity, hovered,
                { guest.speaker.current, guest.strained },
                /*onSurface=*/progress_ > 0.35);
        }
        painter.restore();
    }

    void mouseMoveEvent(QMouseEvent* event) override
    {
        const int hit = hitTest(event->position().toPoint());
        if (hit != hoveredIndex_) {
            hoveredIndex_ = hit;
            setCursor(hit >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
            update();
        }
    }

    void mousePressEvent(QMouseEvent* event) override
    {
        if (event->button() == Qt::LeftButton || event->button() == Qt::RightButton) {
            pressedIndex_ = hitTest(event->position().toPoint());
            event->accept();
        }
    }

    void mouseReleaseEvent(QMouseEvent* event) override
    {
        const int hit = hitTest(event->position().toPoint());
        if (hit >= 0 && hit == pressedIndex_ && strip_) {
            const QString id = guestIdAt(hit);
            if (!id.isEmpty())
                strip_->showGuestMenu(id, mapToGlobal(badgeRectAt(hit).center().toPoint()));
        }
        pressedIndex_ = -1;
        event->accept();
    }

    void leaveEvent(QEvent*) override
    {
        if (hoveredIndex_ >= 0) {
            hoveredIndex_ = -1;
            unsetCursor();
            update();
        }
    }

    void wheelEvent(QWheelEvent* event) override
    {
        if (maxScrollY_ <= 0)
            return;
        const int delta = event->angleDelta().y();
        scrollY_ = qBound(0, scrollY_ - delta / 3, maxScrollY_);
        update();
        event->accept();
    }

private:
    int activeGuestCount() const
    {
        if (!strip_)
            return 0;
        int count = 0;
        for (const auto& g : strip_->guests_) {
            if (!g.leaving)
                ++count;
        }
        return count;
    }

    QString guestIdAt(int visibleIndex) const
    {
        if (!strip_)
            return { };
        int idx = 0;
        for (const auto& g : strip_->guests_) {
            if (g.leaving)
                continue;
            if (idx == visibleIndex)
                return g.id;
            ++idx;
        }
        return { };
    }

    void recomputeLayout()
    {
        if (!strip_ || !parentWidget())
            return;
        collapsedPanel_ = strip_->collapsedRectInWindow();
        collapsedBadges_ = strip_->collapsedBadgeTopLeftsInWindow();

        const int count = qMax(1, activeGuestCount());
        const QRect bounds = parentWidget()->rect().adjusted(8, 8, -8, -8);
        const int maxFitCols = qMax(1, (bounds.width() - 2 * kTrayPad + 8) / kTrayCellStep);
        cols_ = qMin(qMin(kTrayMaxCols, maxFitCols), count);
        const int totalRows = (count + cols_ - 1) / cols_;
        const int shownRows = qMin(kTrayMaxRows, totalRows);
        const int contentWidth = cols_ * kBadgeSize + qMax(0, cols_ - 1) * 8;
        const int contentHeight = shownRows * kBadgeSize + qMax(0, shownRows - 1) * 8;
        const int totalContentHeight = totalRows * kBadgeSize + qMax(0, totalRows - 1) * 8;
        maxScrollY_ = qMax(0, totalContentHeight - contentHeight);
        scrollY_ = qBound(0, scrollY_, maxScrollY_);

        const int w = contentWidth + 2 * kTrayPad;
        const int h = contentHeight + 2 * kTrayPad;
        int x = collapsedPanel_.left();
        int y = collapsedPanel_.bottom() - h;
        x = qBound(bounds.left(), x, qMax(bounds.left(), bounds.right() - w + 1));
        y = qBound(bounds.top(), y, qMax(bounds.top(), bounds.bottom() - h + 1));
        expandedPanel_ = QRectF(x, y, w, h);
    }

    void updateGeometryForProgress()
    {
        const QRectF currentPanel = lerpRect(collapsedPanel_, expandedPanel_, progress_);
        const QRect geom = currentPanel.toAlignedRect().adjusted(
            -kTrayShadow, -kTrayShadow - kLiftHeadroom, kTrayShadow, kTrayShadow);
        setGeometry(geom);
    }

    QRectF panelRectLocal() const
    {
        const QRectF currentPanel = lerpRect(collapsedPanel_, expandedPanel_, progress_);
        return currentPanel.translated(-geometry().topLeft());
    }

    QRectF badgeRectAt(int visibleIndex) const
    {
        const int col = visibleIndex % cols_;
        const int row = visibleIndex / cols_;
        const QPointF expandedTopLeft(expandedPanel_.left() + kTrayPad + col * kTrayCellStep,
            expandedPanel_.top() + kTrayPad + row * kTrayCellStep - scrollY_);
        QPointF collapsedTopLeft;
        if (visibleIndex < collapsedBadges_.size())
            collapsedTopLeft = collapsedBadges_.at(visibleIndex);
        else if (!collapsedBadges_.isEmpty())
            collapsedTopLeft = collapsedBadges_.last();
        else
            collapsedTopLeft = collapsedPanel_.topLeft();

        const QPointF currentTopLeft(lerp(collapsedTopLeft.x(), expandedTopLeft.x(), progress_),
            lerp(collapsedTopLeft.y(), expandedTopLeft.y(), progress_));
        return QRectF(currentTopLeft - geometry().topLeft(), QSizeF(kBadgeSize, kBadgeSize));
    }

    int hitTest(const QPoint& pos) const
    {
        if (progress_ < 0.7)
            return -1;
        const int count = activeGuestCount();
        for (int i = count - 1; i >= 0; --i) {
            if (badgeRectAt(i).contains(pos))
                return i;
        }
        return -1;
    }

    QPointer<RemoteGuestsStrip> strip_;
    QVariantAnimation* anim_ = nullptr;
    qreal progress_ = 0.0;
    bool closing_ = false;
    bool installedFilter_ = false;
    QRectF collapsedPanel_;
    QRectF expandedPanel_;
    QList<QPointF> collapsedBadges_;
    int cols_ = 1;
    int scrollY_ = 0;
    int maxScrollY_ = 0;
    int hoveredIndex_ = -1;
    int pressedIndex_ = -1;
};

void RemoteGuestsStrip::AnimValue::snap(qreal value)
{
    start = current = target = value;
    durationMs = 0;
}

void RemoteGuestsStrip::AnimValue::animateTo(qreal nextTarget, qint64 nowMs, int ms, QEasingCurve::Type easing)
{
    if (qFuzzyCompare(target + 1.0, nextTarget + 1.0)
        && (durationMs > 0 || qFuzzyCompare(current + 1.0, nextTarget + 1.0)))
        return;
    start = current;
    target = nextTarget;
    startMs = nowMs;
    durationMs = ms;
    curve = easing;
}

bool RemoteGuestsStrip::AnimValue::step(qint64 nowMs)
{
    if (durationMs <= 0)
        return false;
    const qreal raw = qBound(0.0, qreal(nowMs - startMs) / qreal(durationMs), 1.0);
    const QEasingCurve easing(curve);
    current = lerp(start, target, easing.valueForProgress(raw));
    if (raw >= 1.0) {
        current = target;
        durationMs = 0;
        return false;
    }
    return true;
}

RemoteGuestsStrip::RemoteGuestsStrip(ViewModel::RemoteControl& remote, QWidget* parent)
    : QWidget(parent)
    , remote_(remote)
{
    setObjectName(QStringLiteral("remoteGuestsStrip"));
    setAttribute(Qt::WA_NoSystemBackground);
    setMouseTracking(true);
    clock_.start();

    tickTimer_.setInterval(16);
    connect(&tickTimer_, &QTimer::timeout, this, &RemoteGuestsStrip::tickAnimations);

    connect(&remote_, &ViewModel::RemoteControl::connectedGuestsChanged, this, &RemoteGuestsStrip::syncGuests);
    connect(&remote_, &ViewModel::RemoteControl::speakersChanged, this, &RemoteGuestsStrip::syncSpeakers);
    connect(&remote_, &ViewModel::RemoteControl::speakerLoadsChanged, this, &RemoteGuestsStrip::syncSpeakers);
    connect(&remote_, &ViewModel::RemoteControl::guestActivity, this, &RemoteGuestsStrip::onGuestActivity);
    connect(&Theme::notifier(), &Theme::Notifier::changed, this, [this]() {
        update();
        if (tray_)
            tray_->update();
        if (bubble_)
            bubble_->update();
    });

    syncGuests();
}

RemoteGuestsStrip::~RemoteGuestsStrip()
{
    if (tray_)
        delete tray_.data();
    if (bubble_)
        delete bubble_.data();
}

qint64 RemoteGuestsStrip::nowMs() { return clock_.elapsed(); }

int RemoteGuestsStrip::guestCount() const
{
    int count = 0;
    for (const VisualGuest& g : guests_) {
        if (!g.leaving)
            ++count;
    }
    return count;
}

bool RemoteGuestsStrip::isStacked() const { return guestCount() > remote_.inlineGuestLimit(); }

bool RemoteGuestsStrip::isTrayOpen() const { return tray_ && tray_->isOpenOrOpening(); }

bool RemoteGuestsStrip::isActivityVisible() const { return bubble_ && bubble_->isActive(); }

QString RemoteGuestsStrip::activityText() const { return activeBubbleText_; }

QList<int> RemoteGuestsStrip::visibleStripIndices() const
{
    QList<int> active;
    for (int i = 0; i < guests_.size(); ++i) {
        if (!guests_[i].leaving)
            active.append(i);
    }
    return active;
}

QRectF RemoteGuestsStrip::restingBadgeRect(qreal x) const { return QRectF(x, kLiftHeadroom, kBadgeSize, kBadgeSize); }

QRect RemoteGuestsStrip::badgeRectAt(int index) const
{
    const QList<int> shown = visibleStripIndices();
    if (index < 0 || index >= shown.size())
        return { };
    return restingBadgeRect(guests_[shown[index]].x.current).toAlignedRect();
}

QRect RemoteGuestsStrip::stackHitRect() const
{
    if (guestCount() == 0)
        return { };
    return restingBadgeRect(kPadX).toAlignedRect();
}

QSize RemoteGuestsStrip::sizeHint() const
{
    const int count = guestCount();
    if (count == 0 && guests_.isEmpty())
        return { 0, 0 };
    const bool stacked = count > remote_.inlineGuestLimit();
    int width = 0;
    if (count > 0)
        width = stacked ? (kPadX * 2 + kBadgeSize) : (kPadX * 2 + (count - 1) * kRowStep + kBadgeSize);
    // Keep enough width during layout transitions so sliding badges don't clip.
    if (groupBlend_.current < 0.999) {
        for (const VisualGuest& g : guests_)
            width = qMax(width, int(std::ceil(qMax(g.x.current, g.x.target))) + kBadgeSize + kPadX);
    }
    return { width, kLiftHeadroom + kBadgeSize + kPadBottom };
}

void RemoteGuestsStrip::syncGuests()
{
    const qint64 now = nowMs();
    const QVariantList incoming = remote_.connectedGuests();
    QHash<QString, QVariantMap> incomingMap;
    QStringList orderedIds;
    for (const QVariant& item : incoming) {
        const QVariantMap map = item.toMap();
        const QString id = map.value(QStringLiteral("id")).toString();
        if (id.isEmpty())
            continue;
        incomingMap.insert(id, map);
        orderedIds.append(id);
    }

    // Mark removed guests as leaving and animate them out.
    for (VisualGuest& existing : guests_) {
        if (!incomingMap.contains(existing.id)) {
            if (!existing.leaving) {
                existing.leaving = true;
                existing.presence.animateTo(0.0, now, kLeaveAnimMs, QEasingCurve::InCubic);
                existing.lift.animateTo(0.0, now, kLiftDownMs, QEasingCurve::OutCubic);
                if (activeBubbleGuestId_ == existing.id) {
                    activeBubbleGuestId_.clear();
                    if (bubble_)
                        bubble_->dismiss();
                }
            }
        }
    }

    // Update existing or append new guests in order.
    QList<VisualGuest> nextGuests;
    nextGuests.reserve(orderedIds.size() + guests_.size());
    for (const QString& id : std::as_const(orderedIds)) {
        const QVariantMap& map = incomingMap[id];
        const QString emoji = map.value(QStringLiteral("emoji")).toString();
        const QString address = map.value(QStringLiteral("address")).toString();
        const auto it = std::find_if(guests_.begin(), guests_.end(), [&](const VisualGuest& g) { return g.id == id; });
        if (it != guests_.end()) {
            VisualGuest g = *it;
            g.emoji = emoji;
            g.address = address;
            if (g.leaving) {
                g.leaving = false;
                g.presence.animateTo(1.0, now, kEnterAnimMs, QEasingCurve::OutCubic);
            }
            nextGuests.append(g);
        } else {
            VisualGuest g;
            g.id = id;
            g.emoji = emoji;
            g.address = address;
            g.presence.snap(0.0);
            g.presence.animateTo(1.0, now, kEnterAnimMs, QEasingCurve::OutCubic);
            g.lift.snap(0.0);
            g.hover.snap(0.0);
            g.x.snap(-1.0); // sentinel: snapped to target X below
            nextGuests.append(g);
        }
    }
    for (const VisualGuest& existing : std::as_const(guests_)) {
        if (existing.leaving && existing.presence.current > 0.001)
            nextGuests.append(existing);
    }
    guests_ = std::move(nextGuests);

    // Compute target X coordinates (horizontal row for <= 3, single group icon for > 3).
    const bool stacked = isStacked();
    const bool wasEmpty = lastSizeHint_.isEmpty();
    if (wasEmpty)
        groupBlend_.snap(stacked ? 1.0 : 0.0);
    else
        groupBlend_.animateTo(stacked ? 1.0 : 0.0, now, kLayoutAnimMs, QEasingCurve::OutCubic);

    const QList<int> shown = visibleStripIndices();
    for (int slot = 0; slot < shown.size(); ++slot) {
        VisualGuest& g = guests_[shown[slot]];
        const qreal targetX = stacked ? qreal(kPadX) : qreal(kPadX + slot * kRowStep);
        if (g.x.target < 0.0)
            g.x.snap(targetX);
        else
            g.x.animateTo(targetX, now, kLayoutAnimMs, QEasingCurve::OutCubic);
    }

    if (!stacked && isTrayOpen())
        closeTray();
    else if (tray_ && tray_->isVisible())
        tray_->refresh();

    const bool hasAny = !guests_.isEmpty();
    setVisible(hasAny);
    const QSize hint = sizeHint();
    if (hint != lastSizeHint_) {
        lastSizeHint_ = hint;
        emit sizeHintChanged();
    }
    syncSpeakers();
}

void RemoteGuestsStrip::syncSpeakers()
{
    const qint64 now = nowMs();
    QSet<QString> speakers;
    const QVariantList members = remote_.speakers();
    for (const QVariant& item : members)
        speakers.insert(item.toMap().value(QStringLiteral("id")).toString());
    const QVariantMap loads = remote_.speakerLoads();
    bool any = false;
    for (VisualGuest& g : guests_) {
        const bool speaker = !g.leaving && speakers.contains(g.id);
        any |= speaker;
        g.speaker.animateTo(speaker ? 1.0 : 0.0, now, kEnterAnimMs, QEasingCurve::OutCubic);
        g.strained = loads.value(g.id).toMap().value(QStringLiteral("strained")).toBool();
    }
    groupSpeaker_.animateTo(any ? 1.0 : 0.0, now, kEnterAnimMs, QEasingCurve::OutCubic);
    ensureTicking();
    update();
    if (tray_ && tray_->isVisible())
        tray_->update();
}

void RemoteGuestsStrip::onGuestActivity(const QString& clientId, const QString& emoji, const QString& text)
{
    const qint64 now = nowMs();
    auto it = std::find_if(
        guests_.begin(), guests_.end(), [&](const VisualGuest& g) { return !g.leaving && g.id == clientId; });
    if (it == guests_.end())
        return;

    it->lift.animateTo(1.0, now, kLiftUpMs, QEasingCurve::OutBack);
    activeBubbleGuestId_ = clientId;
    activeBubbleText_ = text;
    lastActiveEmoji_ = emoji.isEmpty() ? it->emoji : emoji;

    if (window() != nullptr) {
        if (bubble_ == nullptr || bubble_->parentWidget() != window()) {
            delete bubble_.data();
            bubble_ = new ValueBubble(window());
            bubble_->setFont(Theme::font(Theme::TextStyle::Caption));
            bubble_->setMaxTextWidth(kBubbleMaxWidth);
        }
        updateBubblePosition();
        bubble_->pop();
    }

    QPointer<QTimer>& timer = activityTimers_[clientId];
    if (!timer) {
        timer = new QTimer(this);
        timer->setSingleShot(true);
        connect(timer, &QTimer::timeout, this, [this, clientId]() { onActivityTimeout(clientId); });
    }
    timer->start(remote_.activityDisplayMs());

    ensureTicking();
    update();
    if (tray_ && tray_->isVisible())
        tray_->update();
}

void RemoteGuestsStrip::onActivityTimeout(const QString& clientId)
{
    const qint64 now = nowMs();
    for (VisualGuest& g : guests_) {
        if (g.id == clientId)
            g.lift.animateTo(0.0, now, kLiftDownMs, QEasingCurve::OutCubic);
    }
    if (activeBubbleGuestId_ == clientId) {
        activeBubbleGuestId_.clear();
        if (bubble_)
            bubble_->dismiss();
    }
    ensureTicking();
}

void RemoteGuestsStrip::ensureTicking()
{
    if (!tickTimer_.isActive())
        tickTimer_.start();
}

void RemoteGuestsStrip::tickAnimations()
{
    const qint64 now = nowMs();
    bool anyActive = false;
    anyActive |= groupBlend_.step(now);
    anyActive |= groupHover_.step(now);
    anyActive |= groupSpeaker_.step(now);
    for (VisualGuest& g : guests_) {
        anyActive |= g.x.step(now);
        anyActive |= g.presence.step(now);
        anyActive |= g.lift.step(now);
        anyActive |= g.hover.step(now);
        anyActive |= g.speaker.step(now);
    }
    const qsizetype beforeSize = guests_.size();
    guests_.removeIf(
        [](const VisualGuest& g) { return g.leaving && !g.presence.active() && g.presence.current <= 0.001; });
    if (guests_.size() != beforeSize || !anyActive) {
        if (guests_.isEmpty())
            hide();
        const QSize hint = sizeHint();
        if (hint != lastSizeHint_) {
            lastSizeHint_ = hint;
            emit sizeHintChanged();
        }
    }

    if (!activeBubbleGuestId_.isEmpty())
        updateBubblePosition();

    if (!anyActive)
        tickTimer_.stop();

    update();
    if (tray_ && tray_->isVisible())
        tray_->update();
}

QPoint RemoteGuestsStrip::bubbleTipForGuest(const QString& clientId) const
{
    if (isTrayOpen())
        return tray_->bubbleTipForGuest(clientId);
    for (const VisualGuest& g : guests_) {
        if (g.id == clientId && !g.leaving) {
            const qreal bx = isStacked() ? qreal(kPadX) : g.x.current;
            const QRectF r = restingBadgeRect(bx);
            const qreal scaleGrow = r.height() * (kLiftScale - 1.0) * 0.5 * g.lift.current;
            const QPoint local(
                qRound(r.center().x()), qRound(r.top() - g.lift.current * kLiftOffsetY - scaleGrow - kBubbleGap));
            return window() ? mapTo(window(), local) : local;
        }
    }
    return { };
}

void RemoteGuestsStrip::updateBubblePosition()
{
    if (!bubble_ || activeBubbleGuestId_.isEmpty() || !window())
        return;
    const QPoint tip = bubbleTipForGuest(activeBubbleGuestId_);
    if (!tip.isNull())
        bubble_->setContent(activeBubbleText_, tip);
}

void RemoteGuestsStrip::paintEvent(QPaintEvent*)
{
    // While the tray overlay is visible, it owns drawing the morphing tray.
    if (tray_ && tray_->isVisible())
        return;

    QPainter painter(this);
    painter.setRenderHint(QPainter::Antialiasing);

    const qreal groupAlpha = qBound(0.0, groupBlend_.current, 1.0);
    const qreal rowAlpha = 1.0 - groupAlpha;

    // Row mode (<= 3 guests) and collapse/expand transition.
    if (rowAlpha > 0.001) {
        QList<int> foreground;
        for (int i = 0; i < guests_.size(); ++i) {
            const VisualGuest& g = guests_[i];
            if (g.lift.current > 0.01) {
                foreground.append(i);
                continue;
            }
            const qreal presence = qBound(0.0, g.presence.current, 1.0);
            const qreal scale
                = lerp(0.5, 1.0, presence) * lerp(0.6, 1.0, rowAlpha) * lerp(1.0, kHoverScale, g.hover.current);
            const QRectF rect = restingBadgeRect(g.x.current);
            paintBadge(painter, rect, g.emoji, scale, presence * rowAlpha, g.hover.current > 0.5,
                { g.speaker.current, g.strained });
        }
        for (const int idx : foreground) {
            const VisualGuest& g = guests_[idx];
            const qreal presence = qBound(0.0, g.presence.current, 1.0);
            const qreal lift = g.lift.current;
            const qreal scale = lerp(0.5, 1.0, presence) * lerp(1.0, kLiftScale, lift);
            const QRectF rect = restingBadgeRect(g.x.current).translated(0, -lift * kLiftOffsetY);
            paintBadge(painter, rect, g.emoji, scale, presence * rowAlpha, true, { g.speaker.current, g.strained });
        }
    }

    // Collapsed single group icon (> 3 guests). On guest activity, swaps to
    // that guest's animal emoji and pops upward.
    if (groupAlpha > 0.001) {
        qreal activeLift = 0.0;
        QString activeEmoji = lastActiveEmoji_;
        for (const VisualGuest& g : guests_) {
            if (!g.leaving && g.lift.current > activeLift) {
                activeLift = g.lift.current;
                activeEmoji = g.emoji;
            }
        }
        const bool anyStrained = std::any_of(guests_.cbegin(), guests_.cend(),
            [](const VisualGuest& g) { return !g.leaving && g.strained; });
        const qreal liftClamped = qBound(0.0, activeLift, 1.0);
        const QRectF slotRect = restingBadgeRect(kPadX);
        const qreal baseScale = lerp(0.5, 1.0, groupAlpha) * lerp(1.0, kHoverScale, groupHover_.current);

        // People group icon fades/shrinks out while an active animal pops up.
        paintGroupIcon(painter, slotRect, baseScale * lerp(1.0, 0.45, liftClamped), groupAlpha * (1.0 - liftClamped),
            { groupSpeaker_.current, anyStrained });

        // Active animal pops in and jumps upward in place of the group icon.
        if (activeLift > 0.01 && !activeEmoji.isEmpty()) {
            const qreal popScale = lerp(0.45, kLiftScale, activeLift);
            const QRectF liftedRect = slotRect.translated(0, -activeLift * kLiftOffsetY);
            paintBadge(painter, liftedRect, activeEmoji, popScale, groupAlpha * liftClamped, true, { });
        }
    }
}

int RemoteGuestsStrip::hitTestStrip(const QPoint& pos) const
{
    const QList<int> shown = visibleStripIndices();
    for (int i = shown.size() - 1; i >= 0; --i) {
        const VisualGuest& g = guests_[shown[i]];
        const QRectF r = restingBadgeRect(g.x.current).translated(0, -g.lift.current * kLiftOffsetY);
        if (r.contains(pos))
            return shown[i];
    }
    return -1;
}

void RemoteGuestsStrip::mouseMoveEvent(QMouseEvent* event)
{
    const QPoint pos = event->position().toPoint();
    const qint64 now = nowMs();
    if (isStacked()) {
        const bool over = stackHitRect().contains(pos);
        if (over != hoveredStack_) {
            hoveredStack_ = over;
            groupHover_.animateTo(over ? 1.0 : 0.0, now, kHoverAnimMs, QEasingCurve::OutCubic);
            setCursor(over ? Qt::PointingHandCursor : Qt::ArrowCursor);
            ensureTicking();
        }
    } else {
        if (hoveredStack_) {
            hoveredStack_ = false;
            groupHover_.animateTo(0.0, now, kHoverAnimMs, QEasingCurve::OutCubic);
            ensureTicking();
        }
        const int hit = hitTestStrip(pos);
        const QString nextId = hit >= 0 ? guests_[hit].id : QString();
        if (nextId != hoveredGuestId_) {
            hoveredGuestId_ = nextId;
            for (VisualGuest& g : guests_)
                g.hover.animateTo(g.id == hoveredGuestId_ ? 1.0 : 0.0, now, kHoverAnimMs, QEasingCurve::OutCubic);
            setCursor(hit >= 0 ? Qt::PointingHandCursor : Qt::ArrowCursor);
            ensureTicking();
        }
    }
    event->accept();
}

void RemoteGuestsStrip::mousePressEvent(QMouseEvent* event)
{
    if (event->button() != Qt::LeftButton && event->button() != Qt::RightButton) {
        QWidget::mousePressEvent(event);
        return;
    }
    const QPoint pos = event->position().toPoint();
    if (isStacked()) {
        pressedStack_ = stackHitRect().contains(pos);
        pressedGuestId_.clear();
    } else {
        const int hit = hitTestStrip(pos);
        pressedGuestId_ = hit >= 0 ? guests_[hit].id : QString();
        pressedStack_ = false;
    }
    event->accept();
}

void RemoteGuestsStrip::mouseReleaseEvent(QMouseEvent* event)
{
    const QPoint pos = event->position().toPoint();
    if (isStacked()) {
        if (pressedStack_ && stackHitRect().contains(pos))
            openTray();
    } else if (!pressedGuestId_.isEmpty()) {
        const int hit = hitTestStrip(pos);
        if (hit >= 0 && guests_[hit].id == pressedGuestId_) {
            const QRectF r = restingBadgeRect(guests_[hit].x.current);
            showGuestMenu(pressedGuestId_, mapToGlobal(r.center().toPoint()));
        }
    }
    pressedStack_ = false;
    pressedGuestId_.clear();
    event->accept();
}

void RemoteGuestsStrip::leaveEvent(QEvent*)
{
    const qint64 now = nowMs();
    if (hoveredStack_) {
        hoveredStack_ = false;
        groupHover_.animateTo(0.0, now, kHoverAnimMs, QEasingCurve::OutCubic);
        ensureTicking();
    }
    if (!hoveredGuestId_.isEmpty()) {
        hoveredGuestId_.clear();
        for (VisualGuest& g : guests_)
            g.hover.animateTo(0.0, now, kHoverAnimMs, QEasingCurve::OutCubic);
        ensureTicking();
    }
    unsetCursor();
    update();
}

void RemoteGuestsStrip::hideEvent(QHideEvent* event)
{
    if (bubble_)
        bubble_->hide();
    if (tray_)
        tray_->closeAnimated();
    QWidget::hideEvent(event);
}

void RemoteGuestsStrip::moveEvent(QMoveEvent* event)
{
    QWidget::moveEvent(event);
    updateBubblePosition();
    if (tray_ && tray_->isVisible())
        tray_->refresh();
}

void RemoteGuestsStrip::resizeEvent(QResizeEvent* event)
{
    QWidget::resizeEvent(event);
    updateBubblePosition();
    if (tray_ && tray_->isVisible())
        tray_->refresh();
}

QRect RemoteGuestsStrip::collapsedRectInWindow() const
{
    const QRect hit = stackHitRect();
    if (!window())
        return hit;
    return QRect(mapTo(window(), hit.topLeft()), hit.size());
}

QList<QPointF> RemoteGuestsStrip::collapsedBadgeTopLeftsInWindow() const
{
    QList<QPointF> points;
    const QPoint local(kPadX, kLiftHeadroom);
    const QPointF mapped = window() ? QPointF(mapTo(window(), local)) : QPointF(local);
    points.append(mapped);
    return points;
}

void RemoteGuestsStrip::openTray()
{
    if (!isStacked() || !window())
        return;
    if (!tray_ || tray_->parentWidget() != window()) {
        delete tray_.data();
        tray_ = new TrayOverlay(this, window());
    }
    tray_->open();
    update();
}

void RemoteGuestsStrip::closeTray()
{
    if (tray_)
        tray_->closeAnimated();
}

void RemoteGuestsStrip::onTrayClosed()
{
    update();
    updateBubblePosition();
}

void RemoteGuestsStrip::showGuestMenu(const QString& clientId, const QPoint& globalPos)
{
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menuOpen_ = true;
    connect(menu, &QObject::destroyed, this, [this]() { menuOpen_ = false; });

    const auto guest = std::find_if(
        guests_.cbegin(), guests_.cend(), [&](const VisualGuest& g) { return g.id == clientId; });
    if (guest != guests_.cend() && remote_.speakersAllowed()) {
        const bool speaker = guest->speaker.target > 0;
        menu->addAction(Theme::icon(QStringLiteral("speaker"), Theme::IconColor::Ink, 16),
            speaker ? tr("Stop playing as a speaker") : tr("Play as a speaker"), this,
            [this, clientId, speaker]() { remote_.setGuestIsSpeaker(clientId, !speaker); });
    }
    menu->addAction(Theme::icon(QStringLiteral("logout"), Theme::IconColor::Ink, 16), tr("Disconnect"), this,
        [this, clientId]() { remote_.disconnectGuest(clientId); });
    menu->addAction(Theme::icon(QStringLiteral("block"), Theme::IconColor::Ink, 16), tr("Block"), this,
        [this, clientId]() { remote_.blockGuest(clientId); });

    Theme::popupMenu(menu, globalPos);
}

} // namespace Ui
