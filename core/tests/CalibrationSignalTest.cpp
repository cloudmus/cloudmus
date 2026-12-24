#include <QTest>

#include <array>
#include <cmath>
#include <optional>
#include <random>

#include "CalibrationSignal.h"

namespace Tests {

using Signal = WebRemote::CalibrationSignal;
using Volumes = QList<std::optional<int>>;

class CalibrationSignalTest : public QObject {
    Q_OBJECT
private slots:
    void findsDirectSound_data()
    {
        QTest::addColumn<int>("rate");
        QTest::newRow("48 kHz") << 48000;
        QTest::newRow("44.1 kHz") << 44100;
    }

    void findsDirectSound()
    {
        QFETCH(int, rate);
        const Signal signal({ { }, { -0.42 }, { }, { }, { } });
        constexpr double start = 0.52343;
        std::vector<float> recording(size_t((start + signal.duration()) * rate));
        std::mt19937 random(57);
        std::normal_distribution<float> noise(0, 0.009f);
        for (auto& sample : recording)
            sample = noise(random);
        const auto add = [&](double onset, float strength) {
            const int first = int(onset * rate);
            const int last = int((onset + Signal::chirpSeconds) * rate) + 1;
            for (int index = first; index < last; ++index)
                recording[index] += strength * Signal::chirp(double(index) / rate - onset);
        };
        for (int round = 0; round < Signal::rounds; ++round) {
            const double captureDrift = (round - 1) * 0.0002;
            const double host = signal.slot(0, round) + start + 0.136082 + captureDrift;
            const double late = signal.slot(1, round) + start + 0.284456 + captureDrift;
            const double early = signal.slot(2, round) + start + 0.013751 + captureDrift;
            const double unsteady = signal.slot(4, round) + start + 0.22037 + round * 0.009;
            for (const auto time : { host, late, early, unsteady }) {
                add(time, 0.18f);
                add(time + 0.0117, 0.77f);
                add(time + 0.0334, -0.22f);
            }
        }
        const auto detection = signal.detect(recording, rate, start);
        const auto& arrivals = detection.arrivals;
        QCOMPARE(arrivals.size(), 5);
        const auto host = Signal::measure(arrivals[0]);
        const auto late = Signal::measure(arrivals[1], &arrivals[0]);
        const auto early = Signal::measure(arrivals[2], &arrivals[0]);
        const auto absent = Signal::measure(arrivals[3], &arrivals[0]);
        const auto unsteady = Signal::measure(arrivals[4], &arrivals[0]);
        QCOMPARE(host.quality, Signal::Quality::Stable);
        QCOMPARE_LT(std::abs(host.delayMs - 136.082), 0.25);
        QCOMPARE(late.quality, Signal::Quality::Stable);
        QCOMPARE_LT(std::abs(late.delayMs - 148.374), 0.25);
        QCOMPARE(early.quality, Signal::Quality::Stable);
        QCOMPARE_LT(std::abs(early.delayMs + 122.331), 0.25);
        QCOMPARE(absent.quality, Signal::Quality::NotHeard);
        QCOMPARE(unsteady.quality, Signal::Quality::Unsteady);
        QCOMPARE_GT(unsteady.spreadMs, 17.0);
    }

    void matchesLevelsAndKeepsTheReductionLimitAcrossRuns()
    {
        const auto level = [](double host, double quiet) { return recordLevels({ host, 1, quiet }); };
        const auto matched = Signal::matchVolumes(level(0.6, 0.7));
        QVERIFY(matched);
        QCOMPARE(matched->volumes, (Volumes { 100, 84, 95 }));
        QVERIFY(matched->quiet.isEmpty());

        const auto reduced = Signal::matchVolumes(level(0.9, 0.65));
        QVERIFY(reduced);
        QCOMPARE(reduced->volumes, (Volumes { 90, 87, 100 }));
        QVERIFY(reduced->quiet.isEmpty());

        const auto limited = Signal::matchVolumes(level(0.8, 0.1));
        QVERIFY(limited);
        QCOMPARE(limited->volumes, (Volumes { 69, 64, 100 }));
        QCOMPARE(limited->quiet, (QList<qsizetype> { 2 }));
        const auto repeated = Signal::matchVolumes(recordLevels({ 0.8 * 0.216, 0.216, 0.1 * 0.216 }));
        QVERIFY(repeated);
        QCOMPARE(repeated->volumes, limited->volumes);
        QCOMPARE(repeated->quiet, limited->quiet);

        const auto quietHost = Signal::matchVolumes(level(0.1, 0.8));
        QVERIFY(quietHost);
        QCOMPARE(quietHost->volumes, (Volumes { 100, 64, 69 }));
        QCOMPARE(quietHost->quiet, (QList<qsizetype> { 0 }));
    }

