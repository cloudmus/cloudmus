#pragma once

#include <QElapsedTimer>
#include <QFont>
#include <QPixmap>
#include <QRect>
#include <QStringList>
#include <QVariantAnimation>
#include <QWidget>

#include <functional>

#include "FrameClock.h"
#include "Slides.h"
#include "Transition.h"

class QPushButton;

namespace App {
class Introduction;
}

namespace Timing {
class Debounce;
}

namespace Ui {

class AnimatedPresenter;

// The introduction (App::Introduction): its slides over the whole window, as
// on the mobile front. A generated background whose colors flow from slide to
// slide; the picture (Intro::paintArt()) beside the words, or above them in a
// narrow window. The pictures move only on screen, in the window in front.
// All but the two buttons is painted, and placed by hand: the slides glide.
class IntroductionOverlay : public QWidget {
    Q_OBJECT

public:
    // `sourceIcons`: the sources' icon files, as they are now.
    IntroductionOverlay(App::Introduction& introduction, std::function<QStringList()> sourceIcons, QWidget* window);

    // Up, or on the way; the owner keeps it filling the window.
    bool isPresented() const;
    // The pictures are in motion.
    bool isMoving() const { return ticker_.state() == QAbstractAnimation::Running; }
    // Every slide's words have room, whole, over the dots.
    bool wordsFit() const;

signals:
    // The last slide's button: on to the sources.
    void started();
    // Gone, the fade out done.
    void dismissed();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;
    bool focusNextPrevChild(bool next) override;

private:
    void advance();
    // Whether the key is the slides' own; `act`: and does what it's for.
    bool handleKey(QKeyEvent* event, bool act);
    void syncOpen(bool animate);
    void showCurrent(bool animate);
    void refreshBackground(bool animate);
    void syncTicker();
    void relayout();
    QRect artRect() const;
    // Dot `index`'s place: the slide in view's is a longer dash.
    QRectF dotRect(int index) const;

    App::Introduction& introduction_;
    std::function<QStringList()> sourceIcons_;
    QList<Intro::Slide> slides_;
    AnimatedPresenter* presenter_;
    QPushButton* skip_;
    QPushButton* next_;

    LayerTransition<QPixmap> background_;
    QString backgroundSeed_;
    Timing::Debounce* regenerate_;

    // Where the view is along the slides: slide i is in view at i.
    QVariantAnimation glide_;
    qreal position_ = 0;

    FrameTicker ticker_;
    QElapsedTimer clock_;
    qint64 time_ = 0; // the pictures', running only while they move

    QFont titleFont_;
    QFont textFont_;
    // All of slide 0 as it rests; the others are the same, moved.
    QPointF artCenter_;
    qreal artSide_ = 0;
    QRect words_; // their width, and the room they're in
    bool wide_ = true;
    QPointF dots_; // left, middle
};

} // namespace Ui
