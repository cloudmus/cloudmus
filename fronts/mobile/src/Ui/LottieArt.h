#pragma once

#include <QQuickPaintedItem>
#include <QtQml/qqmlregistration.h>

#include "Animation.h"

namespace Ui {

// A release slide's picture: a Lottie file, read once when `source` is set
// and drawn at `time`, as large as the item is on the screen (in device
// pixels) and no larger. Nothing is drawn for a file that isn't one the
// animation takes. It's drawn anew, and handed to the GPU, each time `time`
// changes: the view's ambient clock sets it, and only while the picture moves.
class LottieArt : public QQuickPaintedItem {
    Q_OBJECT
    QML_ELEMENT
    // A local path, or a file: URL.
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    // Milliseconds into its endless loop.
    Q_PROPERTY(qreal time MEMBER time_ NOTIFY timeChanged)
    // The file was taken: something is drawn.
    Q_PROPERTY(bool loaded READ loaded NOTIFY sourceChanged)

public:
    explicit LottieArt(QQuickItem* parent = nullptr);

    QString source() const { return source_; }
    void setSource(const QString& source);
    bool loaded() const { return !animation_.isNull(); }
    void paint(QPainter* painter) override;

signals:
    void sourceChanged();
    void timeChanged();

private:
    QString source_;
    qreal time_ = 0;
    // Set on the GUI thread, drawn from paint(): the scene graph's sync
    // holds the GUI thread meanwhile.
    Lottie::Animation animation_;
};

} // namespace Ui
