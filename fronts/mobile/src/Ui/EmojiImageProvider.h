#pragma once

#include <QQuickImageProvider>

namespace Ui {

// `image://emoji/<percent-encoded emoji>`: renders a color emoji glyph as a
// square transparent image. On Android this delegates to Android's Canvas via
// EmojiRenderer.java so COLRv1 NotoColorEmoji renders on Android 13+ (where
// Qt 6.7's FreeType renderer draws nothing). Views load asynchronously off
// the UI thread.
class EmojiImageProvider : public QQuickImageProvider {
public:
    EmojiImageProvider();

    QImage requestImage(const QString& id, QSize* size, const QSize& requestedSize) override;
};

} // namespace Ui
