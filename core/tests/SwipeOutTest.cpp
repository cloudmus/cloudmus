#include "SwipeOut.h"

#include <QTest>

namespace Tests {

class SwipeOutTest : public QObject {
    Q_OBJECT

private slots:
    void leavesPastItsShareOfTheWidthEitherWay()
    {
        const double edge = 900 * Swipe::kWidthShare;
        QVERIFY(Swipe::leaves(edge + 1, 900, 0));
        QVERIFY(Swipe::leaves(-edge - 1, 900, 0));
        QVERIFY(!Swipe::leaves(edge - 1, 900, 0));
        QVERIFY(!Swipe::leaves(0, 900, 0));
    }
    void leavesThrownTheWayItWent()
    {
        const double fast = Swipe::kThrowVelocity + 1;
        QVERIFY(Swipe::leaves(20, 900, fast));
        QVERIFY(Swipe::leaves(-20, 900, -fast));
        // Thrown back.
        QVERIFY(!Swipe::leaves(20, 900, -fast));
        QVERIFY(!Swipe::leaves(20, 900, Swipe::kThrowVelocity - 1));
    }
    void aThrowIsFasterOnADenserScreen()
    {
        QVERIFY(!Swipe::leaves(20, 900, Swipe::kThrowVelocity + 1, 2));
        QVERIFY(Swipe::leaves(20, 900, Swipe::kThrowVelocity * 2 + 1, 2));
    }
};

QObject* makeSwipeOutTest() { return new SwipeOutTest; }

} // namespace Tests

#include "SwipeOutTest.moc"