    void keepsTimingWhenClippingOrChangingLevelsPreventVolumeMatching()
    {
        const auto clipped = recordLevels({ 0.6, 0.8 }, true);
        QVERIFY(clipped.clipped);
        QCOMPARE(Signal::measure(clipped.arrivals[1], &clipped.arrivals[0]).quality, Signal::Quality::Stable);
        QVERIFY(!Signal::matchVolumes(clipped));

        const auto unsteady = recordLevels({ 0.6, 0.8 }, false, true);
        QVERIFY(!unsteady.clipped);
        QCOMPARE(Signal::measure(unsteady.arrivals[1], &unsteady.arrivals[0]).quality, Signal::Quality::Stable);
        const auto left = Signal::matchVolumes(unsteady);
        QVERIFY(left);
        QCOMPARE(left->volumes, (Volumes { std::nullopt, std::nullopt }));
        QCOMPARE(left->uneven, (QList<qsizetype> { 1 }));

        // The rest are matched all the same.
        const auto others = Signal::matchVolumes(recordLevels({ 0.6, 0.8, 0.3 }, false, true));
        QVERIFY(others);
        QCOMPARE(others->volumes, (Volumes { 79, std::nullopt, 100 }));
    }

    // A fan and a hum far louder than the quiet speaker, and a clap.
    void matchesLevelsInANoisyRoom()
    {
        const auto matched = Signal::matchVolumes(recordLevels({ 0.8, 1, 0.3 }, false, false, 0.05));
        QVERIFY(matched);
        QCOMPARE(matched->volumes.size(), 3);
        const std::array expected { 72, 67, 100 };
        for (int index = 0; index < 3; ++index) {
            QVERIFY(matched->volumes[index]);
            QCOMPARE_LE(std::abs(*matched->volumes[index] - expected[index]), 2);
        }
    }

    void tellsTheSignalFromTheNoise()
    {
        const auto over = [](double level, double noise) {
            return Signal::signalOverNoise(recordLevels({ 0.8, level }, false, false, noise).arrivals[1]);
        };
        QCOMPARE_GT(over(0.3, 0.02), Signal::goodSignalDb);
        QCOMPARE_GT(over(0.3, 0.02), over(0.1, 0.02));
        QCOMPARE_GT(over(0.1, 0.02), over(0.1, 0.05));
        QCOMPARE(over(0, 0.02), 0.0);
    }

private:
    static Signal::Detection recordLevels(const QList<double>& levels, bool clip = false, bool unsteady = false, double noise = 0)
    {
        const Signal signal(QList<Signal::Speaker>(levels.size()));
        constexpr int rate = 48000;
        constexpr double start = 0.1;
        std::vector<float> samples(size_t((signal.duration() + start + 0.1) * rate));
        for (size_t index = 0; index < samples.size(); ++index)
            samples[index] = float(0.002 * std::sin(index * 0.532) + 0.014);
        if (noise > 0) {
            std::mt19937 random(57);
            std::normal_distribution<double> hiss(0, noise / 5);
            for (size_t index = 0; index < samples.size(); ++index)
                samples[index] += float(noise * std::sin(index * 0.0131) + hiss(random));
            samples[size_t(3 * rate)] = 1;
        }

        for (int round = 0; round < Signal::rounds; ++round) {
            for (qsizetype speaker = 0; speaker < levels.size(); ++speaker) {
                const double time = signal.slot(speaker, round) + start + 0.025 * speaker;
                const auto first = size_t(time * rate);
                const auto last = size_t((time + 0.139) * rate);
                const double strength = unsteady && speaker == 1 ? levels[speaker] / std::pow(2, round) : levels[speaker];
                for (size_t index = first; index < last; ++index) {
                    const double position = double(index) / rate - time;
                    samples[index] += strength * (Signal::chirp(position) + 0.31 * Signal::chirp(position - 0.039));
                }
            }
        }
        if (clip)
            samples[size_t((signal.slot(0, 0) + start + 0.02) * rate)] = 1;
        return signal.detect(samples, rate, start);
    }
};

QObject* makeCalibrationSignalTest() { return new CalibrationSignalTest; }

} // namespace Tests

#include "CalibrationSignalTest.moc"
