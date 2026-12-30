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
        QCOMPARE(snow.driftHeight(), 1.0);
        const qreal highest = top(snow);
        QVERIFY(highest < kCover.top());
        QVERIFY(highest >= kCover.top() - kCover.width() * Snowfall::kDriftShare);
        run(snow, 60000);
        QCOMPARE(top(snow), highest);
    }
    void theDriftKeepsToItsHeadroom()
    {
        Snowfall snow = grown();
        snow.setScene(kSize, kCover, 5);
        QVERIFY(top(snow) >= kCover.top() - 5);
    }
    void beatsTossIt()
    {
        Snowfall snow = grown();
        const qreal lying = top(snow);
        const auto tossedBy = [&](float strength) {
            snow.kick(strength);
            snow.step(33);
            const bool tossed = top(snow) < lying;
            run(snow, 1000);
            return tossed && top(snow) == lying;
        };
        // One only guessed at never does.
        QVERIFY(!tossedBy(Snowfall::kHeardBeat - 0.1f));
        QVERIFY(tossedBy(Snowfall::kHeardBeat));
        // Then only strong ones, until it has lain for a while.
        QVERIFY(!tossedBy(Snowfall::kHeardBeat));
        QVERIFY(tossedBy(Snowfall::kStrongBeat));
        run(snow, Snowfall::kHopRestMs);
        QVERIFY(tossedBy(Snowfall::kHeardBeat));
    }
    void anAvalancheTakesItAll()
    {
        Snowfall snow = grown();
        const QPointF middle(kCover.center().x(), kCover.top() - 3);
        QVERIFY(snow.hitsDrift(middle));
        QVERIFY(!snow.hitsDrift(kCover.center()));
        snow.collapse();
        QVERIFY(snow.drift().isEmpty());
        QVERIFY(!snow.hitsDrift(middle));
        QVERIFY(!snow.avalanche().isEmpty());
        run(snow, 3000);
        QVERIFY(snow.avalanche().isEmpty());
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
