#include "EmojiImageProvider.h"

#include <QFont>
#include <QPainter>
#include <QUrl>
#include <algorithm>

#ifdef Q_OS_ANDROID
#include <QJniEnvironment>
#include <QJniObject>
#endif

namespace Ui {

namespace {

constexpr int kDefaultSide = 64;
constexpr int kMinSide = 16;
constexpr int kMaxSide = 256;

#ifdef Q_OS_ANDROID
QImage renderOnAndroid(const QString& emoji, int side)
{
    const QJniObject bytesObj = QJniObject::callStaticObjectMethod("app/cloudmus/mobile/EmojiRenderer", "render",
        "(Ljava/lang/String;I)[B", QJniObject::fromString(emoji).object<jstring>(), jint(side));
    QJniEnvironment env;
    if (env.checkAndClearExceptions() || !bytesObj.isValid())
        return { };
    const auto array = bytesObj.object<jbyteArray>();
    const jsize length = env->GetArrayLength(array);
    if (length <= 0)
        return { };
    QByteArray png(int(length), Qt::Uninitialized);
    env->GetByteArrayRegion(array, 0, length, reinterpret_cast<jbyte*>(png.data()));
    if (env.checkAndClearExceptions())
        return { };
    return QImage::fromData(png, "PNG");
}
#endif

QImage renderWithQt(const QString& emoji, int side)
{
    QImage image(side, side, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    painter.setRenderHint(QPainter::Antialiasing, true);
    painter.setRenderHint(QPainter::TextAntialiasing, true);
    QFont font;
    font.setPixelSize(std::max(12, qRound(side * 0.72)));
    painter.setFont(font);
    painter.setPen(Qt::white);
    painter.drawText(image.rect(), Qt::AlignCenter, emoji);
    return image;
}

} // namespace

EmojiImageProvider::EmojiImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image)
{
}

QImage EmojiImageProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize)
{
    const QString emoji = QUrl::fromPercentEncoding(id.toUtf8());
    const int rawSide
        = requestedSize.isValid() ? std::max(requestedSize.width(), requestedSize.height()) : kDefaultSide;
    const int side = std::clamp(rawSide > 0 ? rawSide : kDefaultSide, kMinSide, kMaxSide);

    QImage image;
    if (!emoji.isEmpty()) {
#ifdef Q_OS_ANDROID
        image = renderOnAndroid(emoji, side);
#endif
        if (image.isNull())
            image = renderWithQt(emoji, side);
    } else {
        image = QImage(side, side, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
    }
    if (size != nullptr)
        *size = image.size();
    return image;
}

} // namespace Ui
