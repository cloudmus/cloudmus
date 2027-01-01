#include "LottieSlideDeck.h"

#include <QFile>
#include <QPainter>

#include <algorithm>

#include "Animation.h"

namespace Ui {

LottieSlideDeck::LottieSlideDeck(QWidget* parent)
    : SlideDeck(parent)
{
    setArtPainter([this](QPainter& painter, int slide, qreal side, qint64 ms) { paintArt(painter, slide, side, ms); });
    connect(this, &SlideDeck::currentChanged, this, &LottieSlideDeck::loadNear);
}

LottieSlideDeck::~LottieSlideDeck() = default;

void LottieSlideDeck::setLottieSlides(const QVariantList& slides)
{
    QList<Slide> texts;
    files_.clear();
    for (const QVariant& value : slides) {
        const QVariantMap slide = value.toMap();
        texts.append({ slide.value(QStringLiteral("seed")).toString(), slide.value(QStringLiteral("title")).toString(),
            slide.value(QStringLiteral("text")).toString() });
        files_.append(slide.value(QStringLiteral("art")).toString());
    }
    setSlides(texts);
    loadNear();
}

void LottieSlideDeck::loadNear()
{
    for (int slide = std::max(0, current() - 1); slide <= std::min(current() + 1, int(files_.size()) - 1); ++slide) {
        const QString& file = files_[slide];
        if (animations_.contains(file))
            continue;
        QFile source(file);
        animations_[file]
            = std::make_unique<Lottie::Animation>(source.open(QIODevice::ReadOnly) ? source.readAll() : QByteArray());
    }
}

void LottieSlideDeck::paintArt(QPainter& painter, int slide, qreal side, qint64 ms)
{
    const auto it = animations_.find(files_[slide]);
    if (it == animations_.end() || it->second->isNull() || side < 1)
        return;
    // At the screen's own pixels, and put there one to one: fitted into a
    // rectangle a fraction off, each frame would be smoothed over again.
    const qreal ratio = painter.device()->devicePixelRatioF();
    QImage frame = it->second->frame(ms, qRound(side * ratio));
    frame.setDevicePixelRatio(ratio);
    const qreal half = frame.width() / ratio / 2;
    painter.drawImage(QPointF(-half, -half), frame);
}

} // namespace Ui
