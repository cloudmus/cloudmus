#include <QTest>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>
#include <vector>

#include "CalibrationSignal.h"

namespace Tests {

using Signal = WebRemote::CalibrationSignal;
using Code = WebRemote::CalibrationCode;

namespace {

constexpr double kFrom = Signal::firstWindow;

// What a microphone hears of a window, with a second before it.
struct Recording {
    explicit Recording(int sampleRate = 48000, double noise = 0)
        : rate(sampleRate)
        , samples(size_t((Code::windowSeconds + 1.2) * sampleRate))
    {
        // Made only for some noise: a deviation of 0 isn't allowed, and aborts
        // where the standard library checks.
        if (noise > 0) {
            std::mt19937 random(57);
            std::normal_distribution<float> hiss(0, float(noise));
            for (auto& sample : samples)
                sample = hiss(random);
        }
    }

    void add(const Signal& signal, qsizetype speaker, double late, double strength)
    {
        for (size_t frame = 0; frame < samples.size(); ++frame)
            samples[frame] += float(strength * signal.value(speaker, kFrom - 1 + double(frame) / rate - late));
    }

    QList<Signal::Arrival> detect(const Signal& signal, const QList<double>& corrections = {}) const
    {
        return signal.detect(samples, rate, 1, kFrom, corrections).arrivals;
    }

    int rate;
    std::vector<float> samples;
};

} // namespace

class CalibrationSignalTest : public QObject {
    Q_OBJECT
private slots:
    void findsEveryoneAtOnce_data()
    {
        QTest::addColumn<int>("rate");
        QTest::newRow("48 kHz") << 48000;
        QTest::newRow("44.1 kHz") << 44100;
    }

    void findsEveryoneAtOnce()
    {
        QFETCH(int, rate);
        const Signal signal(QList<Signal::Speaker>(5));
        Recording recording(rate, 0.02);
        // The room's reflections are louder than what comes straight; the
        // fourth is silent. The last is already corrected by -300 ms.
        const std::vector late { 0.136082, 1.284456, -0.213751, 0.0, 0.0204 };
        for (const int speaker : { 0, 1, 2, 4 }) {
            recording.add(signal, speaker, late[speaker], 0.3);
            recording.add(signal, speaker, late[speaker] + 0.0117, 0.55);
            recording.add(signal, speaker, late[speaker] + 0.0334, -0.22);
        }
        const auto arrivals = recording.detect(signal, { 0, 0, 0, 0, -300 });
        QCOMPARE(arrivals.size(), 5);
        for (const int speaker : { 0, 1, 2, 4 }) {
            QVERIFY(arrivals[speaker].delayMs);
            QVERIFY(arrivals[speaker].steady);
            QCOMPARE_LT(std::abs(*arrivals[speaker].delayMs - late[speaker] * 1000 - (speaker == 4 ? 300 : 0)), 0.25);
        }
        QVERIFY(!arrivals[3].delayMs);
        QVERIFY(!arrivals[3].power);
    }

    void hearsThroughANoiseLouderThanTheSpeakers()
    {
        const Signal signal(QList<Signal::Speaker>(4));
        Recording recording(48000, 0.1);
        // With voices' sort of noise too: strong and low.
        for (size_t frame = 0; frame < recording.samples.size(); ++frame)
            recording.samples[frame] += float(0.3 * std::sin(double(frame) * 0.02 + 5 * std::sin(double(frame) * 0.0007)));
        const std::vector late { 0.05, 0.31, 0.62, 0.44 };
        for (int speaker = 0; speaker < 4; ++speaker)
            recording.add(signal, speaker, late[speaker], speaker == 2 ? 0.3 : 0.6);
        const auto arrivals = recording.detect(signal);
        for (int speaker = 0; speaker < 4; ++speaker) {
            QVERIFY(arrivals[speaker].delayMs);
            QCOMPARE_LT(std::abs(*arrivals[speaker].delayMs - late[speaker] * 1000), 0.5);
        }
        QCOMPARE_LT(std::abs(10 * std::log10(*arrivals[0].power / *arrivals[2].power) - 6), 1);
        QCOMPARE_GT(*arrivals[0].signalDb, *arrivals[2].signalDb);
    }

