#include <QTest>

#include <algorithm>
#include <array>
#include <cmath>
#include <random>
#include <vector>

#include "CalibrationTuning.h"

namespace Tests {

using Signal = WebRemote::CalibrationSignal;
using Tuning = WebRemote::CalibrationTuning;

namespace {

struct Output {
    double strength;
    double compression = 1;
    double delayMs = 0;

    double amplitude(int volume) const
    {
        return strength * std::pow(WebRemote::speakerVolumeGain(volume), compression);
    }
};

Signal::Detection measure(const Tuning& tuning, const QList<Output>& outputs, int round, double noise = 0.001)
{
    Signal::Detection detection { QList<Signal::Arrival>(outputs.size()) };
    for (qsizetype index = 0; index < outputs.size(); ++index) {
        const double amplitude = outputs[index].amplitude(tuning.speakers()[index].volume);
        if (amplitude <= noise)
            continue;
        auto& arrival = detection.arrivals[index];
        arrival.clipped[round] = amplitude >= 1;
        arrival.power[round] = std::pow(std::min(amplitude, 1.0), 2);
        arrival.signalDb[round] = 20 * std::log10(amplitude / noise);
        arrival.delayMs[round] = outputs[index].delayMs;
    }
    return detection;
}

} // namespace

class CalibrationTuningTest : public QObject {
    Q_OBJECT
private slots:
    void compressingSpeakerAndLateGuestConvergeThroughTheMicrophone()
    {
        const QList<Output> outputs { { 0.8 }, { 1.5, 0.55, 800 }, { 0.55, 1, 25 } };
        const Signal signal(QList<Signal::Speaker>(outputs.size()), Signal::maxRounds);
        Tuning tuning(outputs.size(), 65, -1000, 1000);
        Signal::Corrections corrections(outputs.size());
        constexpr int rate = 48000;
        constexpr double captureLatency = 0.10;
        std::vector<float> recording(size_t((signal.duration() + 1) * rate));
        std::mt19937 random(37);
        std::normal_distribution<float> noise(0, 0.00035f);
        for (auto& sample : recording)
            sample = noise(random);

        int round = 0;
        for (; round < signal.rounds() && !tuning.finished(); ++round) {
            for (qsizetype index = 0; index < outputs.size(); ++index) {
                const auto& speaker = tuning.speakers()[index];
                corrections[index][round] = speaker.correctionMs;
                const double time = signal.slot(index, round) + captureLatency
                    + (speaker.correctionMs + outputs[index].delayMs) / 1000;
                const double amplitude = outputs[index].amplitude(speaker.volume);
                const auto end = size_t((time + Signal::strikeSeconds + 0.018) * rate);
                for (size_t frame = size_t(time * rate); frame < end; ++frame) {
                    const double at = double(frame) / rate - time;
                    recording[frame] += amplitude * (signal.strike(at, index, round)
                        + 0.14 * signal.strike(at - 0.018, index, round));
                }
            }
            const auto detection = signal.detect(recording, rate, 0, corrections, round + 1);
            tuning.update(detection, round);
        }

        QVERIFY(tuning.finished());
        QVERIFY(round >= 3 && round < Signal::maxRounds);
        QCOMPARE_LT(std::abs(tuning.speakers()[1].correctionMs + 800), 0.5);
        QCOMPARE_LT(std::abs(tuning.speakers()[2].correctionMs + 25), 0.5);
        const double player = outputs[0].amplitude(tuning.speakers()[0].volume);
        for (qsizetype index = 1; index < outputs.size(); ++index) {
            const double amplitude = outputs[index].amplitude(tuning.speakers()[index].volume);
            QCOMPARE_LT(std::abs(20 * std::log10(amplitude / player)), 2.5);
        }
    }

