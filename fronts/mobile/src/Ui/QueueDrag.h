#pragma once

#include <QAbstractItemModel>
#include <QPersistentModelIndex>
#include <QPointer>
#include <QTimer>
#include <QtQml/qqmlregistration.h>

namespace Ui {

// A queue entry dragged to another place in the main list, from the finger
// taking it until the list shows it there. The entry is followed by a
// persistent index: the list may change meanwhile (a radio adds tracks, the
// next track starts), and on Android it's a replica, whose changes come late.
// The view draws it; what the drag comes to is decided here.
class QueueDrag : public QObject {
    Q_OBJECT
    QML_ELEMENT
    // The list's: with the roles `uid` and `editable`.
    Q_PROPERTY(QAbstractItemModel* model READ model WRITE setModel NOTIFY modelChanged)
    Q_PROPERTY(State state READ state NOTIFY stateChanged)
    // Where the entry is now, and where it's shown; -1 with nothing dragged.
    Q_PROPERTY(int from READ from NOTIFY rowsChanged)
    Q_PROPERTY(int to READ to WRITE setTo NOTIFY rowsChanged)

public:
    enum State {
        Idle,
        Dragging, // under the finger
        Waiting, // let go: shown at its new place until the list says so
        Settling, // the list has it there; the view finishes its movement
        Returning, // back where it was: cancelled, refused or not answered
    };
    Q_ENUM(State)

    static constexpr int kAnswerMs = 1000;
    static constexpr int kSettleMs = 160;

    using QObject::QObject;

    QAbstractItemModel* model() const { return model_; }
    void setModel(QAbstractItemModel* model);
    State state() const { return state_; }
    int from() const { return state_ == Idle ? -1 : index_.row(); }
    int to() const { return state_ == Idle ? -1 : to_; }
    void setTo(int row);

    // Takes the entry of this row; false if it can't be moved.
    Q_INVOKABLE bool start(int row);
    // Lets it go where it's shown: moveRequested(), if that's another place.
    Q_INVOKABLE void release();
    Q_INVOKABLE void cancel();
    // The move asked for wasn't made.
    Q_INVOKABLE void refuse(quint64 uid);

signals:
    void modelChanged();
    void stateChanged();
    void rowsChanged();
    // `beforeUid` 0: to the end.
    void moveRequested(quint64 uid, quint64 beforeUid);

private:
    QVariant value(int row, const char* role) const;
    void check();
    void rowsInserted(const QModelIndex& parent, int first, int last);
    void settle();
    void setState(State state);

    QPointer<QAbstractItemModel> model_;
    QPersistentModelIndex index_;
    State state_ = Idle;
    quint64 uid_ = 0;
    quint64 beforeUid_ = 0;
    // index_'s row as last seen: what `to_` is counted against.
    int lastFrom_ = -1;
    int to_ = -1;
    QTimer timer_;
};

} // namespace Ui
