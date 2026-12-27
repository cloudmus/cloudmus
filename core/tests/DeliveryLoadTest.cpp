#include <QTest>

#include <chrono>
#include <cmath>

#include "DeliveryLoad.h"
#include "PcmDecoder.h"

namespace Tests {

using namespace std::chrono_literals;
using Load = WebRemote::DeliveryLoad;
using Report = WebRemote::DeliveryReport;

namespace {

constexpr qint64 kOneSecondFrames = Playback::PcmDecoder::sampleRate;

Load::Clock::time_point at(std::chrono::milliseconds ms) { return Load::Clock::time_point { } + ms; }

} // namespace

class DeliveryLoadTest : public QObject {
    Q_OBJECT
private slots:
    void quickNetwork()
    {
        Load load;
        // First delivery: 50 ms for 1 s of Opus (16 KB); span clamped to at least 1 s.
        load.report({ 50, kOneSecondFrames, 16000, 5800, 0 }, at(1000ms));
        const auto first = load.state(at(1000ms));
        QVERIFY(first.has_value());
        QCOMPARE(first->percent, 5);
        QCOMPARE_LT(std::abs(first->mbps - 0.128), 1e-9);
        QCOMPARE(first->losing, false);
        QCOMPARE(first->strained, false);
        QCOMPARE(first->bufferMs, 5800);
        QCOMPARE(first->missed, 0);

        for (int s = 2; s <= 10; ++s)
            load.report({ 50, kOneSecondFrames, 16000, 5900, 0 }, at(s * 1000ms));
        const auto ten = load.state(at(10000ms));
        QVERIFY(ten.has_value());
        QCOMPARE(ten->percent, 5);
        // First delivery started at 950 ms, so span to 10000 ms is 9.05 s.
        const double expectedTenMbps = 10.0 * 16000 * 8.0 / (9.05 * 1'000'000.0);
        QCOMPARE_LT(std::abs(ten->mbps - expectedTenMbps), 1e-9);
        QCOMPARE(ten->losing, false);
        QCOMPARE(ten->strained, false);
        QCOMPARE(ten->bufferMs, 5900);
        QCOMPARE(ten->missed, 0);

        // At 12 s, span from first delivery's start (1950 ms) is 10.05 s -> capped at 10 s.
        load.report({ 50, kOneSecondFrames, 16000, 5900, 0 }, at(11000ms));
        load.report({ 50, kOneSecondFrames, 16000, 5900, 0 }, at(12000ms));
        const auto twelve = load.state(at(12000ms));
        QVERIFY(twelve.has_value());
        QCOMPARE(twelve->percent, 5);
        const double expectedCappedMbps = 11.0 * 16000 * 8.0 / (10.0 * 1'000'000.0);
        QCOMPARE_LT(std::abs(twelve->mbps - expectedCappedMbps), 1e-9);
    }

    void slowNetwork()
    {
        Load load;
        for (int s = 1; s <= 5; ++s)
            load.report({ 800, kOneSecondFrames, 100000, 1200, 0 }, at(s * 1000ms));
        const auto state = load.state(at(5000ms));
        QVERIFY(state.has_value());
        QCOMPARE(state->percent, 80);
        // First delivery started at 200 ms -> span to 5000 ms is 4.8 s.
        const double expectedMbps = 5.0 * 100000 * 8.0 / (4.8 * 1'000'000.0);
        QCOMPARE_LT(std::abs(state->mbps - expectedMbps), 1e-9);
        QCOMPARE(state->losing, false);
        QCOMPARE(state->strained, true);
        QCOMPARE(state->bufferMs, 1200);
        QCOMPARE(state->missed, 0);

        // Slower than real time caps at 100 %.
        Load overloaded;
        overloaded.report({ 1500, kOneSecondFrames, 100000, 200, 0 }, at(2000ms));
        const auto capped = overloaded.state(at(2000ms));
        QVERIFY(capped.has_value());
        QCOMPARE(capped->percent, 100);
        QCOMPARE(capped->strained, true);
    }

    void failuresOnly()
    {
        Load load;
        load.report({ 2000, 0, 0, 500, 0 }, at(2000ms));
        load.report({ 2000, 0, 0, 100, 0 }, at(4000ms));
        const auto state = load.state(at(4000ms));
        QVERIFY(state.has_value());
        QCOMPARE(*state, (Load::State { 100, 0.0, false, true, 100, 0 }));

        // Even a 0 ms failure reports 100 % when there is no sound delivered.
        Load instantFail;
        instantFail.report({ 0, 0, 0, 0, 0 }, at(1000ms));
        const auto instant = instantFail.state(at(1000ms));
        QVERIFY(instant.has_value());
        QCOMPARE(instant->percent, 100);
        QCOMPARE(instant->strained, true);
    }

