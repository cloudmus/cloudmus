#include "HeadedListView.h"

#include <QEvent>
#include <QScrollBar>
#include <QSignalBlocker>

#include "SmoothScroller.h"

namespace Ui {

HeadedListView::HeadedListView(QWidget* parent)
    : QListView(parent)
    , scroller_(SmoothScroller::attach(this))
{
    setVerticalScrollMode(ScrollPerPixel); // the header has no rows to step by
}

void HeadedListView::setHeader(QWidget* header)
{
    header_ = header;
    fitHeader();
}

// Everything QListView says of a row's place on screen goes through this.
int HeadedListView::verticalOffset() const { return QListView::verticalOffset() - headerHeight_; }

void HeadedListView::updateGeometries()
{
    if (headerHeight_ == 0) {
        QListView::updateGeometries();
        return;
    }
    QScrollBar* bar = verticalScrollBar();
    const int value = bar->value();
    {
        // It sets the range for the rows alone, which may cut the value.
        const QSignalBlocker blocker(bar);
        QListView::updateGeometries();
    }
    const int rows = model() && model()->rowCount(rootIndex()) > 0 ? contentsSize().height() : 0;
    bar->setRange(0, qMax(0, headerHeight_ + rows - viewport()->height()));
    bar->setValue(value);
    placeHeader();
}

void HeadedListView::scrollContentsBy(int dx, int dy)
{
    QListView::scrollContentsBy(dx, dy);
    placeHeader();
}

bool HeadedListView::viewportEvent(QEvent* event)
{
    const bool handled = QListView::viewportEvent(event);
    // LayoutRequest: the header's updateGeometry(), or it came or went.
    if (event->type() == QEvent::LayoutRequest || event->type() == QEvent::Resize)
        fitHeader();
    return handled;
}

void HeadedListView::showEvent(QShowEvent* event)
{
    QListView::showEvent(event);
    fitHeader(); // no LayoutRequest comes to a hidden one
}

void HeadedListView::fitHeader()
{
    if (header_ == nullptr)
        return;
    const int height = header_->isHidden() ? 0 : header_->heightForWidth(viewport()->width());
    if (height != headerHeight_) {
        const int value = verticalScrollBar()->value();
        // Scrolled past, the rows stay where they are; shrunk to out of
        // sight, it leaves the first row at the top.
        int shift = 0;
        if (value > 0 && value >= headerHeight_)
            shift = height - headerHeight_;
        else if (value > height)
            shift = height - value;
        // While the range has room for it.
        if (shift < 0)
            scroller_->shift(shift);
        headerHeight_ = height;
        updateGeometries();
        if (shift > 0)
            scroller_->shift(shift);
        viewport()->update();
    }
    placeHeader();
}

void HeadedListView::placeHeader()
{
    if (header_ != nullptr)
        header_->setGeometry(0, -verticalScrollBar()->value(), viewport()->width(), headerHeight_);
}

} // namespace Ui
