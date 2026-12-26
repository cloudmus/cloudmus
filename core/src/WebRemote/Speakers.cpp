#include "Speakers.h"

#include <QDir>
#include <QJsonArray>
#include <QLoggingCategory>
#include <QVariantMap>
#ifdef Q_OS_MACOS
#include <QCoreApplication>
#include <QPermissions>
#endif

#include <algorithm>
#include <cmath>
#include <utility>

#include "Key.h"
#include "PcmDecoder.h"
#include "StreamDownload.h"

namespace WebRemote {

namespace {
Q_LOGGING_CATEGORY(lcSpeakers, "cloudmus.webremote.speakers")

using namespace std::chrono_literals;
constexpr auto kPreviousLifetime = 3s;
constexpr auto kAnchorRefresh = 3s;
// Some 9 s of them.
constexpr size_t kStartReadings = 900;
constexpr auto kReplacementPoll = 250ms;
constexpr double kAnchorErrorSeconds = 0.0005;
constexpr auto kCalibrationStartup = 4s;
constexpr auto kTrackPoll = 100ms;
constexpr auto kTrackWait = 15s;
// The test chirp is already quieter than music. A low master must not
// leave it below the noise floor on otherwise audible speakers.
constexpr int kCalibrationMinimumVolume = 60;
// An offset change flushes the browser's buffered audio. Leave time to
// refill it and reach a Bluetooth output before trusting the next round.
constexpr double kOffsetSettlingSeconds = 1.0;
// What the player has queued for its own output, Bluetooth included.
constexpr double kVolumeSettlingSeconds = 0.5;
// The guests have a new stream to fetch before the chord.
constexpr double kChordLeadSeconds = 1.5;
// The outputs' latency, and the ends of the chord in the room.
constexpr double kChordRestSeconds = 0.4;
// The microphone's meter: its lowest level and how fast it falls back.
constexpr double kMeterFloorDb = -60;
constexpr double kMeterFall = 0.12;
// Even a quiet room gives more than this; a muted microphone, nothing.
constexpr float kSilentPeak = 1e-4f;
constexpr auto kSilentAfter = 1500ms;
constexpr int kMasterVolumeIntervalMs = 50;

SpeakerPlace mono(
    const char* id, const char* name, double l, double r, int highpass = 0, int lowpass = 0, int delay = 0)
{
    return { id, name, { { l, r }, { l, r }, highpass, lowpass }, delay };
}

QJsonObject recipe(const SpeakerPlace& place, int master, int trim)
{
    // mpv cubes its volume fraction before applying the amplitude gain.
    const double gain = speakerVolumeGain(master) * speakerVolumeGain(trim);
    QJsonObject object {
        { "left", QJsonArray { gain * place.mix.left[0], gain * place.mix.left[1] } },
        { "right", QJsonArray { gain * place.mix.right[0], gain * place.mix.right[1] } },
        { "delayMs", place.delayMs },
    };
    if (place.mix.highpassHz)
        object.insert("highpassHz", place.mix.highpassHz);
    if (place.mix.lowpassHz)
        object.insert("lowpassHz", place.mix.lowpassHz);
    return object;
}
} // namespace

const std::array<SpeakerPlace, 9>& speakerPlaces()
{
    // Absolute gains sum to at most unity in each output channel. Both
    // outputs carry the same mix for a speaker that folds them to mono.
    static const std::array<SpeakerPlace, 9> places {
        mono("frontLeft", "Front left", 1, 0),
        mono("center", "Center", 0.35, 0.35),
        mono("frontRight", "Front right", 0, 1),
        mono("front", "Front", 0.5, 0.5),
        SpeakerPlace { "stereo", "Stereo", { { 1, 0 }, { 0, 1 } } },
        mono("subwoofer", "Subwoofer", 0.5, 0.5, 0, 120),
        mono("rearLeft", "Rear left", 0.35, -0.245, 150, 0, 15),
        mono("rear", "Rear", 0.3, -0.3, 150, 0, 15),
        mono("rearRight", "Rear right", -0.245, 0.35, 150, 0, 15),
    };
    return places;
}

const SpeakerPlace* speakerPlace(const QString& id)
{
    const auto& places = speakerPlaces();
    const auto found
        = std::ranges::find_if(places, [&](const SpeakerPlace& place) { return id == QLatin1String(place.id); });
    return found == places.end() ? nullptr : &*found;
}

double clampedSpeakerOffset(double ms)
{
    return std::isfinite(ms) ? std::clamp(ms, -double(speakerOffsetMaxMs), double(speakerOffsetMaxMs)) : 0;
}

double steadyMilliseconds(Playback::SoundTimeline::Clock::time_point time)
{
    return std::chrono::duration<double, std::milli>(time.time_since_epoch()).count();
}

Speakers::Speakers(Playback::AudioPlayer& player)
    : player_(player)
    , masterVolume_(player.volume())
    , publishedMasterVolume_(masterVolume_)
    , masterVolumeThrottle_(kMasterVolumeIntervalMs, [this] {
        if (std::exchange(publishedMasterVolume_, masterVolume_) != masterVolume_
            && !(calibrationRun_ && calibrationRun_->playback))
            publishMembers();
    })
{
    timer_.setInterval(10);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, &Speakers::tick);
    calibrationTimer_.setInterval(100);
    connect(&calibrationTimer_, &QTimer::timeout, this, &Speakers::updateCalibration);
    trackTimer_.setInterval(kTrackPoll);
    connect(&trackTimer_, &QTimer::timeout, this, [this] {
        const bool ready = player_.calibrationPosition().has_value();
        if (!ready && Clock::now() < trackDeadline_)
            return;
        trackTimer_.stop();
        if (ready)
            startCalibration(trackMicrophone_);
        else
            failToCalibrate("no_track");
    });
    connect(&player_, &Playback::AudioPlayer::calibrationInterrupted, this, &Speakers::interruptCalibration);
    connect(&player_, &Playback::AudioPlayer::soundChanged, this, &Speakers::playerChanged);
    connect(&player_, &Playback::AudioPlayer::soundDiscontinuity, this, &Speakers::resetTimeline);
}

