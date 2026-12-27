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

// A SlideDeck whose pictures are Lottie files (the introduction and a release's
// highlights): `{seed, title, text, art}`, where `art` is a local path or Qt
// resource path.
class LottieSlideDeck : public SlideDeck {
    Q_OBJECT

public:
    explicit LottieSlideDeck(QWidget* parent = nullptr);
    ~LottieSlideDeck() override;

    // The page in view stays; a picture already loaded isn't loaded again.
    void setLottieSlides(const QVariantList& slides);

private:
    // The pictures of the page in view and the ones next to it.
    void loadNear();
    void paintArt(QPainter& painter, int slide, qreal side, qint64 ms);

    QStringList files_;
    // A file that couldn't be read is a null animation: nothing's drawn.
    std::map<QString, std::unique_ptr<Lottie::Animation>> animations_;
};

} // namespace Ui
