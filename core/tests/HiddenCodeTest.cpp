#include <QJsonArray>
#include <QTemporaryDir>
#include <QTest>
#include <QtEndian>

#include <algorithm>
#include <cmath>
#include <numbers>
#include <random>

#include "SyncCheck.h"
#include "SyncWindow.h"

namespace Tests {

using namespace WebRemote;

namespace {

constexpr int kRate = HiddenCode::rate;

// Chords and beats with a hiss of their own, differently in either channel.
QByteArray makeMusic(double seconds)
{
    std::mt19937 random(7);
    std::normal_distribution<double> noise(0, 1);
    QByteArray music(qsizetype(seconds * kRate) * 4, Qt::Uninitialized);
    double left = 0;
    double right = 0;
    for (qsizetype frame = 0; frame < music.size() / 4; ++frame) {
        const double time = double(frame) / kRate;
        const double beat = std::exp(-8 * std::fmod(time, 0.43));
        const double note = 220 * std::pow(2, std::floor(std::fmod(time * 1.7, 12)) / 12);
        double tone = 0;
        for (int partial = 1; partial < 12; ++partial)
            tone += std::sin(2 * std::numbers::pi * note * partial * time) / partial;
        left = 0.5 * left + noise(random) * (0.02 + 0.12 * beat);
        right = 0.5 * right + noise(random) * (0.02 + 0.12 * beat);
        qToLittleEndian(qint16(std::clamp(9000 * tone * 0.3 + 14000 * left, -32000.0, 32000.0)), music.data() + frame * 4);
        qToLittleEndian(qint16(std::clamp(9000 * tone * 0.2 + 14000 * right, -32000.0, 32000.0)), music.data() + frame * 4 + 2);
    }
    return music;
}

double loudness(const std::vector<float>& sound)
{
    double sum = 0;
    for (const float value : sound)
        sum += double(value) * value;
    return std::sqrt(sum / double(sound.size()));
}

} // namespace

class HiddenCodeTest : public QObject {
    Q_OBJECT

private slots:
    void isTheSameWhateverStretchIsAsked()
    {
        constexpr int margin = HiddenCode::margin;
        const auto music = HiddenCode::mixed(makeMusic(3), { 0.5, 0.5 });
        const auto part = [&](size_t from, size_t count) {
            return HiddenCode::make(3, qint64(from), std::span(music).subspan(from - margin, count + 2 * margin));
        };
        const auto whole = part(10000, 60000);
        const auto inside = part(23456, 7000);
        QCOMPARE(inside.size(), size_t(7000));
        for (size_t frame = 0; frame < inside.size(); ++frame)
            QVERIFY(std::abs(inside[frame] - whole[13456 + frame]) < 1e-4);
        const auto another = HiddenCode::make(4, 10000, std::span(music).subspan(10000 - margin, 60000 + 2 * margin));
        double both = 0;
        for (size_t frame = 0; frame < whole.size(); ++frame)
            both += double(whole[frame]) * another[frame];
        QVERIFY(std::abs(both) / double(whole.size()) < 0.05 * loudness(whole) * loudness(another));
    }

    void addsUpInTheSpeaker()
    {
        const auto music = makeMusic(2);
        for (const HiddenCode::Weights weights : { HiddenCode::Weights { 0.35, -0.245 }, { 0.5, 0.5 }, { 0, 1 } }) {
            const auto coded = HiddenCode::under(music, 2, HiddenCode::margin, weights, -10);
            const auto plain = music.mid(HiddenCode::margin * 4, coded.size());
            QCOMPARE(coded.size(), music.size() - 2 * HiddenCode::margin * 4);
            auto difference = HiddenCode::mixed(coded, weights);
            const auto before = HiddenCode::mixed(plain, weights);
            for (size_t frame = 0; frame < before.size(); ++frame)
                difference[frame] -= before[frame];
            const auto code = HiddenCode::make(2, HiddenCode::margin, HiddenCode::mixed(music, weights));
            QVERIFY(std::abs(loudness(difference) / loudness(code) - std::pow(10, -0.5)) < 0.03);
        }
    }

    void tellsHowLateEveryoneIs_data()
    {
        QTest::addColumn<double>("playerLoud");
        QTest::addColumn<double>("secondLate");
        QTest::addColumn<double>("thirdLate");
        QTest::addColumn<double>("thirdLoud");
        QTest::newRow("about together") << 1.0 << 35.2 << 28.0 << 1.0;
        // Its delay jumped: its music comes before all the rest, over it.
        QTest::newRow("loud and early") << 1.0 << 35.2 << -34.0 << 1.6;
        QTest::newRow("far behind") << 1.0 << 35.2 << 126.0 << 0.7;
        QTest::newRow("a browser without its correction") << 1.0 << 35.2 << 281.0 << 0.8;
        // The music's place is then where that one is, and the player far off.
        QTest::newRow("the loudest without its correction") << 1.0 << 35.2 << 221.0 << 3.0;
        QTest::newRow("everybody in another place") << 1.0 << -150.0 << 190.0 << 2.0;
        // It is where it should be, only not to be heard for the others.
        QTest::newRow("the player under one far off") << 0.04 << 35.2 << 341.0 << 1.0;
    }