    void startingTooLoudEveryoneGetsQuieter()
    {
        // At 100% all but the last are held back by a limiter, each at a
        // level of its own: raising the one that seems quiet gains nothing.
        struct Limited {
            double strength;
            double sweep; // how much of its loudness is in the sweep
        };
        const QList<Limited> outputs { { 2.4, 1 }, { 1.2, 0.6 }, { 0.7, 0.8 } };
        constexpr double limit = 0.3;
        Tuning tuning(outputs.size(), 100, -1000, 1000);
        int round = 0;
        for (; round < Signal::maxRounds && !tuning.finished(); ++round) {
            Signal::Detection detection { QList<Signal::Arrival>(outputs.size()) };
            for (qsizetype index = 0; index < outputs.size(); ++index) {
                const double sent = outputs[index].strength * WebRemote::speakerVolumeGain(tuning.speakers()[index].volume);
                const double passed = sent > limit ? limit * std::pow(sent / limit, 0.2) : sent;
                auto& arrival = detection.arrivals[index];
                arrival.overDb[round] = std::max(0.0, 20 * std::log10(passed / limit));
                arrival.power[round] = std::pow(passed * outputs[index].sweep, 2);
                arrival.signalDb[round] = 35;
                arrival.delayMs[round] = 0;
            }
            tuning.update(detection, round);
            for (const auto& speaker : tuning.speakers())
                QCOMPARE_LE(speaker.volume, 100);
        }
        QVERIFY(tuning.finished());
        QList<double> heard;
        for (qsizetype index = 0; index < outputs.size(); ++index) {
            const double sent = outputs[index].strength * WebRemote::speakerVolumeGain(tuning.speakers()[index].volume);
            QCOMPARE_LT(sent, limit * 1.5);
            heard.append(20 * std::log10(sent * outputs[index].sweep));
        }
        QCOMPARE_LT(std::ranges::max(heard) - std::ranges::min(heard), 3.5);
    }

    void raisesAnUnheardSpeakerAndMatchesToItsMaximum()
    {
        const QList<Output> outputs { { 2.2 }, { 0.05 } };
        Tuning tuning(outputs.size(), 60, -1000, 1000);
        tuning.update(measure(tuning, outputs, 0, 0.005), 0);
        QVERIFY(!tuning.speakers()[1].heard);
        QCOMPARE(tuning.speakers()[1].volume, 88);
        tuning.update(measure(tuning, outputs, 1, 0.005), 1);
        QVERIFY(tuning.speakers()[1].heard);
        for (int round = 2; round < Signal::maxRounds && !tuning.finished(); ++round)
            tuning.update(measure(tuning, outputs, round, 0.005), round);
        QVERIFY(tuning.finished());
        QCOMPARE(tuning.speakers()[1].volume, Tuning::maxVolume);
        QCOMPARE(tuning.trims()[1], 100);
        QCOMPARE(tuning.quiet(), QList<qsizetype> { 1 });
        const double ratio = outputs[0].amplitude(tuning.speakers()[0].volume) / outputs[1].amplitude(Tuning::maxVolume);
        QCOMPARE_LT(std::abs(20 * std::log10(ratio)), 1.25);
    }

    void settlesThoughTheNoiseComesAndGoes()
    {
        const QList<Output> outputs { { 0.1 }, { 0.055 }, { 0.16 } };
        Tuning tuning(outputs.size(), 60, -1000, 1000);
        const std::array noise { 0.0010, 0.0014, 0.0008, 0.0013, 0.0009, 0.0014, 0.0008, 0.0012 };
        int round = 0;
        for (; round < Signal::maxRounds && !tuning.finished(); ++round)
            tuning.update(measure(tuning, outputs, round, noise[round]), round);
        QVERIFY(tuning.finished());
        QCOMPARE_LE(round, 6);
        for (qsizetype index = 1; index < outputs.size(); ++index) {
            const double ratio = outputs[index].amplitude(tuning.speakers()[index].volume)
                / outputs[0].amplitude(tuning.speakers()[0].volume);
            QCOMPARE_LT(std::abs(20 * std::log10(ratio)), 2.5);
        }
    }

    // Faint at its loudest, yet heard: the rest go down to it, and it's named
    // though nobody was louder before.
    void matchesToAFaintSpeakerAtItsMaximum()
    {
        const QList<Output> outputs { { 0.2 }, { 0.0014 } };
        Tuning tuning(outputs.size(), 60, -1000, 1000);
        int round = 0;
        for (; round < Signal::maxRounds && !tuning.finished(); ++round)
            tuning.update(measure(tuning, outputs, round), round);
        QVERIFY(tuning.finished());
        QVERIFY(!tuning.speakers()[1].givenUp);
        QCOMPARE(tuning.trims()[1], 100);
        QCOMPARE(tuning.quiet(), QList<qsizetype> { 1 });
    }

    void givesUpOnlyAfterTwoMissesAtMaximum_data()
    {
        QTest::addColumn<int>("missing");
        QTest::newRow("player is unheard") << 0;
        QTest::newRow("guest is unheard") << 1;
    }

