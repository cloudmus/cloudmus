#pragma once

#include <QStringList>
#include <QVariantList>

#include <map>
#include <memory>

#include "SlideDeck.h"

namespace Lottie {
class Animation;
}

namespace Ui {

// A SlideDeck of a release's highlights, as the view models give them
// (ViewModel::UpdateScreen::slides, ViewModel::HighlightsScreen::slides):
// `{id, seed, title, text, art}`, the picture a local Lottie file.
class ReleaseSlideDeck : public SlideDeck {
    Q_OBJECT

public:
    explicit ReleaseSlideDeck(QWidget* parent = nullptr);
    ~ReleaseSlideDeck() override;

    // The page in view stays; a picture already loaded isn't loaded again.
    void setReleaseSlides(const QVariantList& slides);

private:
    // The pictures of the page in view and the ones next to it.
    void loadNear();
    void paintArt(QPainter& painter, int slide, qreal side, qint64 ms);

    QStringList files_;
    // A file that couldn't be read is a null animation: nothing's drawn.
    std::map<QString, std::unique_ptr<Lottie::Animation>> animations_;
};

} // namespace Ui
