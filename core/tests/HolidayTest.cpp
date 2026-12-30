#include <QSignalSpy>
#include <QTest>

#include "PowerSaver.h"
#include "Season.h"
#include "Snow.h"
#include "Snowfall.h"

namespace Tests {

using Holiday::Snow;
using Holiday::Snowfall;

namespace {
const QSizeF kSize(400, 600);
const QRectF kCover(75, 150, 250, 250);

void run(Snowfall& snow, qreal ms)
{
    for (qreal at = 0; at < ms; at += 33)
        snow.step(33);
}

Snowfall grown()
{
    Snowfall snow(1);
    snow.setScene(kSize, kCover, 100);
    snow.setMode(Snowfall::Mode::Falling);
    run(snow, Snowfall::kGrowMs + 1000);
    return snow;
}

qreal top(const Snowfall& snow)
{
    qreal highest = 1e9;
    for (const auto& column : snow.drift())
        highest = qMin(highest, column.top);
    return highest;
}
}

class HolidayTest : public QObject {
    Q_OBJECT

private slots:
    void init() { qputenv("CLOUDMUS_HOLIDAY", "1"); }
    void cleanup()
    {
        qunsetenv("CLOUDMUS_HOLIDAY");
        Power::PowerSaver::instance().setMode(Power::PowerSaver::Mode::Auto);
    }

    void lastsOverTheNewYear()
    {
        QVERIFY(!Holiday::isHoliday(QDate(2026, 12, 19)));
        QVERIFY(Holiday::isHoliday(QDate(2026, 12, 20)));
        QVERIFY(Holiday::isHoliday(QDate(2026, 12, 31)));
        QVERIFY(Holiday::isHoliday(QDate(2027, 1, 1)));
        QVERIFY(Holiday::isHoliday(QDate(2027, 1, 14)));
        QVERIFY(!Holiday::isHoliday(QDate(2027, 1, 15)));
        QVERIFY(!Holiday::isHoliday(QDate(2027, 7, 1)));
    }
    void theDriftShedsBeforeItGetsThick()
    {
        Snowfall snow = grown();
        int slides = 0;
        bool sliding = false;
        for (int at = 0; at < 600000; at += 33) {
            snow.step(33);
            // Some of it always stays, and it never gets to its full height.
            QVERIFY(snow.driftHeight() > 0.2);
            QVERIFY(snow.driftHeight() < 0.9);
            const bool now = !snow.avalanche().isEmpty();
            slides += now && !sliding;
            sliding = now;
        }
        QVERIFY2(slides >= 5 && slides <= 50, qPrintable(QString::number(slides)));
    }
    void aShedPieceLeavesTheRest()
    {
        Snowfall snow = grown();
        run(snow, 2000); // whatever was sliding is down
        const auto before = snow.drift();
        snow.shed();
        run(snow, 1500);
        const auto after = snow.drift();
        QCOMPARE(after.size(), before.size());
        int lower = 0;
        for (qsizetype i = 0; i < before.size(); ++i)
            lower += after[i].top > before[i].top + 5;
        QVERIFY(lower > before.size() / 10);
        QVERIFY(lower < before.size() * 6 / 10);
    }
    void theDriftKeepsToItsHeadroom()
    {
        Snowfall snow = grown();
        snow.setScene(kSize, kCover, 5);
        QVERIFY(top(snow) >= kCover.top() - 5);
        // The rest of it lies over the cover, and can be hit there.
        QVERIFY(snow.hitsDrift(QPointF(kCover.center().x(), kCover.top() + 10)));
    }
    void flakesLandOnTheDrift()
    {
        Snowfall snow = grown();
        const qsizetype loose = snow.powder().size();
        snow.setMode(Snowfall::Mode::Resting);
        run(snow, 5000);
        // Those that had just landed are one with it now.
        QVERIFY(snow.powder().size() < loose);
    }
    void aBeatSwaysTheSnowfallAndNotTheDrift()
    {
        Snowfall still = grown();
        Snowfall swayed = grown(); // the same seed, so the same snow
        QCOMPARE(top(swayed), top(still));
        swayed.beat(1);
        still.step(16);
        swayed.step(16);
        QVERIFY(swayed.falling().first().center.y() > still.falling().first().center.y());
        QVERIFY(qAbs(top(swayed) - top(still)) < 2);
    }
    void anAvalancheTakesItAll()
    {
        Snowfall snow = grown();
        const QPointF middle(kCover.center().x(), kCover.top() - 3);
        QVERIFY(snow.hitsDrift(middle));
        QVERIFY(!snow.hitsDrift(kCover.center()));
        snow.setMode(Snowfall::Mode::Resting);
        snow.collapse(middle.x());
        QVERIFY(!snow.isSettled());
        run(snow, 330);
        // It only goes down.
        const auto pieces = snow.avalanche();
        QVERIFY(!pieces.isEmpty());
        snow.step(33);
        const auto later = snow.avalanche();
        for (qsizetype i = 0; i < pieces.size(); ++i)
            QVERIFY(later.at(i).center.y() > pieces.at(i).center.y());
        run(snow, 6000);
        QVERIFY(snow.drift().isEmpty());
        QVERIFY(snow.avalanche().isEmpty());
        QVERIFY(!snow.hitsDrift(middle));
        QVERIFY(snow.isSettled());
    }
    void settlesOnceResting()
    {
        Snowfall snow = grown();
        QVERIFY(!snow.isSettled());
        snow.setMode(Snowfall::Mode::Resting);
        run(snow, 5000);
        QVERIFY(snow.isSettled());
        QVERIFY(snow.falling().isEmpty());
        QVERIFY(!snow.drift().isEmpty());
    }

