#pragma once

#include <QPointer>
#include <QWidget>

class QPropertyAnimation;

namespace Ui {

// A panel popped up from a button, with the look of the menus: their shadow,
// corners and glass. Closes like one (a click outside, Escape) and deletes
// itself. A subclass lays its content out within shadowMargin().
class PopupPanel : public QWidget {
    Q_OBJECT

public:
    explicit PopupPanel(QWidget* parent = nullptr);

    // Opens from `button`, as menus do (Theme::dropRect()).
    void popup(QWidget* button);

protected:
    // The margin reserved for the shadow — none unless it's painted in the
    // panel's own window (Theme::PopupLook).
    static int shadowMargin();
    // At the button, kept on screen — again whenever it grows or shrinks.
    void place();
    // It really closes, any fading out done.
    virtual void closed() { }

    void paintEvent(QPaintEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void closeEvent(QCloseEvent* event) override;

private:
    QPointer<QWidget> button_;
#ifdef Q_OS_WIN
    // Fades the whole window in and out: Windows doesn't animate a popup
    // the way Linux compositors do, and it would just pop in and vanish.
    QPropertyAnimation* fade_ = nullptr;
    bool fadedOut_ = false;
#endif
};

} // namespace Ui
