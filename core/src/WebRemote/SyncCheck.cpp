#include "SyncCheck.h"

#include <QDateTime>
#include <QDir>
#include <QJsonDocument>
#include <QLoggingCategory>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <utility>

#include "PcmDecoder.h"

Q_LOGGING_CATEGORY(lcSyncCheck, "cloudmus.synccheck")

namespace WebRemote {

using namespace std::chrono_literals;

namespace {

constexpr int kTickMs = 100;
// With nothing to check there's no hurry, and a phone's battery to spare.
constexpr int kIdleTickMs = 1000;
constexpr int kReadingMs = 10; // as the music's is read
constexpr int kRate = HiddenCode::rate;
// A guest has fetched so much ahead, without a code or with another one.
constexpr auto kSettling = 9s;
constexpr auto kGathering = 3s;
constexpr auto kRetry = 5s;
constexpr double kEdgeSeconds = 2;
// The player's code: how far ahead it's written and in what pieces, how near
// to the music it has to be to hide under it, and to try again.
constexpr double kWrittenAheadSeconds = 8;
constexpr double kPieceSeconds = 2;
constexpr double kNearSeconds = 0.015;
constexpr double kLongestLeadSeconds = 3;
constexpr auto kSeekSettling = 1500ms;
constexpr auto kSeekEvery = 2500ms;
constexpr qsizetype kKeptWindows = 30;
// A larger change makes a page start its sound anew.
constexpr double kSmoothMs = 25;
// Chance alone gives about so much; over it something is there, if faint.
constexpr double kNothingHeard = 6.5;
constexpr double kTurnedDown = 0.85;
// A speaker that isn't made out is looked for far off so many times in a row.
constexpr int kFarSearches = 3;
// So much music without a check, and something is in its way.
constexpr int kDelayedTicks = 150'000 / kTickMs;

double milliseconds(SyncCheck::Clock::time_point time)
{
    return std::chrono::duration<double, std::milli>(time.time_since_epoch()).count();
}

// With silence around the track.
QByteArray soundOf(Playback::PcmDecoder& decoder, qint64 first, qint64 frames)
{
    constexpr auto bytes = Playback::PcmDecoder::bytesPerFrame;
    const qint64 before = std::clamp(-first, qint64(0), frames);
    QByteArray sound(before * bytes, char(0));
    if (frames > before)
        sound += decoder.readFrames(first + before, frames - before);
    return sound.leftJustified(frames * bytes, char(0), true);
}

} // namespace

SilenceWatch::Found SilenceWatch::note(
    const QString& speaker, const SyncWindow::Found& found, int volume, const SyncTuning& tuning)
{
    const auto known = known_.find(speaker);
    if (found.sure) {
        if (known != known_.end())
            *known = { volume };
        else if (found.certainty >= tuning.clear)
            known_.insert(speaker, { volume });
        return Found::Heard;
    }
    if (known == known_.end() || found.certainty >= kNothingHeard || volume < known->volume * kTurnedDown)
        return Found::Unheard;
    return ++known->missed == 1 ? Found::Lost : Found::Silent;
}

SyncCheck::SyncCheck(Playback::AudioPlayer& player, Surroundings surroundings)
    : player_(player)
    , surroundings_(std::move(surroundings))
{
    if (const auto directory = qEnvironmentVariable("CLOUDMUS_CALIBRATION_DIR"); !directory.isEmpty())
        directory_ = QDir(directory).filePath(QStringLiteral("sync"));
    timer_.setInterval(kTickMs);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, &SyncCheck::tick);
    readingTimer_.setInterval(kReadingMs);
    readingTimer_.setTimerType(Qt::PreciseTimer);
    connect(&readingTimer_, &QTimer::timeout, this, &SyncCheck::readSide);
}

SyncCheck::~SyncCheck()
{
    interrupt();
    leaving_ = true;
    if (looking_.valid())
        looking_.wait();
}

