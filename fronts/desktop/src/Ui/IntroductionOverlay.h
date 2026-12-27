#pragma once

#include <QStringList>
#include <QWidget>

#include <functional>

#include "Slides.h"

class QPushButton;

namespace App {
class Introduction;
}

namespace Ui {

class AnimatedPresenter;
class SlideDeck;

// The introduction (App::Introduction): its slides over the whole window, as
// on the mobile front. The deck of slides (SlideDeck) with the introduction's
// own pictures (Intro::paintArt()), and its two buttons over it.
class IntroductionOverlay : public QWidget {
    Q_OBJECT

public:
    // `sourceIcons`: the sources' icon files, as they are now.
    IntroductionOverlay(App::Introduction& introduction, std::function<QStringList()> sourceIcons, QWidget* window);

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
    std::function<QStringList()> sourceIcons_;
    QList<Intro::Slide> slides_;
    AnimatedPresenter* presenter_;
    SlideDeck* deck_;
    QPushButton* skip_;
    QPushButton* next_;
};

} // namespace Ui
