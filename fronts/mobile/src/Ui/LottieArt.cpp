#include "LottieArt.h"

#include <QFile>
#include <QPainter>
#include <QUrl>
#include <QtMath>

namespace Ui {

LottieArt::LottieArt(QQuickItem* parent)
    : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    connect(this, &LottieArt::timeChanged, this, [this]() { update(); });
}

void LottieArt::setSource(const QString& source)
{
    if (source == source_)
        return;
    source_ = source;
    const QUrl url(source);
    QFile file(url.isLocalFile() ? url.toLocalFile() : source);
    // One byte more than the animation takes, for it to turn a larger file down.
    animation_ = file.open(QIODevice::ReadOnly) ? Lottie::Animation(file.read(Lottie::Animation::kMaxBytes + 1))
                                                : Lottie::Animation();
    emit sourceChanged();
    update();
}

void LottieArt::paint(QPainter* painter)
{
    if (animation_.isNull())
        return;
    const qreal side = qMin(width(), height());
    // The painter is scaled to the screen's density, which its device doesn't tell.
    const int pixels = qCeil(side * painter->transform().m11());
    if (pixels < 1)
        return;
    painter->setRenderHint(QPainter::SmoothPixmapTransform);
    painter->drawImage(
        QRectF((width() - side) / 2, (height() - side) / 2, side, side), animation_.frame(qint64(time_), pixels));
}

} // namespace Ui
