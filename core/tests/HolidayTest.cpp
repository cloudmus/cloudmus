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
    void theDriftGrowsToItsLimit()
    {
        Snowfall snow = grown();
        QVERIFY(snow.driftHeight() > 0.75);
        run(snow, 600000);
        // With what has just landed on top.
        QVERIFY(top(snow) >= kCover.top() - kCover.width() * Snowfall::kDriftShare - 8);
        QVERIFY(top(snow) < kCover.top() - 20);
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
        QVERIFY(!snow.isRunning());
        snow.setShown(true);
        QVERIFY(snow.isRunning());
        QVERIFY(snow.wantsBeats());
        snow.setShown(false);
        QVERIFY(!snow.isRunning());
        QVERIFY(!snow.wantsBeats());
        QCOMPARE(wants.count(), 2);
        snow.setShown(true);
        snow.setPlaying(false);
        QVERIFY(!snow.wantsBeats());
    }
    void nothingWhenOffOrOutOfSeason()
    {
        Snow snow;
        snow.setScene(kSize, kCover, 100);
        snow.setPlaying(true);
        snow.setShown(true);
        snow.setTrack(QStringLiteral("a"));
        QVERIFY(!snow.isRunning()); // not allowed
        qputenv("CLOUDMUS_HOLIDAY", "0");
        snow.setAllowed(true);
        QVERIFY(!snow.isRunning());
        qputenv("CLOUDMUS_HOLIDAY", "1");
        snow.setTrack(QStringLiteral("b"));
        QVERIFY(snow.isRunning());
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
        QVERIFY(!snow.isRunning());
        QVERIFY(!snow.wantsBeats());
        QVERIFY(!snow.snowfall().drift().isEmpty());
        QVERIFY(snow.snowfall().falling().isEmpty());
    }
};

QObject* makeHolidayTest() { return new HolidayTest; }

} // namespace Tests

#include "HolidayTest.moc"