    void tellsHowLateEveryoneIs()
    {
        QFETCH(double, playerLoud);
        QFETCH(double, secondLate);
        QFETCH(double, thirdLate);
        QFETCH(double, thirdLoud);
        // The second speaker's page speeds up on the way, the third is in
        // another place of the room, and the fourth isn't heard at all.
        constexpr double seconds = 16;
        SyncWindow window;
        window.tuning.seconds = seconds;
        window.startMs = 5'000'000;
        window.musicFirst = 20000;
        window.music = makeMusic(seconds + 3);
        const double from = window.startMs;
        const double frame = 20000 + 1.2 * kRate;
        const auto pace = [&](double shift, double rate) {
            return Pace({ { from - 1000, frame - 48000 + shift }, { from + 8000, frame + 8 * 48000 + shift },
                { from + 20000, frame + 8 * 48000 + shift + 12 * 48000 * rate } });
        };
        window.speakers = { { QString(), 0, { 0.5, 0.5 }, pace(0, 1) }, { "one", 1, { 1, 0 }, pace(100, 1.0002), 4.0 },
            { "two", 2, { 0.35, -0.245 }, pace(0, 1), std::nullopt, 2.0 }, { "three", 3, { 0, 1 }, pace(0, 1) } };
        window.speakers[1].anywhere = window.speakers[2].anywhere = true;
        const double late[] = { 31, secondLate, thirdLate, 0 };
        // The clocks aren't what the pages take them for.
        const double drift[] = { 20e-6, 160e-6, -210e-6, 0 };
        const double loud[] = { playerLoud, 0.8, thirdLoud, 0 };
        window.recording.resize(size_t(seconds * kRate));
        std::mt19937 random(5);
        std::normal_distribution<float> hiss(0, 0.002f);
        for (size_t index = 0; index < 3; ++index) {
            const auto& speaker = window.speakers[index];
            const auto coded = HiddenCode::mixed(HiddenCode::under(window.music, speaker.code,
                                                     window.musicFirst + HiddenCode::margin, speaker.weights, -14),
                speaker.weights);
            // The sound itself and the room after it.
            for (const auto& [after, strength] : { std::pair(0.0, 1.0), { 7.0, 0.5 }, { 19.0, 0.3 } }) {
                for (size_t sample = 0; sample < window.recording.size(); ++sample) {
                    const double at = speaker.pace.frameAt(from + double(sample) / 48 - late[index] - after
                                          - drift[index] * (double(sample) / 48 - seconds * 500))
                        - double(window.musicFirst + HiddenCode::margin);
                    const auto whole = size_t(at);
                    if (at >= 0 && whole + 1 < coded.size())
                        window.recording[sample] += float(0.4 * loud[index] * strength
                            * (coded[whole] + (at - double(whole)) * (coded[whole + 1] - coded[whole])));
                }
            }
        }
        for (auto& sample : window.recording)
            sample += hiss(random);

        const auto result = window.find();
        QCOMPARE(result.speakers.size(), size_t(4));
        for (const auto& one : result.speakers)
            qInfo() << one.lateMs << one.offMs << one.certainty << one.sure;
        qInfo() << result.arrivalMs << result.musicOutDb;
        for (size_t index = 0; index < 3; ++index) {
            QVERIFY(result.speakers[index].sure);
            QVERIFY(std::abs(result.speakers[index].lateMs - (late[index] - late[0])) < 0.5);
            QVERIFY(std::abs(result.speakers[index].driftPpm - drift[index] * 1e6) <= 30);
        }
        QVERIFY(std::abs(result.speakers[2].offMs - (thirdLate - late[0] - 2)) < 0.5);
        QVERIFY(!result.speakers[3].sure);
        QVERIFY(result.musicOutDb > 3);

        if (thirdLate != 28)
            return; // once is enough, it takes long
        QTemporaryDir directory;
        QCOMPARE(window.save(directory.filePath("kept")), QString());
        const auto again = SyncWindow::load(directory.filePath("kept"));
        QVERIFY(again);
        QCOMPARE(again->find().toJson(), result.toJson());
    }