    void runsOnlyWhileSeenAndPlaying()
    {
        Snow snow;
        QSignalSpy wants(&snow, &Snow::wantsBeatsChanged);
        snow.setScene(kSize, kCover, 100);
        snow.setAllowed(true);
        snow.setPlaying(true);
        snow.setTrack(QStringLiteral("a"));
        QVERIFY(!snow.running());
        snow.setShown(true);
        QVERIFY(snow.running());
        QVERIFY(snow.wantsBeats());
        snow.setShown(false);
        QVERIFY(!snow.running());
        QVERIFY(!snow.wantsBeats());
        QCOMPARE(wants.count(), 2);
        snow.setShown(true);
        snow.setPlaying(false);
        QVERIFY(!snow.wantsBeats());
    }
    void stopsOnceSettledAfterAPause()
    {
        Snow snow;
        snow.setScene(kSize, kCover, 100);
        snow.setAllowed(true);
        snow.setPlaying(true);
        snow.setShown(true);
        snow.setTrack(QStringLiteral("a"));
        QTest::qWait(50);
        snow.frame();
        QVERIFY(!snow.snowfall().falling().isEmpty());
        snow.setPlaying(false);
        QVERIFY(snow.running());
        // As the display would, to the last flake.
        QTRY_VERIFY((snow.frame(), !snow.running()));
        QVERIFY(snow.snowfall().falling().isEmpty());
    }
    void nothingWhenOffOrOutOfSeason()
    {
        Snow snow;
        snow.setScene(kSize, kCover, 100);
        snow.setPlaying(true);
        snow.setShown(true);
        snow.setTrack(QStringLiteral("a"));
        QVERIFY(!snow.running()); // not allowed
        qputenv("CLOUDMUS_HOLIDAY", "0");
        snow.setAllowed(true);
        QVERIFY(!snow.running());
        qputenv("CLOUDMUS_HOLIDAY", "1");
        snow.setTrack(QStringLiteral("b"));
        QVERIFY(snow.running());
    }
    void liesStillWhileSavingPower()
    {
        Snow snow;
        snow.setScene(kSize, kCover, 100);
        snow.setAllowed(true);
        snow.setPlaying(true);
        snow.setShown(true);
        snow.setTrack(QStringLiteral("a"));
        Power::PowerSaver::instance().setMode(Power::PowerSaver::Mode::On);
        QVERIFY(!snow.running());
        QVERIFY(!snow.wantsBeats());
        QVERIFY(!snow.snowfall().drift().isEmpty());
        QVERIFY(snow.snowfall().falling().isEmpty());
    }
};

QObject* makeHolidayTest() { return new HolidayTest; }

} // namespace Tests

#include "HolidayTest.moc"
