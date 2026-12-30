#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QList>
#include <QListView>

namespace ViewModel {
class ActivePlaylist;
}

namespace Ui {

class FrameTicker;
class TrackRowDelegate;

// The main list: the queue (ViewModel::ActiveTracks, through any proxy),
// edited in place. A row is dragged up and down by any part of it, or moved
// with Alt+Up/Down; Delete removes the selected ones, and a row dragged
// sideways, or swiped with two fingers on a touchpad, goes out of the queue.
//
// Everything here goes by queue entry (uid), not by row: the list changes
// under the hand, as a radio adds tracks and the playing one moves on. Qt's
// own drag and drop isn't used: it goes through the window system's, which
// shows a picture of the row and no more.
class QueueListView : public QListView {
    Q_OBJECT

public:
    QueueListView(ViewModel::ActivePlaylist& activePlaylist, TrackRowDelegate* delegate, QWidget* parent = nullptr);

    // False while the list is filtered: its neighbors aren't the queue's.
    void setMovingEnabled(bool enabled);
    bool isDragging() const { return dragUid_ != 0; }
    // Whether a row is being swiped, by a button held or by a touchpad.
    bool isSwiping() const { return swipeUid_ != 0 && swipePhase_ == SwipePhase::Held; }
    // Touchpad swipes. After anything else that takes the viewport's wheel.
    void enableWheelSwipe();
    // The selected rows' entries that can be removed.
    QList<quint64> removableSelection() const;
    // Takes them out of the queue; the selection goes to a neighbor.
    void removeEntries(const QList<quint64>& uids);
    void setModel(QAbstractItemModel* model) override;

signals:
    void draggingChanged(bool dragging);

protected:
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void keyPressEvent(QKeyEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    bool event(QEvent* event) override;
    bool viewportEvent(QEvent* event) override;

private:
    // A row on its way aside, or back.
    struct Shift {
        qreal from = 0;
        qint64 startMs = 0;
    };

    enum class SwipePhase {
        Held,
        Returning,
        Leaving
    };
    struct SwipeSample {
        qint64 ms = 0;
        qreal x = 0;
    };

    quint64 uidAt(int row) const;
    int rowOfUid(quint64 uid) const;
    bool canMove(const QModelIndex& index) const;
    void moveCurrent(int delta);
    void updateCursor(const QPoint& pos);

    void startDrag(quint64 uid);
    // Ends the drag, moving the entry to where it was let go if `commit`.
    void finishDrag(bool commit);
    // Where the dragged row would land, from where the pointer is.
    void updateTarget();
    // How far a row stands from its place while one is dragged.
    qreal restingShift(int row) const;
    qreal shiftOf(int row) const;
    bool canRemove(const QModelIndex& index) const;
    void startSwipe(quint64 uid, bool byWheel);
    void moveSwipe(qreal distance);
    // Let go: the row leaves the queue or comes back. `stillFor`: how long
    // ago it was last known to be moving under the hand.
    void releaseSwipe(qint64 stillFor);
    // Never mind: a row that's held comes back.
    void cancelSwipe();
    void settleSwipe(SwipePhase phase);
    qreal swipeX() const;
    // The row has left: takes it out of the queue, and the rest close up.
    void removeSwiped();
    // Ends the motion of the last one swiped at once, wherever it is.
    void finishSettling();
    qint64 sinceLastSwipeMove() const;

    void onModelChanged();
    void tick();
    // The speed the list scrolls at with the pointer there, px/s.
    qreal scrollSpeed() const;
    int rowHeight() const;
    // The top of the first row, in viewport coordinates.
    int contentTop() const;
    int draggedTop() const;

    ViewModel::ActivePlaylist& activePlaylist_;
    TrackRowDelegate* delegate_;
    bool movingEnabled_ = true;

    // A press that may turn into a drag or a swipe.
    quint64 pressUid_ = 0;
    QPoint pressPos_;

    quint64 dragUid_ = 0;
    int dragRow_ = -1;
    // The row it would take.
    int targetRow_ = -1;
    int grabOffset_ = 0;
    int pointerY_ = 0;
    QHash<quint64, Shift> shifts_;
    QElapsedTimer clock_;
    FrameTicker* ticker_ = nullptr;
    qint64 lastTickMs_ = 0;
    qreal scrollRemainder_ = 0;

    // The row swiped, until it's back in its place or gone.
    quint64 swipeUid_ = 0;
    SwipePhase swipePhase_ = SwipePhase::Held;
    bool swipeByWheel_ = false;
    // Where it's held, or where it has set off from by itself.
    qreal swipeFrom_ = 0;
    qint64 settleStartMs_ = 0;
    // The last moves, for the speed it's thrown at.
    QList<SwipeSample> swipeSamples_;
    // The button that swiped is still down: its moves aren't the view's.
    bool pressSpent_ = false;
};

} // namespace Ui