    void givesUpOnlyAfterTwoMissesAtMaximum()
    {
        QFETCH(int, missing);
        QList<Output> outputs { { 0.8 }, { 0.6 }, { 0.3 } };
        outputs[missing].strength = 0;
        Tuning tuning(outputs.size(), 60, -1000, 1000);
        for (int round = 0; round < 3; ++round) {
            tuning.update(measure(tuning, outputs, round), round);
            QVERIFY(!tuning.speakers()[missing].givenUp);
        }
        QCOMPARE(tuning.speakers()[missing].volume, Tuning::maxVolume);
        tuning.update(measure(tuning, outputs, 3), 3);
        QVERIFY(tuning.speakers()[missing].givenUp);
        QVERIFY(!tuning.trims()[missing]);
        for (int round = 4; round < Signal::maxRounds && !tuning.finished(); ++round)
            tuning.update(measure(tuning, outputs, round), round);
        QVERIFY(tuning.finished());
        QCOMPARE(tuning.trims()[2], 100);
        if (!missing)
            QVERIFY(!tuning.speakers()[2].hasCorrection);
    }

    // As on a phone whose own strikes, heard well until then, stopped being
    // found: it isn't quiet, and louder would be wrong.
    void keepsTheVolumeOfASpeakerWhoseStrikesAreLost()
    {
        const QList<Output> outputs { { 0.5, 1, 12 }, { 0.2, 1, 390 }, { 0.7, 1, 205 } };
        Tuning tuning(outputs.size(), 60, -1000, 1000);
        tuning.update(measure(tuning, outputs, 0), 0);
        const int volume = tuning.speakers()[0].volume;
        for (int round = 1; round < Signal::maxRounds && !tuning.finished(); ++round) {
            auto detection = measure(tuning, outputs, round);
            detection.arrivals[0] = {};
            tuning.update(detection, round);
            QCOMPARE(tuning.speakers()[0].volume, volume);
        }
        QVERIFY(tuning.finished());
        QCOMPARE(tuning.speakers()[1].correctionMs, -378.0);
        QCOMPARE(tuning.speakers()[2].correctionMs, -193.0);
        const double player = outputs[0].amplitude(volume);
        QCOMPARE_LT(std::abs(20 * std::log10(outputs[1].amplitude(tuning.speakers()[1].volume) / player)), 2.5);
    }

    void asksOnceMoreBeforeRaisingADoubtfulSpeaker()
    {
        Tuning tuning(2, 60, -1000, 1000);
        for (const int volume : { 60, 88 }) {
            auto detection = measure(tuning, { { 0.5 }, { 0 } }, 0);
            detection.arrivals[1].doubtful[0] = true;
            tuning.update(detection, 0);
            QCOMPARE(tuning.speakers()[1].volume, volume);
        }
    }

    void lowersAClippedSpeakerAndToleratesOneClap()
    {
        const QList<Output> outputs { { 0.5 }, { 1.4, 1, 80 } };
        Tuning tuning(outputs.size(), 100, -1000, 1000);
        tuning.update(measure(tuning, outputs, 0), 0);
        QVERIFY(tuning.clipped());
        QCOMPARE_LT(tuning.speakers()[1].volume, 100);
        for (int round = 1; round < 5 && !tuning.finished(); ++round)
            tuning.update(measure(tuning, outputs, round), round);
        QVERIFY(tuning.finished());
        QVERIFY(!tuning.clipped());
        const auto trim = tuning.trims();
        const double correction = tuning.speakers()[1].correctionMs;
        tuning.update(measure(tuning, outputs, 5), 5);
        auto clap = measure(tuning, outputs, 6);
        clap.arrivals[1].power[6] = *clap.arrivals[1].power[6] * 15;
        clap.arrivals[1].delayMs[6] = 150;
        tuning.update(clap, 6);
        tuning.update(measure(tuning, outputs, 7), 7);
        QVERIFY(tuning.finished());
        QCOMPARE(tuning.trims(), trim);
        QCOMPARE(tuning.speakers()[1].correctionMs, correction);
        QCOMPARE_LT(outputs[1].amplitude(tuning.speakers()[1].volume), 0.72);
    }
};

QObject* makeCalibrationTuningTest() { return new CalibrationTuningTest; }

} // namespace Tests

#include "CalibrationTuningTest.moc"
