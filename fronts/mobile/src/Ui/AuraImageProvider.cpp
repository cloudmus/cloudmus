#include "AuraImageProvider.h"

#include <QColor>
#include <QPainter>
#include <QStringList>
#include <QUrl>

#include "MeshAura.h"

namespace Ui {

namespace {
constexpr int kDefaultSide = 512;
}

AuraImageProvider::AuraImageProvider()
    : QQuickImageProvider(QQuickImageProvider::Image, QQuickImageProvider::ForceAsynchronousImageLoading)
{
}

QImage AuraImageProvider::requestImage(const QString& id, QSize* size, const QSize& requestedSize)
{
    const QSize target(requestedSize.width() > 0 ? requestedSize.width() : kDefaultSide,
        requestedSize.height() > 0 ? requestedSize.height() : kDefaultSide);
    const qreal scale = Covers::meshAuraRenderScale(target);
    const QStringList parts = id.startsWith(QLatin1Char('h')) ? id.mid(1).split(QLatin1Char('/')) : QStringList();
    const bool hero = parts.size() == 3;
    const QString seed = QUrl::fromPercentEncoding((hero ? parts[2] : id.mid(1)).toUtf8());

    QImage image = Covers::meshAuraImage(seed, target, &Covers::gaussianBlur, scale);
    if (hero) {
        QPainter painter(&image);
        const qreal radius = parts[1].toDouble();
        if (radius > 0) {
            const QColor color(QLatin1Char('#') + parts[0]);
            painter.drawImage(
                0, 0, Covers::meshAuraEdgeFade(target, color, &Covers::gaussianBlur, radius, scale));
        }
        Covers::paintMeshAuraVignette(painter, image.rect());
    }
    if (size)
        *size = image.size();
    return image;
}

} // namespace Ui