Speakers::~Speakers()
{
    disconnect(&player_, nullptr, this, nullptr);
    if (calibrationRun_) {
        capture_->stop();
        if (calibrationRun_->playback)
            player_.endCalibration(true);
        }
    if (!members_.isEmpty()) {
        player_.setSpeakerMix(std::nullopt);
        player_.setSpeakerTrim(100);
    }
}

void Speakers::setAllowed(bool allowed)
{
    allowed_ = allowed;
    if (!allowed_)
        clear();
}

bool Speakers::configure(const QString& client, const QJsonObject& settings, bool connected)
{
    if (client.isEmpty() || settings.isEmpty())
        return false;
    // Its results come first, and what is asked for goes on top of them.
    if (calibrationRun_ && calibrationRun_->chordAt)
        cancelCalibration();
    const auto previous = preferences_.value(client);
    auto preference = previous;
    const auto on = settings.value("on");
    const auto place = settings.value("place");
    const auto offset = settings.value("offsetMs");
    const auto volume = settings.value("volume");
    const auto level = volume.toDouble();
    if ((!on.isUndefined() && !on.isBool()) || (on.toBool() && !connected)
        || (!offset.isUndefined() && (!offset.isDouble() || !std::isfinite(offset.toDouble())))
        || (!volume.isUndefined() && (!volume.isDouble() || !std::isfinite(level) || std::trunc(level) != level))
        || int(!on.isUndefined()) + int(!place.isUndefined()) + int(!offset.isUndefined()) + int(!volume.isUndefined())
            != settings.size())
        return false;
    if (!place.isUndefined()) {
        preference.place = speakerPlace(place.toString());
        if (!preference.place)
            return false;
    }
    if (offset.isDouble())
        preference.offsetMs = clampedSpeakerOffset(offset.toDouble());
    if (volume.isDouble())
        preference.volume = int(std::clamp(level, 0.0, 100.0));
    const bool joining = on.toBool() && !contains(client);
    const bool timingChanged = preference.place != previous.place || preference.offsetMs != previous.offsetMs;
    if (joining || (contains(client) && timingChanged))
        cancelCalibration();
    if (preference != previous)
        preferences_.insert(client, preference);

    if (on.isBool() && !on.toBool()) {
        leave(client);
        return true;
    }
    if (joining)
        members_.append(client);
    if (joining && members_.size() == 1) {
        player_.setSpeakerTrim(ownTrim_);
        applyOwnPlace();
        timer_.start();
        generation_ = player_.soundGeneration();
        canObserve_ = player_.soundReady() && !player_.soundPaused();
        startStream(player_.soundDecodeSource());
        if (canObserve_) {
            if (const auto reading = player_.audiblePosition())
                observe(*reading);
        }
        publish();
    } else if (contains(client)) {
        emit changed(client, state(client));
    }
    if (joining || (contains(client) && preference != previous))
        emit membersChanged();
    return true;
}

void Speakers::setOwnPlace(const QString& id)
{
    const auto* place = speakerPlace(id);
    if (!place || place == ownPlace_)
        return;
    cancelCalibration();
    ownPlace_ = place;
    const auto revision = timingRevision_;
    applyOwnPlace();
    if (revision != timingRevision_)
        publish();
    emit membersChanged();
}

void Speakers::setOwnOffset(double ms)
{
    const auto offset = clampedSpeakerOffset(ms);
    if (ownOffsetMs_ == offset)
        return;
    cancelCalibration();
    ownOffsetMs_ = offset;
    if (!members_.isEmpty()) {
        ++timingRevision_;
        publish();
    }
    emit membersChanged();
}

