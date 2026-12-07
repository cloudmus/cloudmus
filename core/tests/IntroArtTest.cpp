#include <QImage>
#include <QPainter>
#include <QTest>

#include "Art.h"

namespace Tests {

class IntroArtTest : public QObject {
    Q_OBJECT

private slots:
    void staysWithinItsReach_data()
    {
        QTest::addColumn<Intro::Device>("device");
        QTest::newRow("phone") << Intro::Device::Phone;
        QTest::newRow("computer") << Intro::Device::Computer;
    }

    // Each slide has its picture; it moves, and never out of what a front
    // redraws for it.
    void staysWithinItsReach()
    {
        QFETCH(Intro::Device, device);
        constexpr qreal kSide = 200;
        const int reach = qCeil(kSide * Intro::kArtReach);
        Intro::ArtContext context;
        context.device = device;
        context.accent = Qt::red;
        context.sourceIcons = { QStringLiteral("a"), QStringLiteral("b") };
        context.icon = [](const QString&, const QColor& color, int pixels) {
            QImage image(pixels, pixels, QImage::Format_ARGB32_Premultiplied);
            image.fill(color.isValid() ? color : QColor(Qt::blue));
            return image;
        };
        const auto draw = [&](const QString& art, qint64 ms) {
            QImage image(400, 400, QImage::Format_ARGB32_Premultiplied);
            image.fill(Qt::transparent);
            QPainter painter(&image);
            painter.translate(200, 200);
            Intro::paintArt(painter, art, kSide, ms, context);
            return image;
        };
        for (const Intro::Slide& slide : Intro::slides(device)) {
            for (qint64 ms = 0; ms < 8000; ms += 430) {
                QImage image = draw(slide.art, ms);
                QCOMPARE(qAlpha(image.copy(200 - reach, 200 - reach, 2 * reach, 2 * reach)
                                 .scaled(1, 1, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
                                 .pixel(0, 0))
                        > 0,
                    true);
                QPainter painter(&image);
                painter.setCompositionMode(QPainter::CompositionMode_Clear);
                painter.fillRect(200 - reach, 200 - reach, 2 * reach, 2 * reach, Qt::transparent);
                painter.end();
                QImage nothing(image.size(), image.format());
                nothing.fill(Qt::transparent);
                QVERIFY2(image == nothing, qPrintable(slide.art));
            }
            QVERIFY2(draw(slide.art, 100) != draw(slide.art, 1300), qPrintable(slide.art));
        }
    }
};

QObject* makeIntroArtTest() { return new IntroArtTest; }

} // namespace Tests

#include "IntroArtTest.moc"
