#include "QueueListView.h"

#include <QApplication>
#include <QEasingCurve>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QPainter>
#include <QPainterPath>
#include <QScrollBar>
#include <QSet>

#include <algorithm>
#include <cmath>

#include "ActivePlaylist.h"
#include "ActiveTracks.h"
#include "FrameClock.h"
#include "Shadow.h"
#include "SwipeOut.h"
#include "Tokens.h"
#include "TrackRowDelegate.h"
#include "WheelSwipe.h"

namespace Ui {

using ViewModel::ActiveTracks;

namespace {
// How long the other rows take to part for the dragged one.
constexpr int kShiftMs = 160;
// A row held still for this long before it's let go isn't thrown.
constexpr qint64 kThrowMs = 100;
// The lifted row: the same in every front.
constexpr int kLiftRadius = 12;
constexpr int kShadowReach = 12;
constexpr int kShadowOffsetY = 3;
constexpr int kShadowMaxAlpha = 48;
// Kept from the list's sides, for the corners and the shadow to show.
constexpr int kLiftInset = 4;
// The list scrolls by itself with the pointer this close to an edge, up to
// this fast at the edge and past it.
constexpr int kScrollZone = 56;
constexpr qreal kScrollSpeed = 1100;
} // namespace

QueueListView::QueueListView(ViewModel::ActivePlaylist& activePlaylist, TrackRowDelegate* delegate, QWidget* parent)
    : QListView(parent)
    , activePlaylist_(activePlaylist)
    , delegate_(delegate)
{
    setItemDelegate(delegate);
    delegate_->setGripsEnabled(true);
    // Lists of thousands of rows: one row's size is every row's.
    setUniformItemSizes(true);
    clock_.start();
    ticker_ = new FrameTicker(this);
    connect(ticker_, &FrameTicker::frame, this, &QueueListView::tick);
    // The wheel, during a drag: another row comes under the pointer.
    connect(verticalScrollBar(), &QScrollBar::valueChanged, this, [this]() {
        if (isDragging()) {
            updateTarget();
            viewport()->update();
        }
    });
}

void QueueListView::setModel(QAbstractItemModel* model)
{
    QListView::setModel(model);
    if (model == nullptr)
        return;
    // After the view's own connections, made above: rows are found again
    // once it has taken the change in.
    connect(model, &QAbstractItemModel::rowsInserted, this, &QueueListView::onModelChanged);
    connect(model, &QAbstractItemModel::rowsRemoved, this, &QueueListView::onModelChanged);
    connect(model, &QAbstractItemModel::rowsMoved, this, &QueueListView::onModelChanged);
    connect(model, &QAbstractItemModel::layoutChanged, this, &QueueListView::onModelChanged);
    connect(model, &QAbstractItemModel::modelReset, this, &QueueListView::onModelChanged);
    connect(model, &QAbstractItemModel::dataChanged, this,
        [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
            if (roles.isEmpty() || roles.contains(ActiveTracks::EditableRole))
                onModelChanged();
        });
}

void QueueListView::setMovingEnabled(bool enabled)
{
    if (movingEnabled_ == enabled)
        return;
    movingEnabled_ = enabled;
    delegate_->setGripsEnabled(enabled);
    if (!enabled)
        finishDrag(false);
    viewport()->update();
}

quint64 QueueListView::uidAt(int row) const { return model()->index(row, 0).data(ActiveTracks::UidRole).toULongLong(); }

int QueueListView::rowOfUid(quint64 uid) const
{
    const int count = model()->rowCount();
    for (int row = 0; row < count; ++row) {
        if (uidAt(row) == uid)
            return row;
    }
    return -1;
}

bool QueueListView::canMove(const QModelIndex& index) const
{
    // Editable rows are queue entries: there's none before there's a queue.
    return movingEnabled_ && canRemove(index);
}

bool QueueListView::canRemove(const QModelIndex& index) const
{
    return index.isValid() && index.data(ActiveTracks::EditableRole).toBool();
}

QList<quint64> QueueListView::removableSelection() const
{
    QModelIndexList rows = selectionModel()->selectedRows();
    std::sort(rows.begin(), rows.end());
    QList<quint64> uids;
    for (const QModelIndex& index : std::as_const(rows)) {
        if (canRemove(index))
            uids.append(index.data(ActiveTracks::UidRole).toULongLong());
    }
    return uids;
}

void QueueListView::removeEntries(const QList<quint64>& uids)
{
    if (uids.isEmpty())
        return;
    // The first row that stays after the last one gone, else the last before.
    const QSet<quint64> gone(uids.cbegin(), uids.cend());
    int last = -1;
    for (int row = 0; row < model()->rowCount(); ++row) {
        if (gone.contains(uidAt(row)))
            last = row;
    }
    if (last < 0)
        return;
    quint64 neighbor = 0;
    for (int row = last + 1; row < model()->rowCount() && neighbor == 0; ++row)
        neighbor = uidAt(row);
    for (int row = last - 1; row >= 0 && neighbor == 0; --row) {
        if (!gone.contains(uidAt(row)))
            neighbor = uidAt(row);
    }
    for (const quint64 uid : uids)
        activePlaylist_.removeFromQueue(uid);
    if (const int row = neighbor != 0 ? rowOfUid(neighbor) : -1; row >= 0)
        selectionModel()->setCurrentIndex(
            model()->index(row, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
}

void QueueListView::moveCurrent(int delta)
{
    const QModelIndex index = currentIndex();
    if (!canMove(index))
        return;
    const int row = index.row();
    const int to = row + delta;
    if (to < 0 || to >= model()->rowCount())
        return;
    // Down is to before the one after the next.
    const int before = delta < 0 ? to : to + 1;
    const quint64 uid = uidAt(row);
    if (!activePlaylist_.moveInQueue(uid, before < model()->rowCount() ? uidAt(before) : 0))
        return;
    if (const int now = rowOfUid(uid); now >= 0) {
        selectionModel()->setCurrentIndex(
            model()->index(now, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
        scrollTo(model()->index(now, 0), QAbstractItemView::EnsureVisible);
    }
}

void QueueListView::updateCursor(const QPoint& pos)
{
    if (isDragging()) {
        viewport()->setCursor(Qt::ClosedHandCursor);
        return;
    }
    const QModelIndex index = indexAt(pos);
    if (canMove(index) && delegate_->gripHitRect(visualRect(index)).contains(pos))
        viewport()->setCursor(Qt::OpenHandCursor);
    else
        viewport()->unsetCursor();
}

void QueueListView::mousePressEvent(QMouseEvent* event)
{
    if (isDragging()) {
        // Another button: never mind.
        finishDrag(false);
        return;
    }
    if (isSwiping()) {
        const bool byWheel = swipeByWheel_;
        cancelSwipe();
        if (!byWheel)
            return;
    }
    pressUid_ = 0;
    pressSpent_ = false;
    const QPoint pos = event->position().toPoint();
    if (event->button() == Qt::LeftButton && event->modifiers() == Qt::NoModifier) {
        const QModelIndex index = indexAt(pos);
        if (canRemove(index)) {
            pressUid_ = index.data(ActiveTracks::UidRole).toULongLong();
            pressPos_ = pos;
        }
    }
    QListView::mousePressEvent(event);
}

void QueueListView::mouseMoveEvent(QMouseEvent* event)
{
    const QPoint pos = event->position().toPoint();
    if (!(event->buttons() & Qt::LeftButton)) {
        // The release went elsewhere.
        pressUid_ = 0;
        pressSpent_ = false;
        finishDrag(false);
        if (!swipeByWheel_)
            cancelSwipe();
        QListView::mouseMoveEvent(event);
        updateCursor(pos);
        return;
    }
    if (isDragging()) {
        pointerY_ = pos.y();
        updateTarget();
        viewport()->update();
        return;
    }
    if (pressSpent_) {
        if (isSwiping() && !swipeByWheel_)
            moveSwipe(pos.x() - pressPos_.x());
        return;
    }
    if (pressUid_ == 0) {
        QListView::mouseMoveEvent(event);
        return;
    }
    // Kept from the view: it would stretch the selection over the rows
    // passed.
    const QPoint gone = pos - pressPos_;
    if (gone.manhattanLength() < QApplication::startDragDistance())
        return;
    // One way or the other, chosen once. The grip only moves.
    const quint64 uid = std::exchange(pressUid_, 0);
    const QModelIndex index = model()->index(rowOfUid(uid), 0);
    const bool movable = canMove(index);
    const bool onGrip = movable && delegate_->gripHitRect(visualRect(index)).contains(pressPos_);
    if (qAbs(gone.x()) > qAbs(gone.y()) && !onGrip) {
        pressSpent_ = true;
        startSwipe(uid, false);
        moveSwipe(gone.x());
    } else if (movable) {
        pointerY_ = pos.y();
        startDrag(uid);
    } else {
        QListView::mouseMoveEvent(event);
    }
}

void QueueListView::mouseReleaseEvent(QMouseEvent* event)
{
    pressUid_ = 0;
    if (isDragging()) {
        if (event->button() == Qt::LeftButton) {
            pointerY_ = event->position().toPoint().y();
            updateTarget();
            finishDrag(true);
            updateCursor(event->position().toPoint());
        }
        return;
    }
    if (pressSpent_) {
        if (event->button() == Qt::LeftButton) {
            pressSpent_ = false;
            if (isSwiping() && !swipeByWheel_)
                releaseSwipe(sinceLastSwipeMove());
        }
        return;
    }
    QListView::mouseReleaseEvent(event);
}

void QueueListView::keyPressEvent(QKeyEvent* event)
{
    if (isDragging()) {
        if (event->key() == Qt::Key_Escape)
            finishDrag(false);
        return;
    }
    if (isSwiping()) {
        if (event->key() == Qt::Key_Escape)
            cancelSwipe();
        return;
    }
    // macOS puts the arrows on the keypad.
    const Qt::KeyboardModifiers modifiers = event->modifiers() & ~Qt::KeypadModifier;
    if (modifiers == Qt::AltModifier && (event->key() == Qt::Key_Up || event->key() == Qt::Key_Down)) {
        moveCurrent(event->key() == Qt::Key_Up ? -1 : 1);
        return;
    }
    bool isDelete = event->key() == Qt::Key_Delete;
#ifdef Q_OS_MACOS
    // The key macOS calls Delete.
    isDelete = isDelete || event->key() == Qt::Key_Backspace;
#endif
    if (isDelete && modifiers == Qt::NoModifier) {
        // Held down, it must not eat its way through the queue.
        if (!event->isAutoRepeat())
            removeEntries(removableSelection());
        return;
    }
    QListView::keyPressEvent(event);
}

bool QueueListView::event(QEvent* event)
{
    switch (event->type()) {
        case QEvent::ShortcutOverride:
            // Escape is the drag's while there is one, not a shortcut's.
            if ((isDragging() || isSwiping()) && static_cast<QKeyEvent*>(event)->key() == Qt::Key_Escape) {
                event->accept();
                return true;
            }
            break;
        case QEvent::Hide:
        case QEvent::FocusOut:
        case QEvent::WindowDeactivate:
            pressUid_ = 0;
            finishDrag(false);
            cancelSwipe();
            break;
        default:
            break;
    }
    return QListView::event(event);
}

bool QueueListView::viewportEvent(QEvent* event)
{
    if (event->type() == QEvent::UngrabMouse || event->type() == QEvent::TouchCancel) {
        pressUid_ = 0;
        finishDrag(false);
        if (!swipeByWheel_)
            cancelSwipe();
    }
    return QListView::viewportEvent(event);
}

int QueueListView::rowHeight() const { return qMax(1, sizeHintForRow(0)); }

int QueueListView::contentTop() const { return visualRect(model()->index(0, 0)).top(); }

int QueueListView::draggedTop() const
{
    const int height = rowHeight();
    const int top = contentTop();
    // Within the list and within sight.
    const int lowest = qMax(0, top);
    const int highest = qMin(viewport()->height() - height, top + (model()->rowCount() - 1) * height);
    return qBound(lowest, pointerY_ - grabOffset_, qMax(lowest, highest));
}

void QueueListView::startDrag(quint64 uid)
{
    finishSettling();
    const int row = rowOfUid(uid);
    if (row < 0 || !canMove(model()->index(row, 0)))
        return;
    const QModelIndex index = model()->index(row, 0);
    dragUid_ = uid;
    dragRow_ = targetRow_ = row;
    // Within the row, wherever it has gone since the press.
    grabOffset_ = qBound(0, pressPos_.y() - visualRect(index).top(), rowHeight() - 1);
    shifts_.clear();
    scrollRemainder_ = 0;
    lastTickMs_ = clock_.elapsed();
    delegate_->cancelPress();
    selectionModel()->setCurrentIndex(index, QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    setFocus(Qt::MouseFocusReason);
    viewport()->setCursor(Qt::ClosedHandCursor);
    ticker_->start();
    updateTarget();
    viewport()->update();
    emit draggingChanged(true);
}

void QueueListView::finishDrag(bool commit)
{
    if (!isDragging())
        return;
    const quint64 uid = std::exchange(dragUid_, 0);
    const int from = std::exchange(dragRow_, -1);
    const int to = std::exchange(targetRow_, -1);
    shifts_.clear();
    ticker_->stop();
    viewport()->unsetCursor();
    if (commit && from >= 0 && to != from) {
        // The entry that will follow it: rows past its place are one further
        // on while it's still there.
        const int before = to < from ? to : to + 1;
        activePlaylist_.moveInQueue(uid, before < model()->rowCount() ? uidAt(before) : 0);
        if (const int row = rowOfUid(uid); row >= 0)
            selectionModel()->setCurrentIndex(
                model()->index(row, 0), QItemSelectionModel::ClearAndSelect | QItemSelectionModel::Rows);
    }
    viewport()->update();
    emit draggingChanged(false);
}

qreal QueueListView::restingShift(int row) const
{
    // The dragged row's old place closes up, and one opens at the target.
    if (row > dragRow_ && row <= targetRow_)
        return -rowHeight();
    if (row < dragRow_ && row >= targetRow_)
        return rowHeight();
    return 0;
}

qreal QueueListView::shiftOf(int row) const
{
    const qreal to = restingShift(row);
    const auto shift = shifts_.constFind(uidAt(row));
    if (shift == shifts_.cend())
        return to;
    const qreal t = qBound(0.0, qreal(clock_.elapsed() - shift->startMs) / kShiftMs, 1.0);
    return shift->from + (to - shift->from) * QEasingCurve(QEasingCurve::OutCubic).valueForProgress(t);
}

void QueueListView::updateTarget()
{
    const int height = rowHeight();
    const int count = model()->rowCount();
    const int target = qBound(0, int(std::lround(qreal(draggedTop() - contentTop()) / height)), count - 1);
    if (target == targetRow_)
        return;
    // The rows between the two places go on from where they are.
    const int first = qMax(0, qMin(target, targetRow_));
    const int last = qMin(count - 1, qMax(target, targetRow_));
    QHash<quint64, Shift> moving;
    for (int row = first; row <= last; ++row) {
        if (row != dragRow_)
            moving.insert(uidAt(row), Shift { shiftOf(row), clock_.elapsed() });
    }
    targetRow_ = target;
    shifts_.insert(moving);
}

void QueueListView::enableWheelSwipe()
{
    auto* wheel = new WheelSwipe(viewport());
    connect(wheel, &WheelSwipe::began, this, [this](const QPoint& pos) {
        const QModelIndex index = indexAt(pos);
        // A button is down: it's a drag's or a swipe's, or about to be.
        if (isDragging() || isSwiping() || pressUid_ != 0 || pressSpent_ || !canRemove(index))
            return;
        startSwipe(index.data(ActiveTracks::UidRole).toULongLong(), true);
    });
    connect(wheel, &WheelSwipe::moved, this, [this](qreal distance) {
        if (isSwiping() && swipeByWheel_)
            moveSwipe(distance);
    });
    connect(wheel, &WheelSwipe::released, this, [this](bool assumed) {
        if (isSwiping() && swipeByWheel_)
            releaseSwipe(assumed ? 0 : sinceLastSwipeMove());
    });
}

void QueueListView::startSwipe(quint64 uid, bool byWheel)
{
    // Taken again on its way out, it's gone already.
    finishSettling();
    if (!canRemove(model()->index(rowOfUid(uid), 0)))
        return;
    swipeUid_ = uid;
    swipePhase_ = SwipePhase::Held;
    swipeByWheel_ = byWheel;
    swipeFrom_ = 0;
    swipeSamples_.clear();
    delegate_->cancelPress();
}

void QueueListView::moveSwipe(qreal distance)
{
    if (!isSwiping())
        return;
    const qint64 now = clock_.elapsed();
    swipeFrom_ = distance;
    while (!swipeSamples_.isEmpty() && now - swipeSamples_.first().ms > kThrowMs)
        swipeSamples_.removeFirst();
    swipeSamples_.append({ now, distance });
    viewport()->update();
}

qint64 QueueListView::sinceLastSwipeMove() const
{
    return swipeSamples_.isEmpty() ? 0 : clock_.elapsed() - swipeSamples_.last().ms;
}

void QueueListView::releaseSwipe(qint64 stillFor)
{
    qreal velocity = 0;
    // A mouse is easily jerked that fast by a few pixels: a throw takes the
    // row at least its own height.
    if (swipeSamples_.size() > 1 && stillFor < kThrowMs && qAbs(swipeFrom_) >= rowHeight()) {
        const SwipeSample& first = swipeSamples_.first();
        const SwipeSample& last = swipeSamples_.last();
        velocity = (last.x - first.x) * 1000 / qMax<qint64>(last.ms - first.ms, 10);
    }
    settleSwipe(Swipe::leaves(swipeFrom_, viewport()->width(), velocity) ? SwipePhase::Leaving : SwipePhase::Returning);
}

void QueueListView::cancelSwipe()
{
    if (isSwiping())
        settleSwipe(SwipePhase::Returning);
}

void QueueListView::settleSwipe(SwipePhase phase)
{
    swipeFrom_ = swipeX();
    swipePhase_ = phase;
    settleStartMs_ = clock_.elapsed();
    ticker_->start();
    viewport()->update();
}

qreal QueueListView::swipeX() const
{
    if (swipePhase_ == SwipePhase::Held)
        return swipeFrom_;
    const qreal to = swipePhase_ == SwipePhase::Returning ? 0 : std::copysign(viewport()->width(), swipeFrom_);
    const qreal t = qBound(0.0, qreal(clock_.elapsed() - settleStartMs_) / Swipe::kSettleMs, 1.0);
    return swipeFrom_ + (to - swipeFrom_) * QEasingCurve(QEasingCurve::OutCubic).valueForProgress(t);
}

void QueueListView::removeSwiped()
{
    const quint64 uid = std::exchange(swipeUid_, 0);
    // Where the rows in sight are, and one either side that may come in. The
    // difference is taken after, as the list may scroll too: at its end there
    // is less of it.
    QHash<quint64, qreal> before;
    const auto forRowsInSight = [this](const auto& visit) {
        const int height = rowHeight();
        const int top = contentTop();
        const int first = qMax(0, -top / height - 1);
        const int last = qMin(model()->rowCount() - 1, (viewport()->height() - top) / height + 1);
        for (int row = first; row <= last; ++row)
            visit(row, top + row * height);
    };
    forRowsInSight([&](int row, int y) { before.insert(uidAt(row), y + shiftOf(row)); });

    // Others selected with it stay so; alone, it leaves that to a neighbor.
    const QModelIndexList selected = selectionModel()->selectedRows();
    if (selected.size() == 1 && selected.first().data(ActiveTracks::UidRole).toULongLong() == uid)
        removeEntries({ uid });
    else
        activePlaylist_.removeFromQueue(uid);

    if (rowOfUid(uid) >= 0) {
        // The queue has kept it.
        swipeUid_ = uid;
        settleSwipe(SwipePhase::Returning);
        return;
    }
    shifts_.clear();
    const qint64 now = clock_.elapsed();
    forRowsInSight([&](int row, int y) {
        const quint64 rowUid = uidAt(row);
        if (const auto was = before.constFind(rowUid); was != before.cend() && *was != y)
            shifts_.insert(rowUid, Shift { *was - y, now });
    });
    viewport()->update();
}

void QueueListView::finishSettling()
{
    if (swipeUid_ != 0 && swipePhase_ == SwipePhase::Leaving)
        removeSwiped();
    swipeUid_ = 0;
    shifts_.clear();
    viewport()->update();
}

void QueueListView::onModelChanged()
{
    if (swipeUid_ != 0) {
        const int row = rowOfUid(swipeUid_);
        if (row < 0)
            swipeUid_ = 0;
        else if (swipePhase_ != SwipePhase::Returning && !canRemove(model()->index(row, 0)))
            settleSwipe(SwipePhase::Returning); // it started playing
        viewport()->update();
    }
    if (!isDragging())
        return;
    dragRow_ = rowOfUid(dragUid_);
    // Gone, or it started playing: it stays where the queue has it.
    if (dragRow_ < 0 || !canMove(model()->index(dragRow_, 0))) {
        finishDrag(false);
        return;
    }
    shifts_.clear();
    targetRow_ = dragRow_;
    updateTarget();
    shifts_.clear();
    viewport()->update();
}

qreal QueueListView::scrollSpeed() const
{
    const int zone = qMin(kScrollZone, viewport()->height() / 4);
    if (zone <= 0)
        return 0;
    if (pointerY_ < zone)
        return -kScrollSpeed * qMin(1.0, qreal(zone - pointerY_) / zone);
    const int bottom = viewport()->height() - zone;
    if (pointerY_ > bottom)
        return kScrollSpeed * qMin(1.0, qreal(pointerY_ - bottom) / zone);
    return 0;
}

void QueueListView::tick()
{
    const qint64 now = clock_.elapsed();
    const qint64 previous = std::exchange(lastTickMs_, now);
    if (swipeUid_ != 0 && swipePhase_ != SwipePhase::Held) {
        if (now - settleStartMs_ >= Swipe::kSettleMs) {
            if (swipePhase_ == SwipePhase::Leaving)
                removeSwiped();
            else
                swipeUid_ = 0;
        }
        viewport()->update();
    }
    bool repaint = !shifts_.isEmpty();
    for (auto it = shifts_.begin(); it != shifts_.end();) {
        if (now - it->startMs > kShiftMs)
            it = shifts_.erase(it);
        else
            ++it;
    }
    if (const qreal speed = isDragging() ? scrollSpeed() : 0; speed != 0) {
        scrollRemainder_ += speed * (now - previous) / 1000.0;
        const int step = int(scrollRemainder_);
        scrollRemainder_ -= step;
        if (step != 0) {
            // Repaints and finds the target anew, by valueChanged.
            verticalScrollBar()->setValue(verticalScrollBar()->value() + step);
        }
    }
    if (repaint)
        viewport()->update();
    if (!isDragging() && shifts_.isEmpty() && (swipeUid_ == 0 || isSwiping()))
        ticker_->stop();
}

void QueueListView::paintEvent(QPaintEvent* event)
{
    if ((!isDragging() && swipeUid_ == 0 && shifts_.isEmpty()) || model()->rowCount() == 0) {
        QListView::paintEvent(event);
        return;
    }
    // Only the rows in sight, and one either side that may be shifted in.
    const int height = rowHeight();
    const int top = contentTop();
    const int count = model()->rowCount();
    const int first = qMax(0, -top / height - 1);
    const int last = qMin(count - 1, (viewport()->height() - top) / height + 1);

    QPainter painter(viewport());
    QStyleOptionViewItem option;
    initViewItemOption(&option);
    option.widget = this;
    option.state &= ~(QStyle::State_MouseOver | QStyle::State_HasFocus | QStyle::State_Selected);
    for (int row = first; row <= last; ++row) {
        if (row == dragRow_)
            continue;
        const QModelIndex index = model()->index(row, 0);
        option.rect = QRect(0, top + row * height + qRound(shiftOf(row)), viewport()->width(), height);
        if (!isDragging()) {
            if (swipeUid_ != 0 && uidAt(row) == swipeUid_)
                option.rect.translate(qRound(swipeX()), 0);
            option.state.setFlag(QStyle::State_Selected, selectionModel()->isSelected(index));
            option.state.setFlag(QStyle::State_HasFocus, hasFocus() && index == currentIndex());
        }
        delegate_->paint(&painter, option, index);
    }
    if (!isDragging())
        return;

    option.rect = QRect(0, draggedTop(), viewport()->width(), height);
    const QRect lifted = option.rect.adjusted(kLiftInset, 0, -kLiftInset, 0);
    painter.setRenderHint(QPainter::Antialiasing);
    Theme::paintSoftShadow(&painter, lifted, kShadowReach, kShadowOffsetY, kShadowMaxAlpha, kLiftRadius);
    QPainterPath surface;
    surface.addRoundedRect(lifted, kLiftRadius, kLiftRadius);
    painter.fillPath(surface, Theme::palette().surfaceRaised);
    delegate_->paintLifted(&painter, option, model()->index(dragRow_, 0));
}

} // namespace Ui