void SyncCheck::setOn(bool on)
{
    if (on_ == on)
        return;
    on_ = on;
    if (on) {
        readTuning();
        scenery_.clear();
        nextAt_ = { };
        playedTicks_ = 0;
        setIdle(false);
        setStatus(QStringLiteral("waiting"));
    } else {
        interrupt();
        timer_.stop();
        readingTimer_.stop();
        listened_.reset();
        side_.reset();
        sideStream_.clear();
        paces_.clear();
        doubted_.clear();
        missed_.clear();
        silence_.clear();
        status_.clear();
        setStatus(QStringLiteral("off"));
    }
    qCInfo(lcSyncCheck) << "checking under the music" << on << "code dB" << tuning_.levelDb;
    emit toggled();
}

int SyncCheck::codeOf(const QString& client)
{
    const auto known = codes_.constFind(client);
    return known != codes_.cend() ? *known : *codes_.insert(client, int(codes_.size()) + 1);
}

bool SyncCheck::addPace(const QString& client, const QJsonObject& report)
{
    return !on_ || paces_[client].add(report);
}

void SyncCheck::interrupt()
{
    if (phase_ != Phase::Listening)
        return;
    if (auto* microphone = surroundings_.microphone())
        microphone->stop();
    phase_ = Phase::Waiting;
    setLevel(std::nullopt);
    again(kRetry);
}

void SyncCheck::setIdle(bool idle)
{
    timer_.start(idle ? kIdleTickMs : kTickMs);
    if (idle)
        readingTimer_.stop();
    else
        readingTimer_.start();
}

void SyncCheck::setLevel(std::optional<float> peak)
{
    const double before = meter_.level();
    if (peak)
        meter_.add(*peak);
    else
        meter_.reset();
    if (meter_.level() != before)
        emit levelChanged();
}

// What was heard till now can't be used, though what is being looked into can.
void SyncCheck::dropWindow()
{
    interrupt();
    if (phase_ == Phase::Gathering)
        phase_ = Phase::Waiting;
}

void SyncCheck::trustEar(const QString& client)
{
    targets_.insert(client, std::nullopt);
    before_.remove(client);
    doubted_.remove(client);
}

void SyncCheck::trustEarForAll()
{
    for (auto iter = codes_.cbegin(); iter != codes_.cend(); ++iter)
        trustEar(iter.key());
}

void SyncCheck::trustCalibration()
{
    targets_.clear();
    before_.clear();
    doubted_.clear();
}

void SyncCheck::forget(const QString& client)
{
    paces_.remove(client);
    doubted_.remove(client);
    silence_.forget(client);
    missed_.remove(client);
    before_.remove(client); // it comes back with another delay
    auto speakers = status_.value("speakers").toMap();
    if (speakers.remove(client)) {
        status_.insert("speakers", speakers);
        emit statusChanged();
    }
}

void SyncCheck::again(Clock::duration after) { nextAt_ = Clock::now() + after; }

void SyncCheck::setStatus(const QString& state, const QString& error)
{
    auto status = status_;
    status.insert("state", state);
    status.insert("error", error);
    if (status_ == status)
        return;
    status_ = std::move(status);
    emit statusChanged();
}

// Read before every stretch, so that it can be changed while the music plays.
void SyncCheck::readTuning()
{
    if (directory_.isEmpty())
        return;
    const auto path = QDir(directory_).filePath(QStringLiteral("tuning.json"));
    if (!QFile::exists(path)) {
        QDir().mkpath(directory_);
        // Not the defaults: they would stay when those change.
        SyncWindow::saveJson(path, { });
        return;
    }
    const auto before = tuning_.toJson();
    tuning_.apply(SyncWindow::loadJson(path));
    if (tuning_.toJson() == before)
        return;
    qCInfo(lcSyncCheck).noquote() << "tuned:" << QJsonDocument(tuning_.toJson()).toJson(QJsonDocument::Compact);
    if (tuning_.levelDb != before.value("levelDb").toDouble()) {
        scenery_.clear();
        writtenFrom_ = writtenTo_ = 0;
        emit codesChanged();
    }
}