    void aPageTellsHowItPlayed()
    {
        PlayedPace pace;
        // Its clock is off by an hour and wavers.
        const auto report = [&](int run, double second) {
            QJsonArray points;
            for (int step = 0; step < 8; ++step) {
                const double when = second + 0.5 + step * 0.25;
                points.append(QJsonArray { when, (when - 100) * 48100 });
            }
            const double waver = int(second) % 4 ? 0.4 : -0.4;
            return pace.add({ { "stream", "track" }, { "run", run },
                { "clock", QJsonArray { second, second * 1000 + 3'600'000 + waver } }, { "points", points } });
        };
        for (int second = 100; second < 140; second += 2)
            QVERIFY(report(1, second));
        const auto played = pace.between("track", 3'600'000 + 104'000, 3'600'000 + 134'000);
        QVERIFY(played);
        QVERIFY(std::abs(played->frameAt(3'600'000 + 120'000) - 20 * 48100) < 48);
        QVERIFY(!pace.between("another", 3'600'000 + 104'000, 3'600'000 + 134'000));
        QVERIFY(!pace.between("track", 3'600'000 + 104'000, 3'600'000 + 150'000));
        // Started anew in between.
        QVERIFY(report(2, 141));
        QVERIFY(!pace.between("track", 3'600'000 + 104'000, 3'600'000 + 134'000));
        QVERIFY(!pace.add({ { "stream", "track" }, { "run", 1 }, { "clock", "now" } }));
        QVERIFY(!pace.add({}));
    }

    void judgesWhatItHeard()
    {
        using Verdict = SyncTuning::Verdict;
        const SyncTuning tuning;
        QCOMPARE(tuning.judge(1, 8, std::nullopt), Verdict::InStep);
        QCOMPARE(tuning.judge(-5, 8, std::nullopt), Verdict::Off);
        QCOMPARE(tuning.judge(-14, 8, std::nullopt), Verdict::Doubtful);
        QCOMPARE(tuning.judge(-14, 8, -4.0), Verdict::Doubtful);
        QCOMPARE(tuning.judge(-14, 8, -12.0), Verdict::Off);
        QCOMPARE(tuning.judge(-14, 30, std::nullopt), Verdict::Off);
        QCOMPARE(tuning.judge(40, 30, std::nullopt), Verdict::Doubtful);
        QCOMPARE(tuning.judge(40, 30, 41.0), Verdict::Off);
        // An old phone, connected anew and drifting on.
        QCOMPARE(tuning.judge(51.4, 200, 47.9), Verdict::Off);
        // A browser opened anew, without its correction.
        QCOMPARE(tuning.judge(190, 30, std::nullopt), Verdict::Doubtful);
        QCOMPARE(tuning.judge(190, 30, 191.0), Verdict::Off);
        QCOMPARE(tuning.judge(368.5, 97, 379.5), Verdict::Off);
        QCOMPARE(tuning.judge(326, 88, 368.5), Verdict::Off);
        QCOMPARE(tuning.judge(368.5, 97, 250.0), Verdict::Doubtful);
        QCOMPARE(tuning.judge(700, 30, 700.0), Verdict::Doubtful);
        // The ear likes one a little late, but not an echo.
        QVERIFY(tuning.byEar(-15));
        QVERIFY(!tuning.byEar(343));
        QVERIFY(!tuning.byEar(-343));
    }

    void tellsWhoFellSilent()
    {
        using Found = SilenceWatch::Found;
        const SyncTuning tuning;
        SilenceWatch watch;
        const auto note = [&](double certainty, int volume = 60) {
            return watch.note("one", { 0, 0, certainty, 0, certainty >= tuning.search.sure }, volume, tuning);
        };
        // Never heard well: nothing to miss.
        QCOMPARE(note(5), Found::Unheard);
        QCOMPARE(note(9), Found::Heard);
        QCOMPARE(note(5), Found::Unheard);
        QCOMPARE(note(5), Found::Unheard);
        QCOMPARE(note(40), Found::Heard);
        QCOMPARE(note(7), Found::Unheard); // faint, but there
        QCOMPARE(note(5), Found::Lost);
        QCOMPARE(note(5), Found::Silent);
        QCOMPARE(note(5), Found::Silent);
        QCOMPARE(note(9), Found::Heard);
        QCOMPARE(note(5), Found::Lost);
        QCOMPARE(note(9), Found::Heard);
        QCOMPARE(note(5, 40), Found::Unheard); // turned down
        QCOMPARE(note(5, 40), Found::Unheard);
        watch.forget("one");
        QCOMPARE(note(5), Found::Unheard);
    }

    void isTunedByName()
    {
        SyncTuning tuning;
        tuning.apply({ { "levelDb", -12 }, { "sure", 9 }, { "correct", false }, { "nothing", 1 } });
        QCOMPARE(tuning.levelDb, -12.0);
        QCOMPARE(tuning.search.sure, 9.0);
        QVERIFY(!tuning.correct);
        QCOMPARE(tuning.seconds, SyncTuning().seconds);
        SyncTuning same;
        same.apply(tuning.toJson());
        QCOMPARE(same.toJson(), tuning.toJson());
    }
};

QObject* makeHiddenCodeTest() { return new HiddenCodeTest; }

} // namespace Tests

#include "HiddenCodeTest.moc"
