#pragma once

#include <QElapsedTimer>
#include <QFont>
#include <QList>
#include <QPixmap>
#include <QPointer>
#include <QRect>
#include <QSize>
#include <QString>
#include <QVariantAnimation>
#include <QWidget>

#include <functional>

#include "FrameClock.h"
#include "Transition.h"

class QKeyEvent;
class QPainter;
class QPushButton;

namespace Timing {
class Debounce;
}

namespace Ui {

// Slides of words and pictures, one after another, as the introduction shows
// them (IntroductionOverlay) and a release's highlights do (UpdateDialog,
// WhatsNewDialog): a generated background whose colors flow from slide to
// slide, the picture beside the words (above them in a narrow place), the
// slides gliding by, dots below. All but the buttons is painted, and placed
// by hand.
//
// A page after the slides may be a widget of the owner's (the release notes).
// The deck doesn't assume it fills a window: it lives in a dialog too, and
// holds no more than its own size. Its owner gives the pictures, as a function
// that draws one around the painter's origin; they move only while the deck
// is on screen, in the window in front, on a slide.
class SlideDeck : public QWidget {
    Q_OBJECT

public:
    struct Slide {
        // The background's seed: each slide's own, for the colors to change.
        QString seed;
        QString title;
        QString text;
    };
    // Draws the picture of slide `slide` around the painter's origin, about
    // `side` across, `ms` into its endless motion.
    using ArtPainter = std::function<void(QPainter& painter, int slide, qreal side, qint64 ms)>;

    explicit SlideDeck(QWidget* parent = nullptr);

    // Below this the words would no longer fit, or read. Painted, the deck has
    // no layout to tell its owner that.
    static QSize minimumDeckSize();

    void setArtPainter(ArtPainter painter);
    // The page in view stays, as far as there is one.
    void setSlides(QList<Slide> slides);
    // The page after the slides; the deck moves it, shows it when it's in
    // view and doesn't own it. Null: none.
    void setLastPage(QWidget* page);
    // What lies around the words: at least `top` from the top, and room for
    // the owner's own controls below `bottom` from the bottom edge. By
    // default the deck's own margin and, with its own buttons, the room they
    // need.
    void setInsets(int top, int bottom);
    // Between the deck's edge and everything in it.
    void setMargin(int margin);
    void setCornerRadius(int radius);
    // Back and Next of the deck's own, in the row of the dots.
    void setNavigationButtons(bool show);
    // Left and Right of `widget` (a button of the owner's) go through the
    // pages.
    void watchKeys(QWidget* widget);

    const QList<Slide>& slides() const { return slides_; }
    int pageCount() const;
    int slideCount() const { return slides_.size(); }
    int current() const { return current_; }
    bool onLast() const { return current_ == pageCount() - 1; }
    void goTo(int page, bool animate = true);
    void next() { goTo(current_ + 1); }
    void previous() { goTo(current_ - 1); }
    // Whether the key is the deck's own (Left, Right); `act`: and does what
    // it's for.
    bool handleKey(QKeyEvent* event, bool act);

    // Ready to be shown: the background made, at this size.
    void prepare();
    // The pictures are in motion.
    bool isMoving() const { return ticker_.isRunning(); }
    // Every slide's words have room, whole.
    bool wordsFit() const { return wordsFit_; }
    // The words are to the right of the picture, in a column.
    bool isWide() const { return wide_; }
    // Where that column is, or the room under the picture, in the deck's
    // coordinates: for the owner to put a button under it.
    QRect column() const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;

signals:
    // The page in view is another.
    void currentChanged();
    // The last page is in view now: reached by going on, or the last one
    // there is.
    void lastPageReached();

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void hideEvent(QHideEvent* event) override;
    void mousePressEvent(QMouseEvent* event) override;
    void mouseReleaseEvent(QMouseEvent* event) override;
    void mouseDoubleClickEvent(QMouseEvent* event) override;
    void wheelEvent(QWheelEvent* event) override;
    void changeEvent(QEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void showCurrent(bool animate);
    void refreshBackground(bool animate);
    void syncTicker();
    void syncButtons();
    void relayout();
    // Everything placed for the words in a column (`wide`) or under the
    // picture; whether they have the room.
    void arrange(bool wide);
    void placePage();
    int wordsNeed(int width) const;
    QRect artRect() const;
    // Dot `index`'s place: the page in view's is a longer dash.
    QRectF dotRect(int index) const;
    void notifyLast();

    QList<Slide> slides_;
    ArtPainter artPainter_;
    QPointer<QWidget> lastPage_;
    QPushButton* back_ = nullptr;
    QPushButton* next_ = nullptr;
    int current_ = 0;
    bool lastNotified_ = false;

    LayerTransition<QPixmap> background_;
    QString backgroundSeed_;
    Timing::Debounce* regenerate_;

    // Where the view is along the pages: page i is in view at i.
    QVariantAnimation glide_;
    qreal position_ = 0;

    AmbientTicker ticker_;
    QElapsedTimer clock_;
    qint64 time_ = 0; // the pictures', running only while they move
    QPointer<QWidget> watchedWindow_;

    int margin_;
    int cornerRadius_ = 0;
    int topInset_ = -1;
    int bottomInset_ = -1;

    QFont titleFont_;
    QFont textFont_;
    // All of slide 0 as it rests; the others are the same, moved.
    QPointF artCenter_;
    qreal artSide_ = 0;
    QRect words_; // their width, and the room they're in
    QRect page_; // the last page's
    qreal zoom_ = 1;
    int columnX_ = 0;
    int columnWidth_ = 0;
    bool wide_ = true;
    bool wordsFit_ = true;
    QPointF dots_; // left, middle
};

} // namespace Ui
