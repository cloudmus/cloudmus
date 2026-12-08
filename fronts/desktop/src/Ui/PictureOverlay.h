#pragma once

#include <QPixmap>
#include <QPointer>
#include <QRect>
#include <QWidget>

#include <functional>

#include "Transition.h"

namespace Ui {

// A picture grown out of its place over the whole of a window, for a QR code
// to be read off or a photo to be looked at; whole, whatever its shape. Takes
// the keyboard and the mouse meanwhile; a click, Escape or Enter asks to take it
// back (onCloseRequested, dismiss() unless set). Deletes itself once it's back.
class PictureOverlay : public QWidget {
public:
    // Over `window`, given back the focus with `returnFocus` (may be null).
    PictureOverlay(QWidget* window, QWidget* returnFocus);

    bool isOpen() const { return open_; }
    // Out of `from` (in the window); `picture` until setPicture() has a better one.
    void present(const QRect& from, const QPixmap& picture);
    // The same picture, sharper. Nothing once it's on its way back.
    void setPicture(const QPixmap& picture);
    // Back to `from` (where its place is now; the last known otherwise).
    void dismiss(const QRect& from = { });
    // How large a picture of this shape is at rest, in logical pixels.
    QRect placeFor(const QSizeF& picture) const;

    std::function<void()> onCloseRequested;
    // The window's been resized: there's another placeFor().
    std::function<void()> onResized;

protected:
    void paintEvent(QPaintEvent* event) override;
    bool event(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool focusNextPrevChild(bool next) override;
    void keyPressEvent(QKeyEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;

private:
    void requestClose();
    // The resting picture moved and scaled to cover `from`.
    LayerState placedAt(const QRect& from, const QPixmap& picture) const;

    QPointer<QWidget> returnFocus_;
    bool open_ = false;
    QRect from_;
    // The value is a stand-in: the backdrop is only its opacity.
    LayerTransition<int> backdrop_;
    LayerTransition<QPixmap> picture_;
};

} // namespace Ui
