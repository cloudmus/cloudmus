#include "SyncWindow.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QSaveFile>

#include <algorithm>
#include <cmath>

namespace WebRemote {

namespace {

constexpr double kFramesPerMs = HiddenCode::rate / 1000.0;
constexpr int kMostPasses = 5;

// Names for the file and the command line; one list for both ways.
template <typename Tuning, typename Visit>
void eachNumber(Tuning& tuning, Visit&& visit)
{
    visit("levelDb", tuning.levelDb);
    visit("seconds", tuning.seconds);
    visit("everySeconds", tuning.everySeconds);
    visit("arrivalSeconds", tuning.arrivalSeconds);
    visit("smallestMs", tuning.smallestMs);
    visit("trustedMs", tuning.trustedMs);
    visit("clear", tuning.clear);
    visit("clearMs", tuning.clearMs);
    visit("agreeMs", tuning.agreeMs);
    visit("agreePart", tuning.agreePart);
    visit("largestMs", tuning.largestMs);
    visit("byEarMs", tuning.byEarMs);
    visit("farSeconds", tuning.farSeconds);
    visit("farSure", tuning.farSure);
    visit("reachSeconds", tuning.search.reachSeconds);
    visit("steadySeconds", tuning.search.steadySeconds);
    visit("echoSeconds", tuning.search.echoSeconds);
    visit("early", tuning.search.early);
    visit("clockPpm", tuning.search.clockPpm);
    visit("sure", tuning.search.sure);
}

double rounded(double value, int digits = 2)
{
    const double scale = std::pow(10, digits);
    return std::round(value * scale) / scale;
}

// The sound as it's heard at each moment of the recording.
std::vector<float> played(const std::vector<float>& sound, qint64 first, const Pace& pace, double startMs, size_t count)
{
    std::vector<float> result(count);
    const auto last = qint64(sound.size()) - 3;
    for (size_t sample = 0; sample < count; ++sample) {
        const double at = pace.frameAt(startMs + double(sample) / kFramesPerMs) - double(first);
        const double whole = std::floor(at);
        const auto index = qint64(whole);
        if (index < 1 || index > last)
            continue;
        const auto part = float(at - whole);
        const float* near = sound.data() + index;
        const float a = near[-1];
        const float b = near[0];
        const float c = near[1];
        const float d = near[2];
        result[sample]
            = b + part * (0.5f * (c - a) + part * (a - 2.5f * b + 2 * c - 0.5f * d + part * (0.5f * (d - a) + 1.5f * (b - c))));
    }
    return result;
}

// The same, by a clock that is off by so much and right in the middle.
Pace drifting(const Pace& pace, double middleMs, double ppm)
{
    auto points = pace.points();
    for (auto& point : points)
        point.ms += (point.ms - middleMs) * ppm * 1e-6;
    return Pace(std::move(points));
}

bool write(const QString& path, const char* data, qint64 bytes)
{
    QFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(data, bytes) == bytes && file.flush();
}

} // namespace

QJsonObject SyncTuning::toJson() const
{
    QJsonObject object { { "correct", correct }, { "takeMusicOut", search.takeMusicOut } };
    eachNumber(*this, [&](const char* name, double value) { object.insert(QLatin1String(name), value); });
    return object;
}

void SyncTuning::apply(const QJsonObject& changes)
{
    correct = changes.value("correct").toBool(correct);
    search.takeMusicOut = changes.value("takeMusicOut").toBool(search.takeMusicOut);
    eachNumber(*this, [&](const char* name, double& value) { value = changes.value(QLatin1String(name)).toDouble(value); });
    // What the search would choke on.
    levelDb = std::clamp(levelDb, -60.0, 0.0);
    seconds = std::clamp(seconds, 8.0, 120.0);
    arrivalSeconds = std::clamp(arrivalSeconds, 0.05, 2.0);
    search.reachSeconds = std::clamp(search.reachSeconds, 0.01, 0.5);
    farSeconds = std::clamp(farSeconds, 0.0, 0.8);
    search.steadySeconds = std::clamp(search.steadySeconds, 1.0, 60.0);
    search.echoSeconds = std::clamp(search.echoSeconds, 0.02, 0.4);
    search.early = std::clamp(search.early, 0.0, 0.2);
    search.clockPpm = std::clamp(search.clockPpm, 0.0, 500.0);
}

SyncTuning::Verdict SyncTuning::judge(double offMs, double certainty, std::optional<double> before) const
{
    const double off = std::abs(offMs);
    if (off < smallestMs)
        return Verdict::InStep;
    if (off > largestMs)
        return Verdict::Doubtful;
    const bool again = before && std::abs(*before - offMs) <= std::max(agreeMs, agreePart * off);
    return off <= trustedMs || (off <= clearMs && certainty >= clear) || again ? Verdict::Off : Verdict::Doubtful;
}

bool SyncTuning::byEar(double lateMs) const
{
    return std::abs(lateMs) <= byEarMs;
}

SyncWindow::Result SyncWindow::find() const
{
    Result result;
    result.speakers.resize(speakers.size());
    if (recording.empty() || speakers.empty()
        || std::any_of(speakers.begin(), speakers.end(), [](const Speaker& one) { return one.pace.empty(); }))
        return result;

    std::vector<std::vector<float>> sounds;
    std::vector<float> all(recording.size());
    for (const auto& speaker : speakers) {
        sounds.push_back(HiddenCode::mixed(music, speaker.weights));
        const auto heard = played(sounds.back(), musicFirst, speaker.pace, startMs, recording.size());
        for (size_t sample = 0; sample < all.size(); ++sample)
            all[sample] += heard[sample];
    }
    const double arrival = HiddenCodeSearch::arrival(recording, all, tuning.arrivalSeconds);
    result.arrivalMs = arrival * 1000;

    // Then by the clocks as they are heard to go, not as the pages tell them.
    const double from = startMs - result.arrivalMs;
    // One that plays well before the others keeps its music in the recording,
    // over everybody's code: only what comes about when it's expected is taken
    // out. So once such a one is found, all is done anew with it where it is.
    std::vector<double> moved(speakers.size());
    // Everybody may be in a place of their own, and the louder hide the others:
    // they are found one after another. Whose music it is that stands out far
    // off isn't known, so all that are missing are tried there; who turns out
    // not to be is looked for in its own place again, now without that music.
    std::vector<bool> settled(speakers.size());
    for (int pass = 1;; ++pass) {
        std::vector<double> starts;
        for (const double seconds : moved)
            starts.push_back(from - seconds * 1000);
        std::vector<std::vector<float>> believed;
        for (size_t index = 0; index < speakers.size(); ++index)
            believed.push_back(played(sounds[index], musicFirst, speakers[index].pace, starts[index], recording.size()));
        const auto drifts = HiddenCodeSearch::drifts(recording, believed, tuning.search);
        believed.clear();

        std::vector<HiddenCodeSearch::Speaker> wanted;
        for (size_t index = 0; index < speakers.size(); ++index) {
            const auto& speaker = speakers[index];
            const auto first = musicFirst + HiddenCode::margin;
            const auto code = HiddenCode::make(speaker.code, first, sounds[index]);
            const auto pace = drifting(speaker.pace, starts[index] + double(recording.size()) / kFramesPerMs / 2, drifts[index]);
            HiddenCodeSearch::Speaker made { played(sounds[index], musicFirst, pace, starts[index], recording.size()),
                played(code, first, pace, starts[index], recording.size()) };
            if (speaker.beforeMs)
                made.before = *speaker.beforeMs / 1000 + moved.front() - moved[index];
            wanted.push_back(std::move(made));
        }
        const auto found = HiddenCodeSearch::look(recording, wanted, tuning.search);
        if (pass < kMostPasses && !(tuning.search.stop && *tuning.search.stop)) {
            bool again = false;
            bool another = false;
            for (size_t index = 0; index < speakers.size(); ++index) {
                const auto& one = found.speakers[index];
                if (!one.sure)
                    continue;
                another = another || !settled[index];
                settled[index] = true;
                if (one.lateSeconds < -tuning.search.early / 2 || one.lateSeconds > tuning.search.echoSeconds / 2) {
                    moved[index] += one.lateSeconds;
                    again = true;
                }
            }
            // The player as well, whatever is asked: a louder speaker far off is
            // taken for the music's place, and then it's the player that is missing.
            for (size_t index = 0; index < speakers.size(); ++index) {
                if ((index && !speakers[index].anywhere) || settled[index])
                    continue;
                if (moved[index] != 0) {
                    moved[index] = 0;
                    again = again || another;
                    continue;
                }
                const auto far = HiddenCodeSearch::farOff(
                    found.rest, wanted[index].music, tuning.search.reachSeconds, tuning.farSeconds, tuning.search);
                if (far.certainty >= tuning.farSure) {
                    moved[index] = far.lateSeconds;
                    again = true;
                }
            }
            if (again)
                continue;
        }
        result.musicOutDb = found.musicOutDb;
        const double player = found.speakers.front().lateSeconds + moved.front();
        result.playerMs = result.arrivalMs + player * 1000;
        for (size_t index = 0; index < speakers.size(); ++index) {
            const auto& one = found.speakers[index];
            const double late = (one.lateSeconds + moved[index] - player) * 1000;
            result.speakers[index] = { late, late - speakers[index].targetMs, one.certainty, drifts[index] + one.driftPpm,
                one.sure && found.speakers.front().sure };
        }
        break;
    }
    return result;
}

QJsonObject SyncWindow::Result::toJson() const
{
    QJsonArray list;
    for (const auto& one : speakers)
        list.append(QJsonObject { { "lateMs", rounded(one.lateMs) }, { "offMs", rounded(one.offMs) },
            { "certainty", rounded(one.certainty) }, { "driftPpm", one.driftPpm }, { "sure", one.sure } });
    return { { "speakers", list }, { "arrivalMs", rounded(arrivalMs) }, { "playerMs", rounded(playerMs) }, { "musicOutDb", rounded(musicOutDb) } };
}

bool SyncWindow::saveJson(const QString& path, const QJsonObject& object)
{
    QSaveFile file(path);
    return file.open(QIODevice::WriteOnly) && file.write(QJsonDocument(object).toJson()) > 0 && file.commit();
}

QJsonObject SyncWindow::loadJson(const QString& path)
{
    QFile file(path);
    return file.open(QIODevice::ReadOnly) ? QJsonDocument::fromJson(file.readAll()).object() : QJsonObject();
}

QString SyncWindow::save(const QString& directory) const
{
    const QDir folder(directory);
    QJsonArray list;
    for (const auto& speaker : speakers) {
        QJsonArray points;
        for (const auto& point : speaker.pace.points())
            points.append(QJsonArray { point.ms, point.frame });
        QJsonObject one { { "id", speaker.id }, { "code", speaker.code },
            { "weights", QJsonArray { speaker.weights[0], speaker.weights[1] } }, { "targetMs", speaker.targetMs },
            { "pace", points } };
        if (speaker.beforeMs)
            one.insert("beforeMs", *speaker.beforeMs);
        if (speaker.anywhere)
            one.insert("anywhere", true);
        list.append(one);
    }
    const QJsonObject about { { "startMs", startMs }, { "musicFirst", musicFirst }, { "speakers", list },
        { "tuning", tuning.toJson() } };
    if (!folder.mkpath(QStringLiteral("."))
        || !write(folder.filePath("recording.f32"), reinterpret_cast<const char*>(recording.data()),
            qint64(recording.size() * sizeof(float)))
        || !write(folder.filePath("music.s16"), music.constData(), music.size())
        || !saveJson(folder.filePath("window.json"), about))
        return QStringLiteral("can't write to ") + directory;
    return { };
}

std::optional<SyncWindow> SyncWindow::load(const QString& directory)
{
    const QDir folder(directory);
    const auto about = loadJson(folder.filePath("window.json"));
    QFile sound(folder.filePath("recording.f32"));
    QFile music(folder.filePath("music.s16"));
    if (about.isEmpty() || !sound.open(QIODevice::ReadOnly) || !music.open(QIODevice::ReadOnly))
        return std::nullopt;
    SyncWindow window;
    window.tuning.apply(about.value("tuning").toObject());
    window.recording.resize(size_t(sound.size()) / sizeof(float));
    const auto bytes = qint64(window.recording.size() * sizeof(float));
    if (sound.read(reinterpret_cast<char*>(window.recording.data()), bytes) != bytes)
        return std::nullopt;
    window.startMs = about.value("startMs").toDouble();
    window.musicFirst = about.value("musicFirst").toInteger();
    window.music = music.readAll();
    const auto list = about.value("speakers").toArray();
    for (const auto& value : list) {
        const auto one = value.toObject();
        const auto weights = one.value("weights").toArray();
        std::vector<Pace::Point> points;
        const auto pace = one.value("pace").toArray();
        for (const auto& point : pace)
            points.push_back({ point.toArray().at(0).toDouble(), point.toArray().at(1).toDouble() });
        Speaker speaker { one.value("id").toString(), one.value("code").toInt(),
            { weights.at(0).toDouble(), weights.at(1).toDouble() }, Pace(std::move(points)) };
        if (one.contains("beforeMs"))
            speaker.beforeMs = one.value("beforeMs").toDouble();
        speaker.targetMs = one.value("targetMs").toDouble();
        speaker.anywhere = one.value("anywhere").toBool();
        window.speakers.push_back(std::move(speaker));
    }
    return window.speakers.empty() ? std::nullopt : std::optional(std::move(window));
}

} // namespace WebRemote