void Speakers::setOwnTrim(int percent)
{
    if (std::exchange(ownTrim_, percent) == percent)
        return;
    if (!members_.isEmpty())
        player_.setSpeakerTrim(percent);
    emit ownTrimChanged(percent);
    emit membersChanged();
}

void Speakers::setMasterVolume(int percent)
{
    if (std::exchange(masterVolume_, percent) != percent)
        masterVolumeThrottle_.trigger();
}

QVariantList Speakers::members() const
{
    QVariantList rows { QVariantMap { { "id", QString() }, { "own", true }, { "emoji", QString() },
        { "place", QString::fromLatin1(ownPlace_->id) }, { "offsetMs", ownOffsetMs_ }, { "volume", ownTrim_ } } };
    for (const auto& client : members_) {
        const auto preference = preferences_.value(client);
        rows.append(QVariantMap { { "id", client }, { "own", false }, { "emoji", QString() },
            { "place", QString::fromLatin1(preference.place->id) }, { "offsetMs", preference.offsetMs },
            { "volume", preference.volume } });
    }
    if (calibrationRun_) {
        // What is being tried, as it would be kept.
        const auto& run = *calibrationRun_;
        const auto levels = run.tuning.levels();
        for (auto& item : rows) {
            auto row = item.toMap();
            const auto index = run.speakers.indexOf(row.value("id").toString());
            if (index < 0)
                continue;
            row.insert("volume", levels[index]);
            const auto& speaker = run.tuning.speakers()[index];
            if (index && speaker.hasCorrection)
                row.insert("offsetMs", clampedSpeakerOffset(ownOffsetMs_ + speaker.correctionMs));
            item = row;
        }
    }
    return rows;
}

void Speakers::applyOwnPlace()
{
    const bool mixed = !members_.isEmpty() && ownPlace_ != speakerPlace(QStringLiteral("stereo"));
    const bool applied = player_.setSpeakerMix(mixed ? std::optional(ownPlace_->mix) : std::nullopt);
    const int delay = mixed && applied ? ownPlace_->delayMs : 0;
    if (std::exchange(ownDelayMs_, delay) != delay)
        ++timingRevision_;
}

void Speakers::leave(const QString& client)
{
    if (!contains(client))
        return;
    cancelCalibration();
    members_.removeOne(client);
    tooQuiet_.removeOne(client);
    if (members_.isEmpty())
        release();
    emit changed(client, state(client));
    emit membersChanged();
}

void Speakers::clear()
{
    cancelCalibration();
    tooQuiet_.clear();
    const auto members = std::exchange(members_, { });
    if (members.isEmpty())
        return;
    release();
    for (const auto& client : members)
        emit changed(client, state(client));
    emit membersChanged();
}

void Speakers::release()
{
    timer_.stop();
    player_.setSpeakerTrim(100);
    applyOwnPlace();
    canObserve_ = false;
    current_ = { };
    previous_ = { };
    decodeFailed_ = false;
    decodeSource_ = { };
    timeline_.discontinuity();
    lastAnchor_.reset();
    lastEvent_ = { };
}

void Speakers::resetTimeline()
{
    if (members_.isEmpty())
        return;
    timeline_.discontinuity();
    startReadings_.clear();
    publish();
}

void Speakers::playerChanged()
{
    if (members_.isEmpty())
        return;
    const bool wasObserving = std::exchange(canObserve_, player_.soundReady() && !player_.soundPaused());
    if (generation_ != player_.soundGeneration()) {
        generation_ = player_.soundGeneration();
        if (!current_.handle.isEmpty()) {
            previous_ = std::move(current_);
            previousExpires_ = Clock::now() + kPreviousLifetime;
        }
        // Announce the new handle and discontinuity before starting mpv.
        timeline_.discontinuity();
        startReadings_.clear();
        startStream(player_.soundDecodeSource());
        publish();
    } else if (wasObserving != canObserve_) {
        timeline_.discontinuity();
        startReadings_.clear();
        if (canObserve_) {
            if (const auto reading = player_.audiblePosition())
                observe(*reading);
        }
        publish();
    }
}

void Speakers::startStream(const Playback::AudioPlayer::DecodeSource& source)
{
    decodeFailed_ = false;
    decodeSource_ = source;
    if (!player_.hasSoundInput())
        return;
    current_.handle = newKey();
    current_.decoder = std::make_unique<Playback::PcmDecoder>(QDir::tempPath());
    auto* decoder = current_.decoder.get();
    connect(
        decoder, &Playback::PcmDecoder::completed, decoder,
        [this, decoder] {
            if (decoder == current_.decoder.get())
                publish();
        },
        Qt::QueuedConnection);
    connect(decoder, &Playback::PcmDecoder::failed, this, [this, decoder](const QString& message) {
        qCWarning(lcSpeakers) << "no sound for the speakers:" << message;
        if (decoder == current_.decoder.get() && player_.soundUsesDownload()) {
            decodeFailed_ = true;
            retryAt_ = Clock::now();
        }
    });
    // Let an anchor go out even when decoder setup is slow. The handle can
    // already be read, yielding zero frames until the decoder writes some.
    QMetaObject::invokeMethod(
        decoder,
        [this, decoder, source] {
            if (decoder == current_.decoder.get())
                player_.decodeSound(*decoder, source);
        },
        Qt::QueuedConnection);
}