    void oneFailureAmongSuccesses()
    {
        Load load;
        for (int s = 1; s <= 4; ++s)
            load.report({ 100, kOneSecondFrames, 16000, 5000, 0 }, at(s * 1000ms));
        load.report({ 2000, 0, 0, 2900, 0 }, at(6000ms));
        const auto state = load.state(at(6000ms));
        QVERIFY(state.has_value());
        // 4 * 100 ms + 2000 ms = 2400 ms spent for 4000 ms of sound -> 60 %.
        QCOMPARE(state->percent, 60);
        QCOMPARE(state->strained, false);
        QCOMPARE(state->losing, false);
        QCOMPARE(state->bufferMs, 2900);
        const double expectedMbps = 4.0 * 16000 * 8.0 / (5.1 * 1'000'000.0);
        QCOMPARE_LT(std::abs(state->mbps - expectedMbps), 1e-9);

        // One more failure pushes it over the strain threshold.
        load.report({ 1000, 0, 0, 1900, 0 }, at(7000ms));
        const auto after = load.state(at(7000ms));
        QVERIFY(after.has_value());
        QCOMPARE(after->percent, 85);
        QCOMPARE(after->strained, true);
    }

    void hysteresisUpAndDown()
    {
        QCOMPARE(Load::strainedEnterPercent, 70);
        QCOMPARE(Load::strainedLeavePercent, 60);

        Load load;
        // 69 % is below the enter threshold.
        load.report({ 690, kOneSecondFrames, 16000, 4000, 0 }, at(1000ms));
        auto state = load.state(at(1000ms));
        QCOMPARE(state->percent, 69);
        QCOMPARE(state->strained, false);

        // Reaching 70 % enters strained.
        load.report({ 710, kOneSecondFrames, 16000, 3900, 0 }, at(2000ms));
        state = load.state(at(2000ms));
        QCOMPARE(state->percent, 70);
        QCOMPARE(state->strained, true);

        // Dropping to 65 % stays strained.
        load.report({ 550, kOneSecondFrames, 16000, 4000, 0 }, at(3000ms));
        state = load.state(at(3000ms));
        QCOMPARE(state->percent, 65);
        QCOMPARE(state->strained, true);

        // Dropping to exactly 60 % still stays strained.
        load.report({ 450, kOneSecondFrames, 16000, 4200, 0 }, at(4000ms));
        state = load.state(at(4000ms));
        QCOMPARE(state->percent, 60);
        QCOMPARE(state->strained, true);

        // Dropping below 60 % (to 59 %) clears strained.
        load.report({ 550, kOneSecondFrames, 16000, 4300, 0 }, at(5000ms));
        state = load.state(at(5000ms));
        QCOMPARE(state->percent, 59);
        QCOMPARE(state->strained, false);

        // Rising back to 65 % does not re-trigger strained.
        load.report({ 950, kOneSecondFrames, 16000, 4100, 0 }, at(6000ms));
        state = load.state(at(6000ms));
        QCOMPARE(state->percent, 65);
        QCOMPARE(state->strained, false);

        // Reaching 70 % again re-triggers strained.
        load.report({ 1000, kOneSecondFrames, 16000, 3900, 0 }, at(7000ms));
        state = load.state(at(7000ms));
        QCOMPARE(state->percent, 70);
        QCOMPARE(state->strained, true);
    }

    void lossLeavesWindow()
    {
        Load load;
        // First report sets the baseline; non-zero misses is not a loss.
        load.report({ 50, kOneSecondFrames, 16000, 5800, 4 }, at(1000ms));
        auto state = load.state(at(1000ms));
        QCOMPARE(state->missed, 0);
        QCOMPARE(state->losing, false);
        QCOMPARE(state->strained, false);

        // Growth of 2 misses marks losing and strained despite low load.
        load.report({ 50, kOneSecondFrames, 16000, 3000, 6 }, at(2000ms));
        state = load.state(at(2000ms));
        QCOMPARE(state->percent, 5);
        QCOMPARE(state->missed, 2);
        QCOMPARE(state->losing, true);
        QCOMPARE(state->strained, true);

        // Still inside the 10 s window at 12 s.
        for (int s = 3; s <= 12; ++s)
            load.report({ 50, kOneSecondFrames, 16000, 5800, 6 }, at(s * 1000ms));
        state = load.state(at(12000ms));
        QCOMPARE(state->missed, 2);
        QCOMPARE(state->losing, true);
        QCOMPARE(state->strained, true);

        // Past 10 s after the loss (13 s), the loss has left the window.
        load.report({ 50, kOneSecondFrames, 16000, 5800, 6 }, at(13000ms));
        state = load.state(at(13000ms));
        QCOMPARE(state->missed, 0);
        QCOMPARE(state->losing, false);
        QCOMPARE(state->strained, false);
    }