void SyncCheck::tick()
{
    const auto now = Clock::now();
    if (phase_ == Phase::Looking && looking_.wait_for(0s) == std::future_status::ready) {
        phase_ = Phase::Waiting;
        again(apply(looking_.get()) ? std::chrono::duration_cast<Clock::duration>(kRetry)
                                   : std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(
                                         std::max(5.0, tuning_.everySeconds - tuning_.seconds))));
    }
    auto scene = surroundings_.scene();
    if (scene && scene->guests.isEmpty())
        scene.reset();
    if (!scene) {
        dropWindow();
        scenery_.clear();
        silenceCode();
        setStatus(QStringLiteral("waiting"));
        if (readingTimer_.isActive())
            setIdle(true);
        return;
    }
    if (!readingTimer_.isActive())
        setIdle(false);
    if (++playedTicks_ == kDelayedTicks) {
        qCInfo(lcSyncCheck) << "no check for long, code in place" << bool(sideAligned_) << "of s"
                            << double(scene->totalFrames) / kRate;
        status_.insert("delayed", true);
        emit statusChanged();
    }
    playCode(*scene);
    alignCode(*scene, now);

    QString scenery = scene->stream + QLatin1Char('|') + QString::number(scene->weights[0]) + QLatin1Char('|')
        + QString::number(scene->weights[1]);
    for (const auto& guest : std::as_const(scene->guests))
        scenery += QLatin1Char('|') + guest.id + QString::number(guest.weights[0]) + QLatin1Char('|')
            + QString::number(guest.weights[1]);
    if (scenery != scenery_) {
        scenery_ = scenery;
        steadySince_ = now;
        dropWindow();
    }

    const double position = scene->anchor.positionAt(now);
    switch (phase_) {
    case Phase::Waiting: {
        const double left = double(scene->totalFrames) / kRate - position;
        if (now - steadySince_ >= kSettling && now >= nextAt_ && sideAligned_ && now - *sideAligned_ >= 2s
            && position > kEdgeSeconds && left > tuning_.seconds + kEdgeSeconds)
            startListening(*scene, now);
        else if (status_.value("state") != QLatin1String("waiting"))
            setStatus(QStringLiteral("waiting"), status_.value("error").toString());
        break;
    }
    case Phase::Listening: {
        auto* microphone = surroundings_.microphone();
        if (!microphone || !sideAligned_ || microphone->interrupted()) {
            qCInfo(lcSyncCheck) << "listening broken off, code in place" << bool(sideAligned_);
            interrupt();
            break;
        }
        setLevel(microphone->takePeak());
        if (now - listenedSince_ < std::chrono::duration<double>(tuning_.seconds))
            break;
        recording_ = microphone->stop();
        setLevel(std::nullopt);
        phase_ = Phase::Gathering;
        setStatus(QStringLiteral("looking"));
        listenedSince_ = now;
        break;
    }
    case Phase::Gathering:
        if (now - listenedSince_ >= kGathering)
            look(*scene);
        break;
    case Phase::Looking:
        break;
    }
}

void SyncCheck::silenceCode()
{
    if (side_)
        side_->setPaused(true);
    sideAligned_.reset();
    sideReadings_.clear();
    sideTimeline_.discontinuity();
    sideSought_ = { };
}

void SyncCheck::writeCode(const Scene& scene, qint64 from, qint64 to)
{
    constexpr int margin = HiddenCode::margin;
    const auto sound = soundOf(*scene.decoder, from - margin, to - from + 2 * margin);
    // Under silence in place of the music, that is by itself.
    const auto code = HiddenCode::make(0, from, HiddenCode::mixed(sound, scene.weights));
    const double gain = 32768 * std::pow(10, tuning_.levelDb / 20);
    std::vector<qint16> stereo(code.size() * 2);
    for (size_t frame = 0; frame < code.size(); ++frame) {
        const double value = std::clamp(gain * code[frame], -32768.0, 32767.0);
        stereo[2 * frame] = stereo[2 * frame + 1] = qint16(std::lround(value));
    }
    side_->write(from, QByteArray(reinterpret_cast<const char*>(stereo.data()), qsizetype(stereo.size() * sizeof(qint16))));
}