void Speakers::tick()
{
    const auto now = Clock::now();
    if (previous_.decoder && now >= previousExpires_)
        previous_ = { };
    if (decodeFailed_ && now >= retryAt_) {
        retryAt_ = now + kReplacementPoll;
        // A preloader retry can remove the old download before its
        // replacement is ready. Keep serving the session during that gap.
        const auto replacement = player_.soundDecodeSource();
        const bool changed = replacement.input != decodeSource_.input || replacement.download != decodeSource_.download;
        if (changed && (!replacement.input.isEmpty() || replacement.download)) {
            startStream(replacement);
            publish();
        }
    }
    if (canObserve_) {
        if (const auto reading = player_.audiblePosition())
            observe(*reading);
        // Changing to the chord's filter hides the position for a moment, but
        // the sound goes on: a new anchor would only be a rougher one.
        else if (timeline_.hasReadings() && !(calibrationRun_ && calibrationRun_->chordAt))
            timeline_.discontinuity();
    }
    const auto current = anchor();
    if (timeline_.revision() != lastRevision_ || current.has_value() != lastAnchor_.has_value()
        || (current && std::abs(current->positionAt(now) - lastAnchor_->positionAt(now)) > kAnchorErrorSeconds)
        || now - lastEvent_ >= kAnchorRefresh)
        publish();
}

void Speakers::observe(Playback::AudiblePosition reading)
{
    const bool settled = timeline_.anchor().has_value();
    const auto revision = timeline_.revision();
    timeline_.observe(reading);
    const auto& found = timeline_.anchor();

    // How the output told its position after a start: against where the
    // timeline has got to by the end of it.
    if (!settled && startReadings_.size() == kStartReadings)
        startReadings_.clear();
    if (startReadings_.empty())
        startRevision_ = revision;
    if (startReadings_.size() < kStartReadings) {
        startReadings_.push_back(reading);
        if (startReadings_.size() == kStartReadings && found) {
            QStringList off;
            const auto first = startReadings_.front().time;
            for (size_t index = 0; index < kStartReadings; index += index < 100 ? 10 : 50) {
                const auto& one = startReadings_[index];
                off.append(QStringLiteral("%1:%2")
                        .arg(std::chrono::duration_cast<std::chrono::milliseconds>(one.time - first).count())
                        .arg(1000 * (one.positionSeconds - found->positionAt(one.time)), 0, 'f', 1));
            }
            qCInfo(lcSpeakers).noquote() << "position after the start, ms:off by ms" << off.join(QLatin1Char(' '))
                                         << "restarts" << timeline_.revision() - startRevision_;
        }
    }
    if (settled && found && revision != timeline_.revision())
        qCInfo(lcSpeakers) << "the timeline starts anew, the position was off";
}

std::optional<Speakers::Anchor> Speakers::anchor() const
{
    const auto current = timeline_.anchor();
    return canObserve_ && current && current->rate > 0 ? current : std::nullopt;
}

void Speakers::publish()
{
    lastRevision_ = timeline_.revision();
    lastAnchor_ = anchor();
    lastEvent_ = Clock::now();
    publishMembers();
}

void Speakers::publishMembers()
{
    const auto members = members_;
    for (const auto& member : members) {
        if (contains(member))
            emit changed(member, state(member));
    }
}

QJsonObject Speakers::state(const QString& client) const
{
    if (!contains(client))
        return { { "on", false } };
    const auto preference = preferences_.value(client);
    const auto& place = *preference.place;
    QJsonArray places;
    for (const auto& choice : speakerPlaces())
        places.append(QLatin1String(choice.id));
    QJsonObject object {
        { "on", true },
        { "place", QLatin1String(place.id) },
        { "places", places },
        { "offsetMs", preference.offsetMs },
        { "volume", preference.volume },
        { "revision", qint64(lastRevision_ + timingRevision_) },
        { "calibrating", bool(calibrationRun_) },
        { "tooQuiet", tooQuiet(client) },
    };
    const bool calibrating = calibrationRun_ && calibrationRun_->playback;
    if (calibrating) {
        const auto& run = *calibrationRun_;
        const auto& speaker = run.tuning.speakers()[run.speakers.indexOf(client)];
        object.insert("recipe", recipe(*speakerPlace(QStringLiteral("stereo")), speaker.volume, 100));
        object.insert("offsetMs", preference.offsetMs + speaker.correctionMs);
        object.insert("stream", run.handles.value(client));
    } else {
        object.insert("recipe", recipe(place, publishedMasterVolume_, preference.volume));
    }
    if (!calibrating && current_.decoder) {
        object.insert("stream", current_.handle);
        if (const auto total = current_.decoder->totalFrames())
            object.insert("totalFrames", *total);
    }
    if (lastAnchor_) {
        object.insert("anchor",
            QJsonObject {
                { "frame", lastAnchor_->at.positionSeconds * Playback::PcmDecoder::sampleRate },
                // Giving the leader a delay is equivalent to moving
                // everyone else's reference earlier. The player stays live.
                { "time", steadyMilliseconds(lastAnchor_->at.time) - ((calibrating ? 0 : ownDelayMs_) + ownOffsetMs_) },
                { "rate", lastAnchor_->rate },
            });
    }
    return object;
}