    // A phone keeps catching up with the player's clock.
    void aSwayingSpeakerIsAsLoudAsASteadyOne()
    {
        const Signal signal(QList<Signal::Speaker>(3));
        Recording recording(48000, 0.02);
        recording.add(signal, 0, 0.05, 0.4);
        for (size_t frame = 0; frame < recording.samples.size(); ++frame) {
            const double at = double(frame) / recording.rate;
            const double late = 0.3 + 0.0005 * std::sin(2 * std::numbers::pi * at / 5);
            recording.samples[frame] += float(0.4 * signal.value(1, kFrom - 1 + at - late));
        }
        const auto arrivals = recording.detect(signal);
        QVERIFY(arrivals[0].steady);
        QVERIFY(arrivals[1].steady);
        QCOMPARE_LT(std::abs(*arrivals[1].delayMs - 300), 0.7);
        QCOMPARE_LT(std::abs(10 * std::log10(*arrivals[1].power / *arrivals[0].power)), 1);
        QVERIFY(!arrivals[2].delayMs);
    }

    void tellsWhenItIsTooLoud()
    {
        const Signal signal(QList<Signal::Speaker>(2));
        Recording quiet;
        quiet.add(signal, 0, 0, 0.5);
        quiet.add(signal, 1, 0.2, 0.5);
        QCOMPARE(quiet.detect(signal)[0].overDb, 0.0);
        Recording loud;
        loud.add(signal, 0, 0, 4);
        loud.add(signal, 1, 0.2, 4);
        for (auto& sample : loud.samples)
            sample = std::clamp(sample, -1.f, 1.f);
        for (const auto& arrival : loud.detect(signal)) {
            QVERIFY(arrival.clipped);
            QCOMPARE_GT(arrival.overDb, 6);
        }
        // Somebody bangs the table: that isn't the speakers.
        for (size_t frame = 100000; frame < 101000; ++frame)
            quiet.samples[frame] = frame % 2 ? 1 : -1;
        QVERIFY(!quiet.detect(signal)[0].clipped);
    }

    void tooShortARecordingTellsNothing()
    {
        const Signal signal(QList<Signal::Speaker>(2));
        const std::vector<float> samples(48000 * 3);
        const auto arrivals = signal.detect(samples, 48000, 0, kFrom, {}).arrivals;
        QCOMPARE(arrivals.size(), 2);
        QVERIFY(!arrivals[0].delayMs);
    }

    void boundsThePeakAtMaximumGain()
    {
        const Signal signal(QList<Signal::Speaker>(5));
        Signal::Melody melody;
        melody.head(0, Signal::Melody::top);
        for (qsizetype speaker = 0; speaker < 5; ++speaker) {
            double peak = 0;
            for (int frame = 0; frame < 8 * 48000; ++frame)
                peak = std::max(peak, std::abs(signal.value(speaker, double(frame) / 48000, melody)));
            QCOMPARE_LE(peak, 0.45);
            QCOMPARE_GT(peak, 0.2);
        }
        double chord = 0;
        for (int frame = 0; frame < Signal::chordSeconds * 48000; ++frame)
            chord = std::max(chord, std::abs(Signal::chord(double(frame) / 48000)));
        QCOMPARE_LE(chord, 0.45);
    }

    void aShiftedSourceIsTheSameSoundEarlier()
    {
        const Signal signal({ {}, { -0.25 } });
        const auto shifted = signal.pcm(1, 6 * 48000, 480, {});
        for (int frame = 0; frame < 480; ++frame) {
            const double expected = signal.value(1, 6.25 + frame / 48000.0);
            QCOMPARE_LT(std::abs(qFromLittleEndian<qint16>(shifted.constData() + frame * 4) / 32767.0 - expected), 0.0001);
        }
    }

    void theMelodyClimbsAStepABeatAndComesDownAgain()
    {
        Signal::Melody melody;
        QCOMPARE(melody.levelAt(3), 0);
        melody.head(10.2, 3);
        QCOMPARE(melody.levelAt(10.3), 0);
        QCOMPARE(melody.levelAt(10.5), 1);
        QCOMPARE(melody.levelAt(11.3), 2);
        QCOMPARE(melody.levelAt(20), 3);
        // Before it is up there it's sent down.
        melody.head(11.1, 0);
        QCOMPARE(melody.levelAt(11.2), 2);
        QCOMPARE(melody.levelAt(11.5), 1);
        QCOMPARE(melody.levelAt(12), 0);
        melody.head(30, 99);
        QCOMPARE(melody.levelAt(60), Signal::Melody::top);
    }
};

QObject* makeCalibrationSignalTest() { return new CalibrationSignalTest; }

} // namespace Tests

#include "CalibrationSignalTest.moc"