    void pageRestarted()
    {
        // A smaller count sets a new baseline rather than counting as a loss.
        Load load;
        load.report({ 50, kOneSecondFrames, 16000, 5500, 5 }, at(1000ms));
        load.report({ 50, kOneSecondFrames, 16000, 5500, 5 }, at(2000ms));
        load.report({ 50, kOneSecondFrames, 16000, 5500, 0 }, at(3000ms));
        auto state = load.state(at(3000ms));
        QCOMPARE(state->missed, 0);
        QCOMPARE(state->losing, false);
        QCOMPARE(state->strained, false);

        // Growth after the restart counts from the new baseline.
        load.report({ 50, kOneSecondFrames, 16000, 4500, 1 }, at(4000ms));
        state = load.state(at(4000ms));
        QCOMPARE(state->missed, 1);
        QCOMPARE(state->losing, true);

        // Restarting while an earlier loss is still in the window keeps that loss
        // until it ages out, without inventing a new one.
        Load midLoss;
        midLoss.report({ 50, kOneSecondFrames, 16000, 5500, 0 }, at(1000ms));
        midLoss.report({ 50, kOneSecondFrames, 16000, 4500, 2 }, at(2000ms));
        midLoss.report({ 50, kOneSecondFrames, 16000, 5500, 0 }, at(3000ms));
        QCOMPARE(midLoss.state(at(3000ms))->missed, 2);
        midLoss.report({ 50, kOneSecondFrames, 16000, 4500, 1 }, at(4000ms));
        QCOMPARE(midLoss.state(at(4000ms))->missed, 3);
        midLoss.report({ 50, kOneSecondFrames, 16000, 5500, 1 }, at(13000ms));
        QCOMPARE(midLoss.state(at(13000ms))->missed, 1);
    }

    void nothingForOverTenSecondsReturnsNone()
    {
        Load load;
        QVERIFY(!load.state(at(1000ms)).has_value());

        load.report({ 800, kOneSecondFrames, 16000, 4000, 0 }, at(1000ms));
        QVERIFY(load.state(at(1000ms))->strained);
        QVERIFY(load.state(at(11000ms)).has_value());
        QVERIFY(!load.state(at(11001ms)).has_value());

        // After going silent, a report in the hysteresis band starts unstrained
        // even if state() wasn't polled during the silence.
        load.report({ 650, kOneSecondFrames, 16000, 5500, 0 }, at(25000ms));
        const auto resumed = load.state(at(25000ms));
        QVERIFY(resumed.has_value());
        QCOMPARE(resumed->percent, 65);
        QCOMPARE(resumed->strained, false);
    }

    void reportsWithoutTook()
    {
        Load load;
        // First report without tookMs still establishes presence, bufferMs and baseline misses.
        load.report({ std::nullopt, 0, 0, 0, 2 }, at(1000ms));
        auto state = load.state(at(1000ms));
        QVERIFY(state.has_value());
        QCOMPARE(*state, (Load::State { 0, 0.0, false, false, 0, 0 }));

        // Another report without tookMs updates only bufferMs and misses.
        load.report({ std::nullopt, 99999, 99999, 400, 3 }, at(2000ms));
        state = load.state(at(2000ms));
        QVERIFY(state.has_value());
        QCOMPARE(*state, (Load::State { 0, 0.0, true, true, 400, 1 }));

        // After a real delivery, a report without tookMs leaves percent and mbps intact.
        load.report({ 100, kOneSecondFrames, 16000, 3000, 3 }, at(3000ms));
        load.report({ std::nullopt, 0, 0, 2400, 3 }, at(4000ms));
        state = load.state(at(4000ms));
        QVERIFY(state.has_value());
        QCOMPARE(state->percent, 10);
        // First delivery started at 2900 ms -> span to 4000 ms is 1.1 s.
        const double expectedMbps = 16000.0 * 8.0 / (1.1 * 1'000'000.0);
        QCOMPARE_LT(std::abs(state->mbps - expectedMbps), 1e-9);
        QCOMPARE(state->bufferMs, 2400);
        QCOMPARE(state->missed, 1);
        QCOMPARE(state->losing, true);
    }
};

QObject* makeDeliveryLoadTest() { return new DeliveryLoadTest; }

} // namespace Tests

#include "DeliveryLoadTest.moc"