std::optional<QByteArray> Speakers::sound(
    const QString& client, const QString& handle, qint64 firstFrame, qint64 frames) const
{
    if (calibrationRun_ && calibrationRun_->playback) {
        const auto& run = *calibrationRun_;
        if (!run.handles.contains(client) || handle != run.handles.value(client))
            return std::nullopt;
        const double end = run.chordAt ? *run.chordAt + CalibrationSignal::chordSeconds + 1 : run.signal.duration();
        const auto endFrame = qint64(std::ceil((run.startMs / 1000.0 + end)
            * Playback::PcmDecoder::sampleRate));
        const auto count = std::clamp(endFrame - firstFrame, qint64(0), frames);
        return run.signal.pcm(run.speakers.indexOf(client),
            run.startMs * Playback::PcmDecoder::sampleRate / 1000, firstFrame, count, run.chordAt);
    }
    if (current_.decoder && handle == current_.handle)
        return current_.decoder->readFrames(firstFrame, frames);
    if (previous_.decoder && handle == previous_.handle && Clock::now() < previousExpires_)
        return previous_.decoder->readFrames(firstFrame, frames);
    return std::nullopt;
}


QVariantList Speakers::microphones() const
{
    return capture_ ? capture_->devices() : QVariantList();
}

void Speakers::setCalibrationCapture(std::unique_ptr<MicrophoneCapture> capture)
{
    cancelCalibration();
    capture_ = std::move(capture);
}

void Speakers::setCalibration(const QString& state, double progress, const QString& error,
    const QStringList& speakers, double spreadMs, const QStringList& quiet, bool loud,
    const QStringList& uneven, const QStringList& limited)
{
    const QVariantMap value { { "state", state }, { "progress", progress }, { "error", error },
        { "speakers", speakers }, { "spreadMs", spreadMs }, { "quiet", quiet }, { "loud", loud },
        { "uneven", uneven }, { "limited", limited }, { "level", state == QLatin1String("running") ? microphoneLevel_ : 0.0 },
        { "silent", microphoneSilent_ }, { "signals", signals_ },
        { "sounding", state == QLatin1String("running") ? sounding_ : QStringList() } };
    if (calibration_ == value)
        return;
    if (!error.isEmpty())
        qCInfo(lcSpeakers) << "calibration" << state << error;
    calibration_ = value;
    emit calibrationChanged();
}

void Speakers::startCalibration(const QString& microphone)
{
    if (calibrationRun_ || permissionPending_ || trackTimer_.isActive())
        return;
    if (detection_.valid()) {
        if (detection_.wait_for(0s) != std::future_status::ready)
            return;
        detection_.get();
    }
    if (members_.isEmpty()) {
        setCalibration("failed", 0, "no_speakers");
        return;
    }
    if (!capture_) {
        setCalibration("failed", 0, "no_microphone");
        return;
    }
    if (!player_.calibrationPosition()) {
        awaitTrack(microphone);
        return;
    }
#ifdef Q_OS_MACOS
    if (capture_->requiresPermission()) {
        const QMicrophonePermission permission;
        const auto status = QCoreApplication::instance()->checkPermission(permission);
        if (status == Qt::PermissionStatus::Denied) {
            setCalibration("failed", 0, "microphone_denied");
            return;
        }
        if (status == Qt::PermissionStatus::Undetermined) {
            permissionPending_ = true;
            const auto request = ++permissionRequest_;
            setCalibration("running");
            QCoreApplication::instance()->requestPermission(permission, this, [this, request, microphone](const QPermission& reply) {
                if (!permissionPending_ || request != permissionRequest_)
                    return;
                permissionPending_ = false;
                if (reply.status() == Qt::PermissionStatus::Granted)
                    openCalibration(microphone);
                else
                    setCalibration("failed", 0, "microphone_denied");
            });
            return;
        }
    }
#endif
    openCalibration(microphone);
}

