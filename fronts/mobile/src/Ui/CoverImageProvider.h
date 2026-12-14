#pragma once

#include <QQuickImageProvider>

namespace Ui {

// `image://cover/f<percent-encoded file URL>`, or `.../s<percent-encoded
// seed>` for generated art: a square cover (one of another shape fitted into it
// whole, as Covers::fitCover() does). Its corners are the item's to cut
// (Cover.qml): rounded here, they'd stretch with the picture, and the cache
// would hand them to whoever asked for another radius.
class CoverImageProvider : public QQuickImageProvider {
public:
    CoverImageProvider();

    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;
};

} // namespace Ui
