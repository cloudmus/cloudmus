#include <QTest>

#include <array>
#include <cmath>
#include <optional>
#include <random>
#include <utility>

#include "CalibrationSignal.h"

namespace Tests {

using Signal = WebRemote::CalibrationSignal;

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
        const Signal signal({ {}, { -0.42 }, {}, {}, {} }, 3);
        constexpr double start = 0.52343;
        std::vector<float> recording(size_t((start + signal.duration()) * rate));
        std::mt19937 random(57);
        std::normal_distribution<float> noise(0, 0.009f);
        for (auto& sample : recording)
            sample = noise(random);
        const auto add = [&](double onset, float strength, qsizetype speaker, int round) {
            const int first = int(onset * rate);
            const int last = int((onset + Signal::strikeSeconds) * rate) + 1;
            for (int index = first; index < last; ++index)
                recording[index] += strength * signal.strike(double(index) / rate - onset, speaker, round);
        };
        for (int round = 0; round < signal.rounds(); ++round) {
            const double captureDrift = (round - 1) * 0.0002;
            const double host = signal.slot(0, round) + start + 0.136082 + captureDrift;
            const double late = signal.slot(1, round) + start + 0.284456 + captureDrift;
            const double early = signal.slot(2, round) + start + 0.013751 + captureDrift;
            const double unsteady = signal.slot(4, round) + start + 0.22037 + round * 0.009;
            for (const auto& [time, speaker] : { std::pair { host, 0 }, { late, 1 }, { early, 2 }, { unsteady, 4 } }) {
                add(time, 0.18f, speaker, round);
                add(time + 0.0117, 0.77f, speaker, round);
                add(time + 0.0334, -0.22f, speaker, round);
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

    void findsAWeakFirstArrivalAndReportsClippingPerStrike()
    {
        constexpr int rate = 48000;
        constexpr double late = 0.075;
        const Signal signal({ {}, {} }, 4);
        std::vector<float> recording(size_t((signal.duration() + 1) * rate));
        const auto add = [&](qsizetype speaker, int round, double time, double strength) {
            const int first = int(time * rate);
            const int last = int((time + Signal::strikeSeconds) * rate);
            for (int frame = first; frame < last; ++frame)
                recording[frame] += strength * signal.strike(double(frame) / rate - time, speaker, round);
        };
        for (int round = 0; round < signal.rounds(); ++round) {
            const double player = signal.slot(0, round);
            const double guest = signal.slot(1, round) + late;
            add(0, round, player, 1);
            add(1, round, guest, 0.043);
            add(1, round, guest + 0.033, 1);
            add(1, round, guest + 0.042, -0.17);
        }
        recording[size_t((signal.slot(0, 2) + 0.02) * rate)] = 1;
        recording[size_t((signal.slot(0, 1) + 0.95) * rate)] = 1;
        const auto arrivals = signal.detect(recording, rate, 0).arrivals;
        for (int round = 0; round < signal.rounds(); ++round) {
            QCOMPARE(arrivals[0].clipped[round], round == 2);
            QVERIFY(!arrivals[1].clipped[round]);
            QVERIFY(arrivals[1].delayMs[round]);
            QCOMPARE_LT(std::abs(*arrivals[1].delayMs[round] - late * 1000), 0.5);
        }
    }

    void tellsTheSignalFromTheNoise()
    {
        const auto over = [](double level, double noise) {
            const auto arrival = recordLevels({ 0.8, level }, noise).arrivals[1];
            return arrival.signalDb[1].value_or(0);
        };
        QCOMPARE_GT(over(0.3, 0.02), Signal::goodSignalDb);
        QCOMPARE_GT(over(0.3, 0.02), over(0.1, 0.02));
        QCOMPARE_GT(over(0.1, 0.02), over(0.1, 0.05));
        QCOMPARE(over(0, 0.02), 0.0);
    }

    void boundsThePeakAtMaximumGain()
    {
        const Signal signal({ {}, {} }, Signal::maxRounds);
        for (int round = 0; round < signal.rounds(); ++round) {
            for (qsizetype speaker = 0; speaker < 2; ++speaker) {
                double peak = 0;
                for (int frame = 0; frame < Signal::strikeSeconds * 48000; ++frame)
                    peak = std::max(peak, std::abs(signal.strike(double(frame) / 48000, speaker, round)));
                QCOMPARE_LE(peak, 0.45);
            }
        }
        double chord = 0;
        for (int frame = 0; frame < Signal::chordSeconds * 48000; ++frame)
            chord = std::max(chord, std::abs(Signal::chord(double(frame) / 48000)));
        QCOMPARE_LE(chord, 0.45);
    }

    // A browser with a Bluetooth speaker: its chirps come near the next one's
    // slot, and each is still taken for its own.
    void tellsLateGuestsFromThePlayer()
    {
        for (const double late : { -0.45, 0.4, 0.72, 0.8, 0.9, 1.0 }) {
            for (const auto& levels : { QList<double> { 0.3, 1 }, { 1, 0.3 }, { 0.5, 1, 0.4 } }) {
                const auto detection = recordLevels(levels, 0.02, late);
                const auto host = Signal::measure(detection.arrivals[0]);
                QCOMPARE(host.quality, Signal::Quality::Stable);
                QCOMPARE_LT(std::abs(host.delayMs), 0.5);
                for (qsizetype speaker = 1; speaker < levels.size(); ++speaker) {
                    const auto guest = Signal::measure(detection.arrivals[speaker], &detection.arrivals[0]);
                    QCOMPARE(guest.quality, Signal::Quality::Stable);
                    QCOMPARE_LT(std::abs(guest.delayMs - 1000 * late - 25 * speaker), 0.5);
                }
            }
        }
    }

    void doesNotTakeThePlayerForASilentGuest()
    {
        for (const double noise : { 0.0, 0.005 }) {
            const auto detection = recordLevels({ 1, 0, 0.8 }, noise);
            QCOMPARE(Signal::measure(detection.arrivals[0]).quality, Signal::Quality::Stable);
            QCOMPARE(Signal::measure(detection.arrivals[1], &detection.arrivals[0]).quality, Signal::Quality::NotHeard);
            QCOMPARE(Signal::measure(detection.arrivals[2], &detection.arrivals[0]).quality, Signal::Quality::Stable);
        }
    }

    // Something shades the player in the first round: only the room's
    // reflections come. It's as loud as it is, though its time can't be told.
    void measuresTheLoudnessOfABlurredStrike()
    {
        constexpr int rate = 48000;
        const Signal signal({ {}, {} }, 3);
        int blurred = 0;
        for (int room = 0; room < 8; ++room) {
            std::vector<float> samples(size_t((signal.duration() + 1) * rate));
            std::mt19937 random(room);
            const auto uniform = [&] { return double(random()) / double(std::mt19937::max()); };
            for (auto& sample : samples)
                sample = float(0.0005 * (uniform() - 0.5));
            const auto add = [&](qsizetype speaker, double time, double strength) {
                const auto first = size_t(time * rate);
                for (size_t frame = first; frame < first + size_t(Signal::chirpSeconds * rate); ++frame)
                    samples[frame] += float(strength * Signal::chirp(double(frame) / rate - time, speaker));
            };
            for (int round = 0; round < signal.rounds(); ++round) {
                add(1, signal.slot(1, round) + 0.2, 0.5);
                if (round)
                    add(0, signal.slot(0, round) + 0.01, 0.5);
            }
            for (int echo = 0; echo < 2000; ++echo) {
                const double after = 0.003 + 0.4 * uniform();
                add(0, signal.slot(0, 0) + 0.01 + after, 0.06 * std::exp(-after / 0.1) * (uniform() < 0.5 ? -1 : 1));
            }
            for (int completed = 1; completed <= signal.rounds(); ++completed) {
                const auto player = signal.detect(samples, rate, 0, {}, completed).arrivals[0];
                blurred += !player.delayMs[0];
                QCOMPARE_GT(player.signalDb[0].value_or(0), Signal::goodSignalDb);
            }
        }
        QVERIFY(blurred > 0);
    }

    // The last guest can't be heard, and the one before is so late that its
    // strikes come near the last one's slot.
    void doesNotTakeALateGuestForASilentOne()
    {
        for (const double late : { 0.38, 0.41, 0.6 }) {
            for (const auto& levels : { QList<double> { 1, 0.7, 0 }, { 0.3, 1, 0 } }) {
                const auto detection = recordLevels(levels, 0.02, late);
                const auto heard = Signal::measure(detection.arrivals[1], &detection.arrivals[0]);
                QCOMPARE(heard.quality, Signal::Quality::Stable);
                QCOMPARE_LT(std::abs(heard.delayMs - 1000 * late - 25), 0.5);
                for (int round = 0; round < 3; ++round)
                    QCOMPARE_LT(detection.arrivals[2].signalDb[round].value_or(0), 6.0);
            }
        }
    }

private:
    static Signal::Detection recordLevels(const QList<double>& levels, double noise, double late = 0)
    {
        const Signal signal(QList<Signal::Speaker>(levels.size()), 3);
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

        for (int round = 0; round < signal.rounds(); ++round) {
            for (qsizetype speaker = 0; speaker < levels.size(); ++speaker) {
                const double time = signal.slot(speaker, round) + start + (speaker ? late : 0.0) + 0.025 * speaker;
                const auto first = size_t(time * rate);
                const auto last = size_t((time + Signal::strikeSeconds + 0.039) * rate);
                const double strength = levels[speaker];
                for (size_t index = first; index < last; ++index) {
                    const double position = double(index) / rate - time;
                    samples[index] += strength * (signal.strike(position, speaker, round) + 0.31 * signal.strike(position - 0.039, speaker, round));
                }
            }
        }
        return signal.detect(samples, rate, start);
    }
};

QObject* makeCalibrationSignalTest() { return new CalibrationSignalTest; }

} // namespace Tests

#include "CalibrationSignalTest.moc"
