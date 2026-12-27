#include "LottieArt.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QPointer>
#include <QQuickWindow>
#include <QSGImageNode>
#include <QSGTexture>
#include <QThreadPool>
#include <QUrl>
#include <QtMath>

#include <limits>

namespace Ui {

namespace {

// Longer than this and a frame of the picture hardly fits into one of the
// screen's at 60 a second.
constexpr qreal kSlowMs = 12;
// Judged by the fastest of a few: a busy moment isn't a slow device.
constexpr int kTimedFrames = 4;
// Smaller than this it would be seen to be stretched.
constexpr int kMinPixels = 320;

} // namespace

LottieArt::LottieArt(QQuickItem* parent)
    : QQuickItem(parent)
    , maxPixels_(std::numeric_limits<int>::max())
{
    setFlag(ItemHasContents);
    connect(this, &LottieArt::timeChanged, this, &LottieArt::draw);
}

void LottieArt::setSource(const QString& source)
{
    if (source == source_)
        return;
    source_ = source;
    const QUrl url(source);
    QFile file(url.isLocalFile() ? url.toLocalFile() : source);
    // One byte more than the animation takes, for it to turn a larger file down.
    animation_ = file.open(QIODevice::ReadOnly)
        ? std::make_shared<Lottie::Animation>(file.read(Lottie::Animation::kMaxBytes + 1))
        : nullptr;
    drawn({ }, 0);
    emit sourceChanged();
    draw();
}

void LottieArt::draw()
{
    const qreal side = qMin(width(), height());
    if (!loaded() || !window() || side <= 0)
        return;
    if (drawing_) {
        outdated_ = true;
        return;
    }
    drawing_ = true;
    outdated_ = false;
    const int pixels = qMin(qCeil(side * window()->effectiveDevicePixelRatio()), maxPixels_);
    QThreadPool::globalInstance()->start(
        [self = QPointer(this), animation = animation_, time = qint64(time_), pixels]() {
            QElapsedTimer clock;
            clock.start();
            // As the GPU takes it, or the render thread would convert it.
            const QImage frame = animation->frame(time, pixels).convertToFormat(QImage::Format_RGBA8888_Premultiplied);
            const qreal ms = qreal(clock.nsecsElapsed()) / 1e6;
            // To the application: this may be gone by now.
            QMetaObject::invokeMethod(QCoreApplication::instance(), [self, animation, frame, ms]() {
                if (!self)
                    return;
                self->drawing_ = false;
                // Of a source set since then, it's not shown.
                if (animation == self->animation_)
                    self->drawn(frame, ms);
                if (self->outdated_ || animation != self->animation_)
                    self->draw();
            });
        });
}

void LottieArt::drawn(const QImage& frame, qreal ms)
{
    frame_ = frame;
    frameChanged_ = true;
    update();
    if (frame.isNull())
        return;
    fastestMs_ = timed_ == 0 ? ms : qMin(fastestMs_, ms);
    if (++timed_ < kTimedFrames)
        return;
    timed_ = 0;
    // What it takes goes with the area.
    if (fastestMs_ > kSlowMs)
        maxPixels_ = qMax(kMinPixels, qFloor(frame.width() * qSqrt(kSlowMs * 0.8 / fastestMs_)));
}

void LottieArt::geometryChange(const QRectF& now, const QRectF& before)
{
    QQuickItem::geometryChange(now, before);
    if (now.size() != before.size()) {
        update();
        draw();
    }
}

void LottieArt::itemChange(ItemChange change, const ItemChangeData& data)
{
    QQuickItem::itemChange(change, data);
    if (change == ItemSceneChange || change == ItemDevicePixelRatioHasChanged)
        draw();
}

QSGNode* LottieArt::updatePaintNode(QSGNode* node, UpdatePaintNodeData*)
{
    if (frame_.isNull()) {
        delete node;
        return nullptr;
    }
    auto* image = static_cast<QSGImageNode*>(node);
    if (!image) {
        image = window()->createImageNode();
        image->setOwnsTexture(true);
        image->setFiltering(QSGTexture::Linear);
        frameChanged_ = true;
    }
    if (frameChanged_) {
        frameChanged_ = false;
        image->setTexture(window()->createTextureFromImage(frame_, QQuickWindow::TextureHasAlphaChannel));
    }
    const qreal side = qMin(width(), height());
    image->setRect((width() - side) / 2, (height() - side) / 2, side, side);
    return image;
}

} // namespace Ui