void SyncCheck::playCode(const Scene& scene)
{
    if (!side_)
        side_ = player_.sideStream();
    const double position = scene.anchor.positionAt(Clock::now());
    const auto at = qint64(position * kRate);
    const bool another = sideStream_ != scene.stream;
    if (another) {
        if (!side_->open(scene.totalFrames, position + sideLead_))
            return;
        sideStream_ = scene.stream;
        side_->setVolume(0);
        sideSought_ = Clock::now();
        sideAligned_.reset();
        sideReadings_.clear();
        sideTimeline_.discontinuity();
    }
    if (another || sideWeights_ != scene.weights || at < writtenFrom_ || at > writtenTo_) {
        sideWeights_ = scene.weights;
        writtenFrom_ = writtenTo_ = std::max(qint64(0), at - kRate / 2);
    }
    const auto end = std::min(scene.totalFrames, at + qint64(kWrittenAheadSeconds * kRate));
    // A piece at a time after the first: this is the thread of the interface.
    for (int piece = 0; piece < (another ? 4 : 1) && writtenTo_ < end; ++piece) {
        const auto to = std::min(scene.totalFrames, writtenTo_ + qint64(kPieceSeconds * kRate));
        writeCode(scene, writtenTo_, to);
        writtenTo_ = to;
    }
    side_->setPaused(false);
}

void SyncCheck::readSide()
{
    if (!side_ || Clock::now() - sideSought_ < kSeekSettling)
        return;
    if (const auto reading = side_->position())
        sideTimeline_.observe(*reading);
}

