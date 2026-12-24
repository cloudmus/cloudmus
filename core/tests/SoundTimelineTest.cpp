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
        timeline.observe({ 3.0, at(0ms) });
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
        timeline.observe({ 6.0, at(0ms) });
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
        QCOMPARE(timeline.anchor()->positionAt(at(2050ms)), 6.070);
        timeline.observe({ 6.120, at(2100ms) });
        QCOMPARE(timeline.revision(), before + 2);
        QVERIFY(timeline.anchor()->rate > 0.99);
    }

    void explicitSeekAndTrackChangeDiscardTheOldAnchor()
    {
        SoundTimeline timeline;
        timeline.observe({ 4.0, at(1s) });
        const auto before = timeline.revision();
        timeline.discontinuity();
        QVERIFY(!timeline.anchor());
        QCOMPARE(timeline.revision(), before + 1);
        timeline.observe({ 4.010, at(1010ms) });
        QCOMPARE(timeline.revision(), before + 1);
        QCOMPARE(timeline.anchor()->at.positionSeconds, 4.010);

        timeline.discontinuity();
        QVERIFY(!timeline.anchor());
        timeline.observe({ -0.010, at(2s) });
        QCOMPARE(timeline.anchor()->at.positionSeconds, -0.010);
        QCOMPARE(timeline.revision(), before + 2);
    }

    void pauseAndResumeFollowExplicitPlaybackState()
    {
        SoundTimeline timeline;
        timeline.observe({ 4.0, at(1s) });
        const auto before = timeline.revision();
        timeline.setPaused(true, at(1100ms));
        QCOMPARE(timeline.revision(), before + 1);
        QCOMPARE(timeline.anchor()->rate, 0.0);
        timeline.observe({ 4.13, at(1200ms) });
        timeline.setPaused(true, at(1200ms));
        QCOMPARE(timeline.revision(), before + 1);
        QCOMPARE(timeline.anchor()->positionAt(at(5s)), 4.1);

        timeline.setPaused(false, at(6s));
        QVERIFY(!timeline.anchor());
        QCOMPARE(timeline.revision(), before + 2);
        timeline.observe({ 4.12, at(6100ms) });
        QCOMPARE(timeline.revision(), before + 2);
        QCOMPARE(timeline.anchor()->positionAt(at(6200ms)), 4.22);
    }
};

QObject* makeSoundTimelineTest() { return new SoundTimelineTest; }

} // namespace Tests

#include "SoundTimelineTest.moc"
