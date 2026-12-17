#pragma once

#include <QAbstractButton>
#include <QPersistentModelIndex>

class QListView;
class QVariantAnimation;

namespace Ui {

class SmoothScroller;

// The way back to the playing track (or, with nothing loaded, the saved
// one): a round button over the list's bottom right corner, there while less
// than half of that row can be seen. The row is the one the model marks with
// TrackListModel::IsCurrentRole.
class CurrentTrackButton : public QAbstractButton {
    Q_OBJECT

public:
    // Over `list`, which has its model already; it goes there by `scroller`.
    CurrentTrackButton(QListView* list, SmoothScroller* scroller);

    // While a row is dragged it stays out of the way.
    void setSuppressed(bool suppressed);
    // Whether it's there, or on its way in.
    bool isOffered() const { return offered_; }
    bool pointsUp() const { return above_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    bool hitButton(const QPoint& pos) const override;

private:
    // The model changed: the row is looked for again, once it has settled.
    void findRowLater();
    void findRow();
    // Whether to show, and which way the arrow points.
    void refresh();
    void reposition();
    void goToRow();
    QRectF circle() const;

    QListView* list_;
    SmoothScroller* scroller_;
    QVariantAnimation* appear_;
    QPersistentModelIndex row_;
    bool findPending_ = false;
    bool suppressed_ = false;
    bool offered_ = false;
    bool above_ = false;
    qreal progress_ = 0;
};

} // namespace Ui
