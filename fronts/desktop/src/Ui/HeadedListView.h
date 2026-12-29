#pragma once

#include <QListView>

namespace Ui {

class SmoothScroller;

// A list with a widget above its first row that scrolls away with the rows,
// as one page. The widget is as tall as its heightForWidth() says and, hidden,
// takes no room. Growing or shrinking out of sight, above the rows on screen,
// it leaves those where they are.
class HeadedListView : public QListView {
    Q_OBJECT

public:
    explicit HeadedListView(QWidget* parent = nullptr);

    // A child of viewport(). Watches its updateGeometry().
    void setHeader(QWidget* header);

protected:
    int verticalOffset() const override;
    void updateGeometries() override;
    void scrollContentsBy(int dx, int dy) override;
    bool viewportEvent(QEvent* event) override;
    void showEvent(QShowEvent* event) override;

private:
    // Takes up the header's height as it is now.
    void fitHeader();
    void placeHeader();

    SmoothScroller* scroller_ = nullptr;
    QWidget* header_ = nullptr;
    int headerHeight_ = 0;
};

} // namespace Ui