void Speakers::awaitTrack(const QString& microphone)
{
    trackMicrophone_ = microphone;
    trackDeadline_ = Clock::now() + kTrackWait;
    // With nothing loaded there is no need for a track: the notes sound in
    // place of silence as well.
    if (!player_.loaded()) {
        const CalibrationSignal longest(calibrationSources(), CalibrationSignal::maxRounds);
        const double seconds = longest.duration() + CalibrationSignal::marginMs / 1000.0 + kChordLeadSeconds
            + CalibrationSignal::chordSeconds + kChordRestSeconds;
        if (!player_.loadSilence(int(std::ceil(seconds)))) {
            failToCalibrate("no_track");
            return;
        }
    }
    trackTimer_.start();
    setCalibration("running");
}

void Speakers::failToCalibrate(const QString& error)
{
    player_.unloadSilence();
    setCalibration("failed", 0, error);
}

QList<CalibrationSignal::Speaker> Speakers::calibrationSources() const
{
    QList<CalibrationSignal::Speaker> sources { CalibrationSignal::Speaker() };
    for (const auto& member : members_)
        sources.append(CalibrationSignal::Speaker { (ownOffsetMs_ - preferences_.value(member).offsetMs) / 1000 });
    return sources;
}

void Speakers::openCalibration(const QString& microphone)
{
    const auto position = player_.calibrationPosition();
    if (!position || members_.isEmpty()) {
        failToCalibrate(members_.isEmpty() ? "no_speakers" : "no_track");
        return;
    }
    const auto sources = calibrationSources();
    QList<QString> speakers { QString() };
    QHash<QString, QString> handles;
    for (const auto& member : members_) {
        speakers.append(member);
        handles.insert(member, newKey());
    }
    int rounds = CalibrationSignal::maxRounds;
    CalibrationSignal signal(sources, rounds);
    const auto required = [](const CalibrationSignal& candidate) {
        return qint64(std::ceil(1000 * candidate.duration())) + CalibrationSignal::marginMs;
    };
    while (position->durationMs < required(signal) && rounds > CalibrationSignal::minRounds)
        signal = CalibrationSignal(sources, --rounds);
    const auto needed = required(signal);
    if (position->durationMs < needed) {
        failToCalibrate("no_track");
        return;
    }
    const auto start = std::clamp(position->positionMs, qint64(0), position->durationMs - needed);
    const QString error = capture_->start(microphone, signal.duration() + 2 * kCalibrationStartup.count());
    if (!error.isEmpty()) {
        failToCalibrate(error);
        return;
    }
    microphoneLevel_ = 0;
    microphoneSilent_ = false;
    signals_.clear();
    sounding_.clear();
    const int volume = std::clamp(masterVolume_, kCalibrationMinimumVolume, CalibrationTuning::maxVolume);
    // The source shifts reserve slots around the old offsets. In normal
    // playback the same correction is relative to the player's own offset.
    CalibrationTuning tuning(speakers.size(), volume,
        -speakerOffsetMaxMs - ownOffsetMs_, speakerOffsetMaxMs - ownOffsetMs_);
    CalibrationSignal::Corrections corrections(speakers.size());
    for (auto& perRound : corrections)
        perRound.fill(0.0);
    calibrationRun_ = CalibrationRun { std::move(signal), std::move(speakers), std::move(handles), start,
        (position->durationMs - CalibrationSignal::marginMs - start) / 1000.0,
        Clock::now() + kCalibrationStartup, std::move(tuning), std::move(corrections) };
    const auto filter = calibrationRun_->signal.playerFilter(start / 1000.0);
    ++timingRevision_;
    if (!player_.setSpeakerMix(std::nullopt) || !player_.beginCalibration(filter, start, volume)) {
        interruptCalibration(true);
        return;
    }
    resetTimeline();
    calibrationTimer_.start();
    setCalibration("running");
    emit membersChanged();
}

void Speakers::cancelCalibration()
{
    if (trackTimer_.isActive()) {
        trackTimer_.stop();
        failToCalibrate("interrupted");
        return;
    }
    interruptCalibration(true);
}

void Speakers::interruptCalibration(bool restorePosition)
{
    if (!calibrationRun_ && !permissionPending_)
        return;
    if (calibrationRun_ && calibrationRun_->chordAt) {
        finishCalibration(restorePosition);
        return;
    }
    permissionPending_ = false;
    if (calibrationRun_) {
        capture_->stop();
        restoreCalibration(restorePosition);
        calibrationRun_.reset();
        publishMembers();
        emit membersChanged();
    }
    calibrationTimer_.stop();
    setCalibration("failed", 0, "interrupted");
}

void Speakers::restoreCalibration(bool restorePosition)
{
    if (!std::exchange(calibrationRun_->playback, false))
        return;
    ++timingRevision_;
    player_.endCalibration(restorePosition);
    player_.unloadSilence();
    publishedMasterVolume_ = masterVolume_;
    applyOwnPlace();
    resetTimeline();
}

