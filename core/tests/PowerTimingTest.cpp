#include "AmbientClock.h"
#include "PlaybackSampler.h"
#include "PowerSaver.h"

#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>

namespace Tests {

class PowerTimingTest : public QObject {
    Q_OBJECT

private slots:
    void sharedClockLifecycle()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const auto fps = saver.fps();
        const auto restore = qScopeGuard([&] {
            saver.setMode(mode);
            saver.setFps(fps);
        });
        Power::AmbientClock clock;
        saver.setMode(Power::PowerSaver::Mode::Off);
        clock.acquire();
        QVERIFY(!clock.isRunning());
        saver.setMode(Power::PowerSaver::Mode::On);
        QVERIFY(clock.isRunning());
        const double before = clock.nowMs();
        QSignalSpy ticks(&clock, &Power::AmbientClock::tick);
        saver.setFps(50);
        QTRY_VERIFY(!ticks.isEmpty());
        QVERIFY(ticks.first().first().toDouble() >= before);
        clock.acquire();
        clock.release();
        QVERIFY(clock.isRunning());
        clock.release();
        QVERIFY(!clock.isRunning());
    }

    void playbackSamplingAndImmediateActions()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const auto restore = qScopeGuard([&] { saver.setMode(mode); });
        saver.setMode(Power::PowerSaver::Mode::On);
        Power::PlaybackSampler sample;
        QSignalSpy reports(&sample, &Power::PlaybackSampler::positionReady);
        sample.setPosition(100, 5000);
        sample.setPosition(200, 5000);
        sample.setBuffered(1000);
        sample.setDuration(6000);
        QVERIFY(reports.isEmpty());
        sample.frame();
        QCOMPARE(reports.count(), 1);
        QCOMPARE(sample.positionMs(), 200);
        QCOMPARE(sample.bufferedMs(), 1000);
        QCOMPARE(sample.durationMs(), 6000);
        sample.seek(2000);
        QCOMPARE(sample.positionMs(), 2000);
        sample.resetTrack(10000);
        QCOMPARE(sample.positionMs(), 0);
        QCOMPARE(sample.bufferedMs(), -1);
        sample.setPosition(500, 10000);
        sample.setPlaying(true);
        QCOMPARE(sample.positionMs(), 500);
        sample.setPlaying(false);
        QCOMPARE(reports.count(), 5);
        saver.setMode(Power::PowerSaver::Mode::Off);
        reports.clear();
        sample.setPosition(600, 10000);
        sample.setBuffered(3000);
        QCOMPARE(reports.count(), 2);
    }

    void mobileExtrapolation()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const auto restore = qScopeGuard([&] { saver.setMode(mode); });
        saver.setMode(Power::PowerSaver::Mode::Off);
        Power::PlaybackSampler sample;
        sample.setExtrapolating(true);
        sample.setPosition(100, 500);
        sample.setPlaying(true);
        QTest::qWait(30);
        sample.frame();
        QVERIFY(sample.positionMs() >= 120);
        sample.seek(490);
        QTest::qWait(30);
        sample.frame();
        QCOMPARE(sample.positionMs(), 500);
        sample.setPlaying(false);
        const auto paused = sample.positionMs();
        QTest::qWait(20);
        sample.frame();
        QCOMPARE(sample.positionMs(), paused);
    }

    // What isn't a position (the mode, the duration, the buffer) leaves the
    // estimate where it got to.
    void estimateNeverJumpsBack()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const auto restore = qScopeGuard([&] { saver.setMode(mode); });
        saver.setMode(Power::PowerSaver::Mode::Off);
        Power::PlaybackSampler sample;
        sample.setExtrapolating(true);
        sample.reset(100, 60000, -1, true);
        qint64 last = 0;
        const auto advanced = [&](auto change) {
            QTest::qWait(20);
            sample.frame();
            last = sample.positionMs();
            change();
            return last > 100 && sample.positionMs() >= last;
        };
        QVERIFY(advanced([&] { sample.setBuffered(5000); }));
        QVERIFY(advanced([&] { sample.setDuration(50000); }));
        QVERIFY(advanced([&] { saver.setMode(Power::PowerSaver::Mode::On); }));
        QVERIFY(advanced([&] { saver.setMode(Power::PowerSaver::Mode::Off); }));
        QVERIFY(advanced([&] { sample.setPlaying(false); }));
    }

    void resetShowsNothingInBetween()
    {
        Power::PlaybackSampler sample;
        QSignalSpy reports(&sample, &Power::PlaybackSampler::positionReady);
        sample.reset(3000, 9000, 4000, true);
        QCOMPARE(reports.count(), 1);
        QCOMPARE(sample.positionMs(), 3000);
        QCOMPARE(sample.durationMs(), 9000);
        QCOMPARE(sample.bufferedMs(), 4000);
    }

    void disabledKeepsReportsForLater()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const auto restore = qScopeGuard([&] { saver.setMode(mode); });
        saver.setMode(Power::PowerSaver::Mode::Off);
        Power::PlaybackSampler sample;
        sample.setEnabled(false);
        sample.setPosition(700, 9000);
        QCOMPARE(sample.positionMs(), 0);
        sample.setEnabled(true);
        QCOMPARE(sample.positionMs(), 700);
    }
};

QObject* makePowerTimingTest() { return new PowerTimingTest; }

} // namespace Tests

#include "PowerTimingTest.moc"
