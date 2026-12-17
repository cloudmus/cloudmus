#pragma once

#include <QPixmap>
#include <QPointF>
#include <QPointer>
#include <QRect>
#include <QWidget>

#include <functional>

#include "ImageCaption.h"

class QVariantAnimation;

namespace Ui {

// A picture grown out of its place over the whole of a window, for a QR code
// to be read off or a photo to be looked at; whole, whatever its shape. Takes
// the keyboard and the mouse meanwhile; a click, Escape or Enter asks to take it
// back (onCloseRequested, dismiss() unless set). Deletes itself once it's back.
class PictureOverlay : public QWidget {
public:
    // Over `window`, given back the focus with `returnFocus` (may be null).
    PictureOverlay(QWidget* window, QWidget* returnFocus);

    // How round its place is: it's that round there, and straightens on the way.
    void setPlaceRadius(qreal radius) { placeRadius_ = radius; }
    // A photo, to be looked into: the wheel makes it larger and smaller, the
    // mouse moves it about; and it melts into its place, which goes on showing.
    void setPhoto(bool photo) { photo_ = photo; }

    // Its place shows the picture whole inside it, over a blurred copy of itself:
    // it grows out of where the picture is in it, and goes back there.
    void setFitsPlace(bool fits) { fitsPlace_ = fits; }

    bool isOpen() const { return open_; }
    // How much larger than fits the window it is.
    qreal zoom() const { return zoom_; }
    // Out of `from` (in the window); `picture` until setPicture() has a better one.
    void present(const QRect& from, const QPixmap& picture);
    // The same picture, sharper. Nothing once it's on its way back.
    void setPicture(const QPixmap& picture);
    // Back to its size that fits, for a picture that's another one now.
    void unzoom() { zoomTo(1, { }); }
    // Back to `from` (where its place is now; the last known otherwise).
    void dismiss(const QRect& from = { });
    // Where a picture of this shape is at rest, in logical pixels.
    QRect placeFor(const QSizeF& picture) const;

    // Says what the picture is, bottom left, over it; each line of it can be
    // clicked, which asks for what it names (onCaptionClicked) rather than
    // for the picture to go.
    void setCaption(const Covers::ImageCaption& caption);

    std::function<void()> onCloseRequested;
    std::function<void(Covers::ImageCaption::Target)> onCaptionClicked;
    // The window's been resized: there's another placeFor().
    std::function<void()> onResized;

protected:
    void paintEvent(QPaintEvent* event) override;
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool focusNextPrevChild(bool next) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseMoveEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    struct CaptionLayout {
        QRect plate;
        // One per line of the caption: where its icon and its text are.
        QList<QRect> lines;
    };
    CaptionLayout captionLayout() const;
    // Which line of the caption is at `pos`; -1 for none.
    int captionLineAt(const QPointF& pos) const;
    void paintCaption(QPainter& painter) const;
    // Where a picture lies in its place, if the place fits it.
    QRect fittedIn(const QRect& place) const;
    void requestClose();
    // A picture of the window as it is under it, into under_.
    void grabUnder();
    void goTo(qreal progress);
    // To `zoom`, smoothly, what's at `at` staying there.
    void zoomTo(qreal zoom, const QPointF& at);
    // `progress` of the way from where the zooming set out to where it goes.
    void zoomStep(qreal progress);
    // No further than the picture's edges.
    void panTo(const QPointF& pan);

    QPointer<QWidget> returnFocus_;
    QPixmap picture_;
    // The window under it, painted instead of it.
    QPixmap under_;
    qreal placeRadius_ = 0;
    bool photo_ = false;
    bool open_ = false;
    QRect from_;
    // `from_` as it was given, before fitting.
    QRect place_;
    bool fitsPlace_ = false;
    // 0 in its place, 1 over the window.
    qreal progress_ = 0;
    QVariantAnimation* motion_;
    QVariantAnimation* zooming_;
    qreal zoom_ = 1;
    qreal fromZoom_ = 1;
    qreal targetZoom_ = 1;
    QPointF fromPan_;
    // Where the wheel is, from the middle.
    QPointF anchor_;
    QPointF pan_;
    QPointF pressedAt_;
    QPointF pressedPan_;
    bool pressed_ = false;
    bool dragged_ = false;
    QList<Covers::ImageCaption::Line> caption_;
    int pressedLine_ = -1;
    int hoveredLine_ = -1;
};

} // namespace Ui