void Speakers::updateMicrophoneLevel()
{
    auto& run = *calibrationRun_;
    const float peak = capture_->takePeak();
    run.loudest = std::max(run.loudest, peak);
    const double level = peak > 0 ? std::clamp(1 - 20 * std::log10(double(peak)) / kMeterFloorDb, 0.0, 1.0) : 0;
    microphoneLevel_ = std::max(level, microphoneLevel_ - kMeterFall);
    microphoneSilent_ = run.loudest < kSilentPeak && Clock::now() - run.started >= kSilentAfter;
}

void Speakers::updateSounding(double position)
{
    const auto& run = *calibrationRun_;
    sounding_.clear();
    for (qsizetype index = 0; index < run.speakers.size(); ++index) {
        const double seconds = position - (run.lateMs[index] + run.tuning.speakers()[index].correctionMs) / 1000;
        const bool sounds = run.chordAt
            ? seconds >= *run.chordAt && seconds < *run.chordAt + CalibrationSignal::chordSeconds
            : run.signal.sounds(index, seconds);
        if (sounds)
            sounding_.append(run.speakers[index]);
    }
}

void Speakers::applyRound(const CalibrationSignal::Detection& detection, double position)
{
    auto& run = *calibrationRun_;
    const auto previous = run.tuning.speakers();
    run.tuning.update(detection, run.round);
    const auto& speakers = run.tuning.speakers();
    bool volumeChanged = false;
    bool offsetsChanged = false;
    run.limited.clear();
    for (qsizetype index = 0; index < speakers.size(); ++index) {
        const auto& speaker = speakers[index];
        const auto& before = previous[index];
        const auto& id = run.speakers[index];
        const auto& arrival = detection.arrivals[index];
        const double db = speaker.signalDb;
        const bool volume = speaker.volume != before.volume;
        const bool offset = speaker.correctionMs != before.correctionMs;
        volumeChanged |= volume;
        offsetsChanged |= offset;
        if (speaker.volume == CalibrationTuning::maxVolume)
            run.limited.append(id);
        signals_[id] = QVariantMap { { "db", db }, { "good", db >= CalibrationSignal::goodSignalDb },
            { "level", std::clamp(db / CalibrationSignal::fullSignalDb, 0.0, 1.0) } };
        const auto late = arrival.delayMs[run.round];
        if (late)
            run.lateMs[index] = *late;
        qCInfo(lcSpeakers).noquote() << "calibration round" << run.round + 1 << "speaker" << (id.isEmpty() ? "player" : id)
            << "level dB" << speaker.levelDb << "signal dB" << db << "volume" << before.volume
            << "lateness ms" << (late ? QString::number(*late, 'f', 2) : QStringLiteral("-"))
            << "applied correction ms" << before.correctionMs
            << (arrival.clipped[run.round] ? "clipped" : speaker.givenUp ? "unheard at maximum" : volume || offset ? "adjust"
                : run.tuning.unsteady(index) ? "measure again" : "matched")
            << "next volume" << speaker.volume << "next correction ms" << speaker.correctionMs;
        if (const auto stray = arrival.strayMs[run.round])
            qCInfo(lcSpeakers) << "  not found where expected; the strongest at ms" << *stray << "level" << arrival.strayLevel[run.round];
    }

    if (volumeChanged || offsetsChanged)
        emit membersChanged();
    if ((!volumeChanged && !offsetsChanged) || run.round + 1 == run.signal.rounds())
        return;
    const double settling = offsetsChanged ? kOffsetSettlingSeconds : kVolumeSettlingSeconds;
    for (int round = run.round + 1; round < run.signal.rounds(); ++round) {
        double first = run.signal.slot(0, round);
        for (qsizetype index = 1; index < speakers.size(); ++index) {
            const double shift = std::min(previous[index].correctionMs, speakers[index].correctionMs);
            first = std::min(first, run.signal.slot(index, round) + shift / 1000);
        }
        for (qsizetype index = 0; index < speakers.size(); ++index) {
            run.corrections[index][round] = position + settling < first
                ? std::optional(speakers[index].correctionMs) : std::nullopt;
        }
    }
    if (speakers.first().volume != previous.first().volume)
        player_.setCalibrationVolume(speakers.first().volume);
    publishMembers();
}

