#include "CoverImageProvider.h"

#include <QUrl>

#include "CoverPicture.h"
#include "MeshAura.h"

namespace Ui {

namespace {

constexpr int kDefaultSide = 256;

} // namespace

CoverImageProvider::CoverImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image, QQuickImageProvider::ForceAsynchronousImageLoading)
{
}

QImage CoverImageProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize)
{
    if (id.size() < 2)
        return { };
    const QChar kind = id.at(0);
    const QString value = QUrl::fromPercentEncoding(id.mid(1).toUtf8());
    const int side = requestedSize.width() > 0 ? requestedSize.width() : kDefaultSide;
    // What's blurred is drawn no larger than this: it looks the same, sooner.
    const qreal blurScale = qMin(1.0, 480.0 / side);

    QImage source;
    if (kind == QLatin1Char('s'))
        source = Covers::meshAuraImage(value, QSize(side, side), &Covers::gaussianBlur, blurScale);
    else
        source = Covers::readScaled(QUrl(value).toLocalFile(), side);
    if (source.isNull())
        return { };

    const QImage cover = kind == QLatin1Char('c') ? Covers::cropCover(source, QSize(side, side))
        : Covers::fitCover(source, QSize(side, side), &Covers::gaussianBlur, blurScale);
    if (size)
        *size = cover.size();
    return cover;
}

} // namespace Ui
