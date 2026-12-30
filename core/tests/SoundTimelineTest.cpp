#include <QTest>

#include "SoundTimeline.h"

namespace Tests {

namespace {

using Playback::SoundTimeline;
using namespace std::chrono_literals;

SoundTimeline::Clock::time_point at(std::chrono::milliseconds elapsed)
{
    return SoundTimeline::Clock::time_point { } + elapsed;
}

// Steady readings each 10 ms, so that it has an anchor by `last`, inclusive.
void settle(SoundTimeline& timeline, double position, std::chrono::milliseconds last)
{
    for (auto time = last - 400ms; time <= last; time += 10ms)
        timeline.observe({ position + std::chrono::duration<double>(time - last).count(), at(time) });
}

} // namespace

class SoundTimelineTest : public QObject {
    Q_OBJECT

private slots:
    void filtersJitterAndTracksSlowDrift()
    {
        SoundTimeline timeline;
        timeline.observe({ 0.0, at(0ms) });
        const auto revision = timeline.revision();
        constexpr double hardwareRate = 1.0 + 60e-6;
        constexpr double jitter[] = { 0.012, -0.007, 0.003, -0.012, 0.007, -0.003 };
        auto check = [&](int index, double error) {
            const auto elapsed = 50ms * index;
            timeline.observe({ hardwareRate * (elapsed.count() / 1000.0) + error, at(elapsed) });
        };
        for (int i = 1; i <= 3600; ++i) {
            // A single reading can step by an entire output buffer.
            check(i, i == 450 ? 0.110 : jitter[i % 6]);
            QCOMPARE(timeline.revision(), revision);
        }

        QVERIFY(timeline.anchor());
        QVERIFY(qAbs(timeline.anchor()->positionAt(at(180s)) - 180.0 * hardwareRate) < 0.001);
        QVERIFY(qAbs(timeline.anchor()->rate - hardwareRate) < 12e-6);
    }

    void sustainedJumpReanchorsPromptly()
    {
        SoundTimeline timeline;
        settle(timeline, 3.0, 0ms);
        const auto before = timeline.revision();
        timeline.observe({ 2.930, at(50ms) });
        QCOMPARE(timeline.revision(), before);
        timeline.observe({ 2.980, at(100ms) });
        QCOMPARE(timeline.revision(), before + 1);
        QCOMPARE(timeline.anchor()->positionAt(at(100ms)), 2.980);
        timeline.observe({ 3.030, at(150ms) });
        QCOMPARE(timeline.revision(), before + 1);
    }

    void underrunFreezesUntilTheOutputMovesAgain()
    {
        SoundTimeline timeline;
        settle(timeline, 6.0, 0ms);
        timeline.observe({ 6.050, at(50ms) });
        const auto before = timeline.revision();
        timeline.observe({ 6.050, at(100ms) });
        QCOMPARE(timeline.revision(), before);
        timeline.observe({ 6.050, at(150ms) });
        QCOMPARE(timeline.revision(), before + 1);
        QCOMPARE(timeline.anchor()->rate, 0.0);
        timeline.observe({ 6.050, at(2s) });
        QCOMPARE(timeline.revision(), before + 1);
        QCOMPARE(timeline.anchor()->positionAt(at(2s)), 6.050);

        timeline.observe({ 6.070, at(2050ms) });
        QCOMPARE(timeline.revision(), before + 2);
        QVERIFY(!timeline.anchor());
        settle(timeline, 6.480, 2460ms);
        QVERIFY(qAbs(timeline.anchor()->positionAt(at(2460ms)) - 6.480) < 0.0001);
        QCOMPARE(timeline.revision(), before + 2);
        QVERIFY(timeline.anchor()->rate > 0.99);
    }

    void explicitSeekAndTrackChangeDiscardTheOldAnchor()
    {
        SoundTimeline timeline;
        settle(timeline, 4.0, 1s);
        const auto before = timeline.revision();
        timeline.discontinuity();
        QVERIFY(!timeline.anchor());
        QCOMPARE(timeline.revision(), before + 1);
        settle(timeline, 9.0, 1450ms);
        QCOMPARE(timeline.revision(), before + 1);
        QVERIFY(qAbs(timeline.anchor()->positionAt(at(1450ms)) - 9.0) < 0.0001);

        timeline.discontinuity();
        QVERIFY(!timeline.anchor());
        settle(timeline, 0.390, 2s); // from before its start
        QVERIFY(qAbs(timeline.anchor()->positionAt(at(2s)) - 0.390) < 0.0001);
        QCOMPARE(timeline.revision(), before + 2);
    }