void Speakers::updateCalibration()
{
    auto& run = *calibrationRun_;
    const auto now = Clock::now();
    const auto timing = anchor();
    if (run.chordAt) {
        const double end = *run.chordAt + CalibrationSignal::chordSeconds + kChordRestSeconds;
        if (now >= run.deadline || (timing && timing->positionAt(now) - run.startMs / 1000.0 >= end))
            finishCalibration();
        else if (timing) {
            updateSounding(timing->positionAt(now) - run.startMs / 1000.0);
            setCalibration("running", 1, {}, {}, 0, {}, false, {}, run.limited);
        }
        return;
    }
    updateMicrophoneLevel();
    if (capture_->interrupted() || (!timing && (run.origin || now >= run.deadline))) {
        interruptCalibration(true);
        return;
    }
    if (!timing)
        return;

    const auto position = timing->positionAt(now) - run.startMs / 1000.0;
    if (!run.origin) {
        // Let the timeline settle after the seek before estimating where the
        // start lies in the recording. The first chirp is still seconds away.
        if (position < 0.35) {
            if (now >= run.deadline)
                interruptCalibration(true);
            return;
        }
    }
    // An output is off at first: the latest is the best till it's needed.
    if (run.round == 0 && !detection_.valid())
        run.origin = now - std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(position));
    if (detection_.valid() && detection_.wait_for(0s) == std::future_status::ready) {
        applyRound(detection_.get(), position);
        ++run.round;
    }
    while (run.round < run.signal.rounds() && !run.corrections.first()[run.round]) {
        qCInfo(lcSpeakers) << "calibration round" << run.round + 1 << "skipped while settings settled";
        ++run.round;
    }
    if (run.tuning.finished() || run.round == run.signal.rounds()) {
        if (!startChord(position))
            finishCalibration();
        return;
    }
    if (!detection_.valid() && position >= run.signal.roundReadyAt(run.round, run.corrections)) {
        auto recording = capture_->recorded();
        if (recording.samples.empty()) {
            if (position >= run.signal.duration())
                interruptCalibration(true);
            return;
        }
        const double start = std::chrono::duration<double>(*run.origin - recording.firstSample).count();
        detection_ = std::async(std::launch::async, [signal = run.signal, recording = std::move(recording),
                                                       start, corrections = run.corrections, completed = run.round + 1] {
            return signal.detect(recording.samples, recording.sampleRate, start, corrections, completed);
        });
    }
    updateSounding(position);
    run.progress = std::max(run.progress, std::clamp(position / run.signal.duration(), 0.0, 1.0));
    setCalibration("running", run.progress, {}, {}, 0, {}, run.tuning.clipped(), {}, run.limited);
}

// Everyone at once, for the ear to hear that they are in step.
bool Speakers::startChord(double position)
{
    auto& run = *calibrationRun_;
    const double at = position + kChordLeadSeconds;
    const auto trims = run.tuning.trims();
    if (!run.tuning.finished() || std::find(trims.begin(), trims.end(), std::nullopt) != trims.end()
        || at + CalibrationSignal::chordSeconds + kChordRestSeconds > run.lastSecond || capture_->interrupted()
        || !player_.setCalibrationFilter(CalibrationSignal::playerChordFilter(run.startMs / 1000.0 + at)))
        return false;
    capture_->stop();
    microphoneLevel_ = 0;
    sounding_.clear();
    run.chordAt = at;
    run.deadline = Clock::now() + kCalibrationStartup + 1s;
    // The guests drop the strikes they have fetched ahead.
    for (auto& handle : run.handles)
        handle = newKey();
    ++timingRevision_;
    publishMembers();
    setCalibration("running", 1, {}, {}, 0, {}, false, {}, run.limited);
    return true;
}

void Speakers::finishCalibration(bool restorePosition)
{
    calibrationTimer_.stop();
    if (!calibrationRun_->chordAt && capture_->stop().interrupted) {
        restoreCalibration(restorePosition);
        calibrationRun_.reset();
        publishMembers();
        emit membersChanged();
        setCalibration("failed", 0, "interrupted");
        return;
    }
    restoreCalibration(restorePosition);
    const auto run = std::exchange(calibrationRun_, std::nullopt);
    const auto trims = run->tuning.trims();
    QStringList missing;
    QStringList unsteady;
    QStringList uneven;
    QStringList quiet;
    double spread = 0;
    for (const auto index : run->tuning.quiet())
        quiet.append(run->speakers[index]);
    for (qsizetype index = 0; index < run->speakers.size(); ++index) {
        const auto& speaker = run->tuning.speakers()[index];
        const auto& id = run->speakers[index];
        spread = std::max(spread, speaker.spreadMs);
        if (!trims[index]) {
            missing.append(id);
            continue;
        }
        if (run->tuning.unsteady(index))
            unsteady.append(id);
        if (!speaker.levelMatched)
            uneven.append(id);
        if (index) {
            auto& preference = preferences_[id];
            if (speaker.hasCorrection)
                preference.offsetMs = clampedSpeakerOffset(ownOffsetMs_ + speaker.correctionMs);
            preference.volume = *trims[index];
        }
    }
    tooQuiet_ = missing + quiet;
    if (trims.first())
        setOwnTrim(*trims.first());
    publish();
    emit membersChanged();
    const QString error = !missing.isEmpty() ? QStringLiteral("not_heard")
                                             : !unsteady.isEmpty() ? QStringLiteral("unsteady") : QString();
    setCalibration(error.isEmpty() ? "done" : "failed", 1, error, missing + unsteady, spread, quiet,
        run->tuning.clipped(), uneven, run->limited);
}

} // namespace WebRemote
