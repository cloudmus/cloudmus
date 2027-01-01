#include "QueueDrag.h"

namespace Ui {

void QueueDrag::setModel(QAbstractItemModel* model)
{
    if (model == model_)
        return;
    setState(Idle);
    if (model_)
        model_->disconnect(this);
    model_ = model;
    if (model_) {
        connect(model_, &QAbstractItemModel::rowsInserted, this, &QueueDrag::rowsInserted);
        connect(model_, &QAbstractItemModel::rowsRemoved, this, &QueueDrag::check);
        connect(model_, &QAbstractItemModel::modelReset, this, &QueueDrag::check);
        connect(model_, &QAbstractItemModel::dataChanged, this, &QueueDrag::check);
    }
    emit modelChanged();
}

void QueueDrag::setTo(int row)
{
    if (state_ != Dragging)
        return;
    row = qBound(0, row, model_->rowCount() - 1);
    if (row == to_)
        return;
    to_ = row;
    emit rowsChanged();
}

bool QueueDrag::start(int row)
{
    if (!model_ || state_ == Dragging || state_ == Waiting)
        return false;
    const quint64 uid = value(row, "uid").toULongLong();
    if (uid == 0 || !value(row, "editable").toBool())
        return false;
    timer_.stop();
    uid_ = uid;
    index_ = model_->index(row, 0);
    lastFrom_ = to_ = row;
    setState(Dragging);
    emit rowsChanged();
    return true;
}

void QueueDrag::release()
{
    if (state_ != Dragging)
        return;
    const int row = index_.row();
    if (to_ == row) {
        cancel();
        return;
    }
    // Before the row under the finger going up, after it going down.
    const int before = to_ < row ? to_ : to_ + 1;
    beforeUid_ = 0;
    if (before < model_->rowCount()) {
        beforeUid_ = value(before, "uid").toULongLong();
        // Not fetched: better not moved than moved to the end.
        if (beforeUid_ == 0) {
            cancel();
            return;
        }
    }
    setState(Waiting);
    timer_.disconnect(this);
    connect(&timer_, &QTimer::timeout, this, &QueueDrag::cancel);
    timer_.setSingleShot(true);
    timer_.start(kAnswerMs);
    // Last: an answer may come at once.
    emit moveRequested(uid_, beforeUid_);
}

void QueueDrag::cancel()
{
    if (state_ != Dragging && state_ != Waiting)
        return;
    if (!index_.isValid()) {
        setState(Idle);
        return;
    }
    setState(Returning);
    to_ = index_.row();
    emit rowsChanged();
    timer_.disconnect(this);
    connect(&timer_, &QTimer::timeout, this, [this]() { setState(Idle); });
    timer_.setSingleShot(true);
    timer_.start(kSettleMs);
}

void QueueDrag::refuse(quint64 uid)
{
    if (state_ == Waiting && uid == uid_)
        cancel();
}

QVariant QueueDrag::value(int row, const char* role) const
{
    const int key = model_->roleNames().key(role, -1);
    const QModelIndex index = model_->index(row, 0);
    return key < 0 || !index.isValid() ? QVariant() : model_->data(index, key);
}

void QueueDrag::rowsInserted(const QModelIndex&, int first, int last)
{
    // The second half of the move asked for. What's in the row isn't known yet
    // over a replica: its place is.
    if (state_ == Waiting && !index_.isValid() && first == last && first == to_) {
        index_ = model_->index(first, 0);
        settle();
    } else {
        check();
    }
}

void QueueDrag::check()
{
    if (state_ == Idle)
        return;
    if (!index_.isValid()) {
        // A move comes as the row gone and come again (rowsInserted()).
        if (state_ == Waiting && model_->rowCount() > 0) {
            emit rowsChanged();
            return;
        }
        // Removed, or the list made anew: nothing left to show.
        setState(Idle);
        return;
    }
    const int row = index_.row();
    if (state_ == Waiting) {
        const quint64 next = row + 1 < model_->rowCount() ? value(row + 1, "uid").toULongLong() : 0;
        const bool last = row + 1 == model_->rowCount();
        if (beforeUid_ == 0 ? last : next == beforeUid_) {
            settle();
            return;
        }
    }
    // It started playing under the finger, say. (An unfetched role says nothing.)
    const QVariant editable = value(row, "editable");
    if (state_ == Dragging && editable.isValid() && !editable.toBool()) {
        lastFrom_ = row;
        cancel();
        return;
    }
    if (row != lastFrom_) {
        // Rows came or went above it: the place shown moves along.
        to_ = state_ == Dragging || state_ == Waiting ? qBound(0, to_ + row - lastFrom_, model_->rowCount() - 1) : row;
        lastFrom_ = row;
        emit rowsChanged();
    }
}

void QueueDrag::settle()
{
    // The state first: the view stops animating rows before they're told apart.
    setState(Settling);
    lastFrom_ = to_ = index_.row();
    emit rowsChanged();
    timer_.disconnect(this);
    connect(&timer_, &QTimer::timeout, this, [this]() { setState(Idle); });
    timer_.setSingleShot(true);
    timer_.start(kSettleMs);
}

void QueueDrag::setState(State state)
{
    if (state == state_)
        return;
    state_ = state;
    if (state == Idle) {
        timer_.stop();
        index_ = QPersistentModelIndex();
    }
    emit stateChanged();
    if (state == Idle)
        emit rowsChanged();
}

} // namespace Ui