    void continuousOutputSettlesSoonerAndKeepsItsClockAtTheBorder()
    {
        SoundTimeline timeline;
        timeline.discontinuity(true);
        for (int elapsed = 0; elapsed <= 120; elapsed += 10)
            timeline.observe({ elapsed / 1000.0, at(std::chrono::milliseconds(elapsed)) });
        QVERIFY(timeline.anchor());
        const auto revision = timeline.revision();
        const auto boundary = at(300ms);
        QVERIFY(qAbs(timeline.anchor()->positionAt(boundary) - 0.3) < 1e-9);
        timeline.advanceTrack(0.3);
        QCOMPARE(timeline.revision(), revision);
        QVERIFY(qAbs(timeline.anchor()->positionAt(boundary)) < 1e-9);
        for (int elapsed = 130; elapsed <= 400; elapsed += 10)
            timeline.observe({ (elapsed - 300) / 1000.0, at(std::chrono::milliseconds(elapsed)) });
        QCOMPARE(timeline.revision(), revision);
        QVERIFY(qAbs(timeline.anchor()->positionAt(at(400ms)) - 0.1) < 1e-9);
    }

    void pauseAndResumeFollowExplicitPlaybackState()
    {
        SoundTimeline timeline;
        settle(timeline, 4.0, 1s);
        const auto before = timeline.revision();
        timeline.setPaused(true, at(1100ms));
        QCOMPARE(timeline.revision(), before + 1);
        QCOMPARE(timeline.anchor()->rate, 0.0);
        timeline.observe({ 4.13, at(1200ms) });
        timeline.setPaused(true, at(1200ms));
        QCOMPARE(timeline.revision(), before + 1);
        QVERIFY(qAbs(timeline.anchor()->positionAt(at(5s)) - 4.1) < 0.0001);

        timeline.setPaused(false, at(6s));
        QVERIFY(!timeline.anchor());
        QCOMPARE(timeline.revision(), before + 2);
        settle(timeline, 4.42, 6400ms);
        QCOMPARE(timeline.revision(), before + 2);
        QVERIFY(qAbs(timeline.anchor()->positionAt(at(6500ms)) - 4.52) < 0.0001);
    }

    // An output's first readings are off till its timestamps come in: no
    // anchor by them, or if they looked steady, it's put right at once.
    void aWrongStartIsPutRight_data()
    {
        QTest::addColumn<int>("wrongFor");
        QTest::addColumn<int>("restarts");
        QTest::newRow("at once") << 0 << 0;
        QTest::newRow("before it settles") << 150 << 0;
        QTest::newRow("after it settled") << 900 << 1;
    }
    void aWrongStartIsPutRight()
    {
        QFETCH(int, wrongFor);
        QFETCH(int, restarts);
        SoundTimeline timeline;
        const auto before = timeline.revision();
        constexpr double off = -0.060;
        constexpr double jitter[] = { 0.002, -0.001, 0.0015, -0.002, 0, 0.001, -0.0015 };
        for (int ms = 0; ms <= wrongFor + 400; ms += 10)
            timeline.observe({ ms / 1000.0 + (ms < wrongFor ? off : 0) + jitter[ms / 10 % 7], at(std::chrono::milliseconds(ms)) });
        QVERIFY(timeline.anchor());
        const auto now = at(std::chrono::milliseconds(wrongFor + 400));
        QVERIFY(qAbs(timeline.anchor()->positionAt(now) - (wrongFor + 400) / 1000.0) < 0.002);
        QCOMPARE(int(timeline.revision() - before), restarts);
    }

    // Silent yet: a position that stands still isn't one to go by.
    void waitsForTheSoundToMove()
    {
        SoundTimeline timeline;
        for (int ms = 0; ms <= 3000; ms += 10)
            timeline.observe({ 5.0, at(std::chrono::milliseconds(ms)) });
        QVERIFY(!timeline.anchor());
        settle(timeline, 5.4, 3410ms);
        QVERIFY(timeline.anchor());
        QVERIFY(qAbs(timeline.anchor()->positionAt(at(3410ms)) - 5.4) < 0.001);
    }
};

QObject* makeSoundTimelineTest() { return new SoundTimelineTest; }

} // namespace Tests

#include "SoundTimelineTest.moc"
