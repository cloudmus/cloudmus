#pragma once

#include <QWidget>

class QPushButton;

namespace App {
class Introduction;
}

namespace Ui {

class AnimatedPresenter;
class LottieSlideDeck;

// The introduction (App::Introduction): its slides over the whole window, as
// on the mobile front. The deck of slides (LottieSlideDeck) with the
// introduction's Lottie pictures, and its two buttons over it.
class IntroductionOverlay : public QWidget {
    Q_OBJECT

public:
    IntroductionOverlay(App::Introduction& introduction, QWidget* window);

    // Up, or on the way; the owner keeps it filling the window.
    bool isPresented() const;
    // The pictures are in motion.
    bool isMoving() const;
    // Every slide's words have room, whole, over the dots.
    bool wordsFit() const;

signals:
    // The last slide's button: on to the sources.
    void started();
    // Gone, the fade out done.
    void dismissed();

protected:
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool focusNextPrevChild(bool next) override;

private:
    void advance();
    // Whether the key is the slides' own; `act`: and does what it's for.
    bool handleKey(QKeyEvent* event, bool act);
    void syncOpen(bool animate);
    void showCurrent();
    void relayout();

    App::Introduction& introduction_;
    AnimatedPresenter* presenter_;
    LottieSlideDeck* deck_;
    QPushButton* skip_;
    QPushButton* next_;
};

} // namespace Ui
