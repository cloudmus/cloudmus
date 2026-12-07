#include <QSet>
#include <QTest>

#include "Slides.h"

namespace Tests {

class IntroSlidesTest : public QObject {
    Q_OBJECT

private slots:
    // The same story on both, each with a background of its own; only the
    // words about the device differ.
    void sameOnBothDevices()
    {
        const QList<Intro::Slide> phone = Intro::slides(Intro::Device::Phone);
        const QList<Intro::Slide> computer = Intro::slides(Intro::Device::Computer);
        QCOMPARE(phone.size(), 5);
        QCOMPARE(computer.size(), phone.size());
        QSet<QString> seeds;
        for (int i = 0; i < phone.size(); ++i) {
            QCOMPARE(computer[i].art, phone[i].art);
            QCOMPARE(computer[i].seed, phone[i].seed);
            QCOMPARE(computer[i].title, phone[i].title);
            QVERIFY(!computer[i].text.isEmpty());
            seeds.insert(phone[i].seed);
        }
        QCOMPARE(seeds.size(), phone.size());
        QVERIFY(phone[1].text.contains(QStringLiteral("phone")));
        QVERIFY(computer[1].text.contains(QStringLiteral("computer")));
    }
};

QObject* makeIntroSlidesTest() { return new IntroSlidesTest; }

} // namespace Tests

#include "IntroSlidesTest.moc"
