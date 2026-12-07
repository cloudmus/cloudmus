#include "IntroArt.h"

#include <QPainter>
#include <QSvgRenderer>
#include <QUrl>

#include "Art.h"

namespace Ui {

namespace {

// A QML URL as QFile takes it.
QString filePath(const QString& url)
{
    if (url.startsWith(QLatin1String("qrc:")))
        return url.mid(3);
    const QUrl parsed(url);
    return parsed.isLocalFile() ? parsed.toLocalFile() : url;
}

} // namespace

IntroArt::IntroArt(QQuickItem* parent)
    : QQuickPaintedItem(parent)
{
    setAntialiasing(true);
    connect(this, &IntroArt::changed, this, [this]() { update(); });
}

qreal IntroArt::reach() const { return Intro::kArtReach; }

void IntroArt::paint(QPainter* painter)
{
    Intro::ArtContext context;
    context.device = Intro::Device::Phone;
    context.accent = accent_;
    for (const QString& url : sourceIcons_)
        context.sourceIcons.append(url.isEmpty() ? QStringLiteral("music_note") : url);
    // The painter is scaled to the screen's density, which its device doesn't tell.
    const qreal density = painter->transform().m11();
    context.icon = [this, density](const QString& name, const QColor& color, int pixels) {
        return icon(name, color, qCeil(pixels * density));
    };
    painter->translate(width() / 2, height() / 2);
    Intro::paintArt(*painter, art_, side_, qint64(time_), context);
}

QImage IntroArt::icon(const QString& name, const QColor& color, int pixels)
{
    QImage& image = icons_[QStringLiteral("%1|%2|%3").arg(name, color.name(QColor::HexArgb)).arg(pixels)];
    if (!image.isNull())
        return image;
    image = QImage(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
    image.fill(Qt::transparent);
    QPainter painter(&image);
    QSvgRenderer svg(
        name.contains(QLatin1Char('/')) ? filePath(name) : QStringLiteral(":/icons/%1.svg").arg(name));
    svg.render(&painter, QRectF(image.rect()));
    if (color.isValid()) {
        painter.setCompositionMode(QPainter::CompositionMode_SourceIn);
        painter.fillRect(image.rect(), color);
    }
    return image;
}

} // namespace Ui
