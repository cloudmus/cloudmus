#pragma once

#include <QImage>
#include <QQuickItem>
#include <QtQml/qqmlregistration.h>

#include <memory>

#include "Animation.h"

namespace Ui {

// A slide's picture: a Lottie file, read once when `source` is set and drawn
// at `time`, as large as the item is on the screen (in device pixels) and no
// larger. Nothing is drawn for a file that isn't one the animation takes. It's
// drawn anew each time `time` changes: the view's ambient clock sets it, and
// only while the picture moves.
//
// Drawing one takes 2 ms on a phone and tens on a head unit, so it's done
// aside, one at a time, and the item shows the last one done: a slow device
// has fewer frames of the picture, while the rest glides as ever. Where they
// take too long they're also drawn smaller, and stretched by the GPU.
class LottieArt : public QQuickItem {
    Q_OBJECT
    QML_ELEMENT
    // A local path, a file: URL, or a Qt resource path (:/…).
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    // Milliseconds into its endless loop.
    Q_PROPERTY(qreal time MEMBER time_ NOTIFY timeChanged)
    // The file was taken: something is drawn.
    Q_PROPERTY(bool loaded READ loaded NOTIFY sourceChanged)

public:
    explicit LottieArt(QQuickItem* parent = nullptr);

    QString source() const { return source_; }
    void setSource(const QString& source);
    bool loaded() const { return animation_ && !animation_->isNull(); }

signals:
    void sourceChanged();
    void timeChanged();

protected:
    void geometryChange(const QRectF& now, const QRectF& before) override;
    void itemChange(ItemChange change, const ItemChangeData& data) override;
    QSGNode* updatePaintNode(QSGNode* node, UpdatePaintNodeData*) override;

private:
    // Has the picture drawn as it is to be now; while one is, once that's done.
    void draw();
    void drawn(const QImage& frame, qreal ms);

    QString source_;
    qreal time_ = 0;
    // Kept by the frame being drawn too, which may outlive this.
    std::shared_ptr<Lottie::Animation> animation_;
    bool drawing_ = false;
    bool outdated_ = false;
    // How many pixels across at most, and what the last frames took.
    int maxPixels_;
    int timed_ = 0;
    qreal fastestMs_ = 0;

    QImage frame_;
    bool frameChanged_ = false;
};

} // namespace Ui