void SyncCheck::alignCode(const Scene& scene, Clock::time_point now)
{
    const auto& side = sideTimeline_.anchor();
    if (!side)
        return;
    const double ahead = side->positionAt(now) - scene.anchor.positionAt(now);
    if (std::abs(ahead) > kNearSeconds && (!sideAligned_ || std::abs(ahead) > 2 * kNearSeconds)) {
        // Out of its place it would be heard.
        side_->setVolume(0);
        sideAligned_.reset();
        sideReadings_.clear();
        if (now - sideSought_ < kSeekEvery)
            return;
        // Further off, the music was wound on, which tells nothing of it.
        if (std::abs(ahead) < kLongestLeadSeconds)
            sideLead_ = std::clamp(sideLead_ - ahead, -kLongestLeadSeconds, kLongestLeadSeconds);
        qCDebug(lcSyncCheck) << "the player's code is ahead by s" << ahead << "next lead" << sideLead_;
        side_->seek(scene.anchor.positionAt(now) + sideLead_);
        sideTimeline_.discontinuity();
        sideSought_ = now;
        return;
    }
    if (!sideAligned_) {
        qCInfo(lcSyncCheck) << "the player's code is in place, ms off" << ahead * 1000;
        sideAligned_ = now;
    }
    side_->setVolume(player_.outputVolume());
    sideReadings_.push_back({ milliseconds(now), side->positionAt(now) * kRate });
    const double kept = sideReadings_.back().ms - (tuning_.seconds + 20) * 1000;
    if (sideReadings_.front().ms < kept - 10'000)
        std::erase_if(sideReadings_, [kept](const Pace::Point& one) { return one.ms < kept; });
}

void SyncCheck::startListening(const Scene& scene, Clock::time_point now)
{
    readTuning();
    if (scenery_.isEmpty())
        return;
    auto* microphone = surroundings_.microphone();
    const QString error
        = microphone ? microphone->start(microphone_, tuning_.seconds + 3) : QStringLiteral("no_microphone");
    if (!error.isEmpty()) {
        qCInfo(lcSyncCheck) << "can't listen:" << error;
        setStatus(QStringLiteral("waiting"), error);
        // Back on the screen it may at any moment.
        again(error == u"in_background" ? std::chrono::duration_cast<Clock::duration>(kRetry) : 30s);
        return;
    }
    listenedSince_ = now;
    phase_ = Phase::Listening;
    setStatus(QStringLiteral("listening"));
    qCDebug(lcSyncCheck) << "listening from s" << scene.anchor.positionAt(now);
}

void SyncCheck::look(const Scene& scene)
{
    phase_ = Phase::Waiting;
    auto recording = std::exchange(recording_, { });
    const double startMs = milliseconds(recording.firstSample);
    const double endMs = startMs + double(recording.samples.size()) * 1000 / kRate;
    std::vector<Pace::Point> readings;
    for (const auto& reading : sideReadings_) {
        if (reading.ms > startMs - 5000 && reading.ms < endMs + 5000)
            readings.push_back(reading);
    }
    const auto own = ClockLine::through(readings, kRate / 1000.0);
    if (recording.interrupted || recording.sampleRate != kRate || recording.samples.empty() || !own
        || readings.front().ms > startMs || readings.back().ms < endMs) {
        qCInfo(lcSyncCheck) << "nothing to go by: interrupted" << recording.interrupted << "rate" << recording.sampleRate
                            << "samples" << recording.samples.size() << "readings" << readings.size();
        again(kRetry);
        return;
    }
    Listened listened;
    auto& window = listened.window;
    window.tuning = tuning_;
    window.startMs = startMs;
    window.speakers.push_back({ QString(), 0, scene.weights,
        Pace({ { startMs, (*own)(startMs) }, { endMs, (*own)(endMs) } }) });
    for (const auto& guest : scene.guests) {
        // It's believed to be heard then, with the correction that makes up for
        // where the belief is wrong; its place's delay comes after the page.
        const double shift = guest.offsetMs - scene.offsetMs - std::max(guest.delayMs, 0.0);
        const auto pace = paces_[guest.id].between(scene.stream, startMs + shift, endMs + shift);
        if (!pace) {
            qCInfo(lcSyncCheck) << "didn't play on, or didn't tell:" << guest.id.left(6);
            listened.broken.append(guest.id);
            continue;
        }
        auto points = pace->points();
        for (auto& point : points)
            point.ms -= shift;
        const auto before = before_.constFind(guest.id);
        window.speakers.push_back({ guest.id, codeOf(guest.id), guest.weights, Pace(std::move(points)),
            before != before_.cend() ? std::optional(*before) : std::nullopt,
            targets_.value(guest.id, 0.0).value_or(0), missed_.value(guest.id) < kFarSearches });
        listened.guests.append(guest);
    }
    if (listened.guests.isEmpty()) {
        again(kRetry);
        return;
    }
    double first = window.speakers.front().pace.frameAt(startMs);
    double last = first;
    for (const auto& speaker : window.speakers) {
        first = std::min(first, speaker.pace.frameAt(startMs));
        last = std::max(last, speaker.pace.frameAt(endMs));
    }
    const auto around = qint64((tuning_.arrivalSeconds + 0.5) * kRate) + HiddenCode::margin;
    window.musicFirst = qint64(first) - around;
    window.music = soundOf(*scene.decoder, window.musicFirst, qint64(last) + around - window.musicFirst);
    window.recording = std::move(recording.samples);
    listened.folder = makeFolder();
    qCDebug(lcSyncCheck) << "the player's code against its music, ms off"
                         << (*own)(endMs) / kRate * 1000 - scene.anchor.positionAt(recording.firstSample) * 1000 - (endMs - startMs);
    listened_ = std::move(listened);
    listened_->window.tuning.search.stop = &leaving_;
    looking_ = std::async(std::launch::async, [window = listened_->window, folder = listened_->folder] {
        if (!folder.isEmpty()) {
            if (const auto error = window.save(folder); !error.isEmpty())
                qCWarning(lcSyncCheck).noquote() << error;
        }
        const auto result = window.find();
        if (!folder.isEmpty())
            SyncWindow::saveJson(QDir(folder).filePath(QStringLiteral("result.json")), result.toJson());
        return result;
    });
    // Saved by now or on its way; only what the result is applied by is needed.
    listened_->window.recording = { };
    listened_->window.music = { };
    phase_ = Phase::Looking;
}

bool SyncCheck::apply(const SyncWindow::Result& result)
{
    const auto listened = std::exchange(listened_, std::nullopt);
    if (!on_ || !listened || result.speakers.size() != listened->window.speakers.size())
        return false;
    const auto scene = surroundings_.scene();
    QVariantMap speakers;
    const auto describe = [&](size_t index, const char* verdict, double corrected = 0) {
        const auto& found = result.speakers[index];
        const auto& id = listened->window.speakers[index].id;
        qCInfo(lcSyncCheck).noquote() << (id.isEmpty() ? QStringLiteral("player") : id.left(6)) << "late ms" << found.lateMs
                                      << "off ms" << found.offMs << "certainty" << found.certainty << "drift ppm"
                                      << found.driftPpm << (found.sure ? "sure" : "unsure") << verdict << "corrected ms" << corrected;
        speakers.insert(id,
            QVariantMap { { "found", QString::fromLatin1(verdict) }, { "offMs", found.offMs },
                { "correctedMs", corrected } });
    };
    qCInfo(lcSyncCheck).noquote() << "checked: music heard after ms" << result.arrivalMs << "taken out dB"
                                  << result.musicOutDb << "player after ms" << result.playerMs << listened->folder;
    const bool playerHeard = result.speakers.front().sure;
    describe(0, playerHeard ? "in_step" : "unheard");
    const bool clearly = result.speakers.front().certainty >= listened->window.tuning.clear;
    bool soon = false;
    const auto& tuning = listened->window.tuning;
    for (size_t index = 1; index < result.speakers.size(); ++index) {
        const auto& found = result.speakers[index];
        const auto& guest = listened->guests[qsizetype(index) - 1];
        // Looked for all over the place, until it's clear that it isn't there.
        if (found.sure)
            missed_.remove(guest.id);
        else if (playerHeard)
            ++missed_[guest.id];
        // In a quiet passage or a far microphone everyone is hard to make out:
        // that one is silent shows only when the player is clearly heard.
        const auto silence = found.sure || clearly ? silence_.note(guest.id, found, guest.volume, tuning) : SilenceWatch::Found::Unheard;
        if (silence != SilenceWatch::Found::Heard) {
            soon = soon || silence == SilenceWatch::Found::Lost;
            describe(index, silence == SilenceWatch::Found::Silent ? "silent" : "unheard");
            continue;
        }
        const auto now = scene ? std::find_if(scene->guests.cbegin(), scene->guests.cend(),
                                     [&](const Guest& one) { return one.id == guest.id; })
                               : QList<Guest>::const_iterator();
        // Gone, or set by hand meanwhile.
        const bool same = scene && now != scene->guests.cend() && now->weights == guest.weights
            && now->offsetMs == guest.offsetMs && now->delayMs == guest.delayMs;
        if (!same) {
            describe(index, "in_step");
            continue;
        }
        const auto target = targets_.constFind(guest.id);
        if (target != targets_.cend() && !target->has_value()) {
            if (tuning.byEar(found.lateMs)) {
                targets_.insert(guest.id, found.lateMs);
                before_.insert(guest.id, found.lateMs);
                qCInfo(lcSyncCheck) << "set by ear, kept so:" << guest.id.left(6) << found.lateMs;
                describe(index, "in_step");
                continue;
            }
            qCInfo(lcSyncCheck) << "set by hand, but out of step:" << guest.id.left(6) << found.lateMs;
            targets_.erase(target);
        }
        using Verdict = SyncTuning::Verdict;
        const auto doubted = doubted_.constFind(guest.id);
        const bool first = doubted == doubted_.cend();
        const auto verdict
            = tuning.judge(found.offMs, found.certainty, first ? std::nullopt : std::optional(*doubted));
        const double corrected = verdict == Verdict::Off && tuning.correct ? -found.offMs : 0;
        if (verdict == Verdict::Doubtful) {
            doubted_.insert(guest.id, found.offMs);
            // Not over and over: it may stay so.
            soon = soon || first;
        } else {
            doubted_.remove(guest.id);
            before_.insert(guest.id, found.lateMs + corrected);
        }
        describe(index, verdict == Verdict::InStep ? "in_step" : corrected != 0 ? "corrected" : "doubtful", corrected);
        if (corrected == 0)
            continue;
        if (std::abs(corrected) > kSmoothMs)
            scenery_.clear();
        emit this->corrected(guest.id, guest.offsetMs + corrected);
    }
    for (const auto& id : listened->broken)
        speakers.insert(id, QVariantMap { { "found", "broken" } });
    playedTicks_ = 0;
    status_.insert("delayed", false);
    status_.insert("speakers", speakers);
    status_.insert("checkedAt", QDateTime::currentDateTime());
    status_.insert("error", QString());
    emit statusChanged();
    return soon;
}

QString SyncCheck::makeFolder() const
{
    if (directory_.isEmpty())
        return { };
    const QDir folder(directory_);
    auto kept = folder.entryList({ QStringLiteral("20*-*") }, QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    while (kept.size() >= kKeptWindows)
        QDir(folder.filePath(kept.takeFirst())).removeRecursively();
    return folder.filePath(QDateTime::currentDateTime().toString(QStringLiteral("yyyyMMdd-HHmmss")));
}

} // namespace WebRemote
