#include "LoaderStyle.h"

#include <QTest>

namespace Tests {

class LoaderStyleTest : public QObject {
    Q_OBJECT

private slots:
    void spinAngleWrapsEveryPeriod()
    {
        QCOMPARE(Loader::spinAngleDeg(0), 0.0);
        QCOMPARE(Loader::spinAngleDeg(Loader::kSpinPeriodMs / 4), 90.0);
        QCOMPARE(Loader::spinAngleDeg(Loader::kSpinPeriodMs * 3), 0.0);
        QVERIFY(Loader::spinAngleDeg(Loader::kSpinPeriodMs * 3.5) < 360.0);
    }
    void easingConvergesWithoutOvershootAtAnyFrameRate()
    {
        // The same time at 60 and at 144 FPS lands in the same place.
        double a = 0, b = 0;
        for (int i = 0; i < 60; ++i)
            a = Loader::easeProgress(a, 1, 1000.0 / 60);
        for (int i = 0; i < 144; ++i)
            b = Loader::easeProgress(b, 1, 1000.0 / 144);
        QVERIFY(qAbs(a - b) < 1e-6);
        QVERIFY(a <= 1.0);
        QVERIFY(Loader::easeProgress(0.5, 0.5, 16) == 0.5);
    }
    void lineWidthHasAFloor()
    {
        QCOMPARE(Loader::lineWidthFor(10), Loader::kLineWidthMinPx);
        QVERIFY(Loader::lineWidthFor(100) > Loader::kLineWidthMinPx);
    }
};

QObject* makeLoaderStyleTest() { return new LoaderStyleTest; }

} // namespace Tests

#include "LoaderStyleTest.moc"
