#include <QFile>
#include <QImage>
#include <QSet>
#include <QTest>

#include "Animation.h"
#include "Slides.h"

namespace Tests {

class IntroSlidesTest : public QObject {
    Q_OBJECT

private slots:
    // The same story on both, each with a background of its own; only the
    // words and device-specific pictures differ.
    void sameOnBothDevices()
    {
        const QList<Intro::Slide> phone = Intro::slides(Intro::Device::Phone);
        const QList<Intro::Slide> computer = Intro::slides(Intro::Device::Computer);
        QCOMPARE(phone.size(), 5);
        QCOMPARE(computer.size(), phone.size());
        QSet<QString> seeds;
        for (int i = 0; i < phone.size(); ++i) {
            QVERIFY(phone[i].art.startsWith(QLatin1String(":/intro/")));
            QVERIFY(phone[i].art.endsWith(QLatin1String(".json")));
            QVERIFY(computer[i].art.startsWith(QLatin1String(":/intro/")));
            QVERIFY(computer[i].art.endsWith(QLatin1String(".json")));
            QCOMPARE(computer[i].seed, phone[i].seed);
            QCOMPARE(computer[i].title, phone[i].title);
            QVERIFY(!computer[i].text.isEmpty());
            seeds.insert(phone[i].seed);
        }
        QCOMPARE(phone[0].art, computer[0].art);
        QCOMPARE(phone[1].art, computer[1].art);
        QCOMPARE(phone[2].art, computer[2].art);
        QVERIFY(phone[3].art != computer[3].art);
        QVERIFY(phone[4].art != computer[4].art);
        QCOMPARE(seeds.size(), phone.size());
        QVERIFY(phone[1].text.contains(QStringLiteral("phone")));
        QVERIFY(computer[1].text.contains(QStringLiteral("computer")));
    }

    void artLoadsAndMoves_data()
    {
        QTest::addColumn<Intro::Device>("device");
        QTest::newRow("phone") << Intro::Device::Phone;
        QTest::newRow("computer") << Intro::Device::Computer;
    }

    void artLoadsAndMoves()
    {
        QFETCH(Intro::Device, device);
        constexpr int kSide = 180;
        QImage blank(kSide, kSide, QImage::Format_ARGB32_Premultiplied);
        blank.fill(Qt::transparent);

        for (const Intro::Slide& slide : Intro::slides(device)) {
            QFile file(slide.art);
            QVERIFY2(file.open(QIODevice::ReadOnly), qPrintable(slide.art));
            Lottie::Animation anim(file.read(Lottie::Animation::kMaxBytes + 1));
            QVERIFY2(!anim.isNull(), qPrintable(slide.art));
            const QImage first = anim.frame(0, kSide);
            QVERIFY2(!first.isNull() && first != blank, qPrintable(slide.art));

            const qint64 duration = anim.durationMs();
            QVERIFY(duration > 0);
            bool moved = false;
            for (int step = 1; step <= 6; ++step) {
                if (anim.frame(duration * step / 7, kSide) != first) {
                    moved = true;
                    break;
                }
            }
            QVERIFY2(moved, qPrintable(slide.art));
        }
    }
};

QObject* makeIntroSlidesTest() { return new IntroSlidesTest; }

} // namespace Tests

#include "IntroSlidesTest.moc"
