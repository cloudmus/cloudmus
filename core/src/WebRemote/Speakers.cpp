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
constexpr auto kReplacementPoll = 250ms;
constexpr double kAnchorErrorSeconds = 0.0005;
constexpr auto kCalibrationStartup = 4s;
// The test chirp is already quieter than music. A low master must not
// leave it below the noise floor on otherwise audible speakers.
constexpr int kCalibrationMinimumVolume = 60;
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
    connect(&player_, &Playback::AudioPlayer::calibrationInterrupted, this, &Speakers::interruptCalibration);
    connect(&player_, &Playback::AudioPlayer::soundChanged, this, &Speakers::playerChanged);
    connect(&player_, &Playback::AudioPlayer::soundDiscontinuity, this, &Speakers::resetTimeline);
}

Speakers::~Speakers()
{
    disconnect(&player_, nullptr, this, nullptr);
    if (calibrationRun_) {
        if (calibrationRun_->recording)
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
                timeline_.observe(*reading);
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
        startStream(player_.soundDecodeSource());
        publish();
    } else if (wasObserving != canObserve_) {
        timeline_.discontinuity();
        if (canObserve_) {
            if (const auto reading = player_.audiblePosition())
                timeline_.observe(*reading);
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
            timeline_.observe(*reading);
        else if (timeline_.anchor())
            timeline_.discontinuity();
    }
    const auto current = anchor();
    if (timeline_.revision() != lastRevision_ || current.has_value() != lastAnchor_.has_value()
        || (current && std::abs(current->positionAt(now) - lastAnchor_->positionAt(now)) > kAnchorErrorSeconds)
        || now - lastEvent_ >= kAnchorRefresh)
        publish();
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
    object.insert("recipe",
        calibrating ? recipe(*speakerPlace(QStringLiteral("stereo")), calibrationRun_->masterVolume, 100)
                    : recipe(place, publishedMasterVolume_, preference.volume));
    if (calibrating) {
        object.insert("stream", calibrationRun_->handles.value(client));
    } else if (current_.decoder) {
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
        const auto endFrame = qint64(std::ceil((run.startMs / 1000.0 + run.signal.duration())
            * Playback::PcmDecoder::sampleRate));
        const auto count = std::clamp(endFrame - firstFrame, qint64(0), frames);
        return run.signal.pcm(run.speakers.indexOf(client),
            run.startMs * Playback::PcmDecoder::sampleRate / 1000, firstFrame, count);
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
    const QStringList& uneven)
{
    const QVariantMap value { { "state", state }, { "progress", progress }, { "error", error },
        { "speakers", speakers }, { "spreadMs", spreadMs }, { "quiet", quiet }, { "loud", loud },
        { "uneven", uneven }, { "level", state == QLatin1String("running") ? microphoneLevel_ : 0.0 },
        { "silent", microphoneSilent_ }, { "signals", signals_ } };
    if (calibration_ == value)
        return;
    calibration_ = value;
    emit calibrationChanged();
}

void Speakers::startCalibration(const QString& microphone)
{
    if (calibrationRun_ || permissionPending_)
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
    if (!player_.calibrationPosition()) {
        setCalibration("failed", 0, "no_track");
        return;
    }
    if (!capture_) {
        setCalibration("failed", 0, "no_microphone");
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

void Speakers::openCalibration(const QString& microphone)
{
    const auto position = player_.calibrationPosition();
    if (!position || members_.isEmpty()) {
        setCalibration("failed", 0, members_.isEmpty() ? "no_speakers" : "no_track");
        return;
    }
    QList<CalibrationSignal::Speaker> sources { CalibrationSignal::Speaker() };
    QList<QString> speakers { QString() };
    QList<double> offsets { 0 };
    QHash<QString, QString> handles;
    for (const auto& member : members_) {
        const double offset = preferences_.value(member).offsetMs;
        sources.append(CalibrationSignal::Speaker { (ownOffsetMs_ - offset) / 1000 });
        speakers.append(member);
        offsets.append(offset);
        handles.insert(member, newKey());
    }
    CalibrationSignal signal(std::move(sources));
    const auto needed = qint64(std::ceil(1000 * signal.duration())) + 500;
    if (position->durationMs < needed) {
        setCalibration("failed", 0, "no_track");
        return;
    }
    const auto start = std::clamp(position->positionMs, qint64(0), position->durationMs - needed);
    const QString error = capture_->start(microphone, signal.duration() + 2 * kCalibrationStartup.count());
    if (!error.isEmpty()) {
        setCalibration("failed", 0, error);
        return;
    }
    microphoneLevel_ = 0;
    microphoneSilent_ = false;
    signals_.clear();
    const int calibrationMaster = std::max(masterVolume_, kCalibrationMinimumVolume);
    calibrationRun_ = CalibrationRun { std::move(signal), std::move(speakers), std::move(offsets),
        std::move(handles), start, Clock::now() + kCalibrationStartup, calibrationMaster, std::nullopt, true, true };
    const auto filter = calibrationRun_->signal.playerFilter(start / 1000.0);
    ++timingRevision_;
    if (!player_.setSpeakerMix(std::nullopt) || !player_.beginCalibration(filter, start, calibrationMaster)) {
        interruptCalibration(true);
        return;
    }
    resetTimeline();
    calibrationTimer_.start();
    setCalibration("running");
}

void Speakers::cancelCalibration()
{
    interruptCalibration(true);
}

void Speakers::interruptCalibration(bool restorePosition)
{
    if (!calibrationRun_ && !permissionPending_)
        return;
    permissionPending_ = false;
    if (calibrationRun_) {
        if (calibrationRun_->recording)
            capture_->stop();
        restoreCalibration(restorePosition);
        calibrationRun_.reset();
        publishMembers();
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

void Speakers::updateSignals(double position)
{
    auto& run = *calibrationRun_;
    if (run.soFar.valid()) {
        if (run.soFar.wait_for(0s) != std::future_status::ready)
            return;
        setSignals(run, run.soFar.get(), run.chirps);
    }
    const int chirps = run.signal.chirpsHeardBy(position);
    if (chirps <= run.chirps)
        return;
    auto recording = capture_->recorded();
    if (recording.samples.empty())
        return;
    run.chirps = chirps;
    const double start = std::chrono::duration<double>(*run.origin - recording.firstSample).count();
    run.soFar = std::async(std::launch::async, [signal = run.signal, recording = std::move(recording), start, chirps] {
        return signal.detect(recording.samples, recording.sampleRate, start, chirps);
    });
}

void Speakers::setSignals(const CalibrationRun& run, const CalibrationSignal::Detection& detection, int chirps)
{
    const int count = int(run.speakers.size());
    for (int speaker = 0; speaker < count; ++speaker) {
        const int finished = chirps / count + (speaker < chirps % count ? 1 : 0);
        if (finished)
            signals_[run.speakers[speaker]] = CalibrationSignal::signalOverNoise(detection.arrivals[speaker], finished);
    }
}

void Speakers::updateCalibration()
{
    auto& run = *calibrationRun_;
    if (!run.recording) {
        if (detection_.wait_for(0s) == std::future_status::ready)
            applyCalibration(detection_.get());
        return;
    }
    updateMicrophoneLevel();
    const auto now = Clock::now();
    const auto timing = anchor();
    if (capture_->interrupted() || (!timing && (run.origin || now >= run.deadline))) {
        interruptCalibration(true);
        return;
    }
    if (!timing) {
        setCalibration("running");
        return;
    }

    const auto position = timing->positionAt(now) - run.startMs / 1000.0;
    if (!run.origin) {
        // Let the timeline settle after the seek before estimating where the
        // start lies in the recording. The first chirp is still seconds away.
        if (position < 0.35) {
            if (now >= run.deadline)
                interruptCalibration(true);
            else
                setCalibration("running");
            return;
        }
        run.origin = now - std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(position));
    }
    updateSignals(position);
    if (position < run.signal.duration()) {
        setCalibration("running", std::clamp(position / run.signal.duration(), 0.0, 1.0));
        return;
    }

    microphoneLevel_ = 0;
    auto recording = capture_->stop();
    run.recording = false;
    if (recording.interrupted) {
        interruptCalibration(true);
        return;
    }
    const double startInRecording = std::chrono::duration<double>(*run.origin - recording.firstSample).count();
    auto signal = run.signal;
    detection_ = std::async(std::launch::async, [signal = std::move(signal), recording = std::move(recording),
                                                   startInRecording] {
        return signal.detect(recording.samples, recording.sampleRate, startInRecording);
    });
    restoreCalibration(true);
    setCalibration("running", 1);
}

void Speakers::applyCalibration(const CalibrationSignal::Detection& detection)
{
    calibrationTimer_.stop();
    const auto& arrivals = detection.arrivals;
    const auto run = std::exchange(calibrationRun_, std::nullopt);
    setSignals(*run, detection, CalibrationSignal::rounds * int(run->speakers.size()));
    QStringList missing;
    QStringList unsteady;
    double spread = 0;
    bool offsetsChanged = false;
    for (qsizetype speaker = 0; speaker < arrivals.size(); ++speaker) {
        const auto& id = run->speakers[speaker];
        const auto measurement = CalibrationSignal::measure(arrivals[speaker], speaker ? &arrivals[0] : nullptr);
        spread = std::max(spread, measurement.spreadMs);
        qCDebug(lcSpeakers) << "calibration measurement" << speaker << measurement.delayMs << measurement.spreadMs;
        if (measurement.quality != CalibrationSignal::Quality::Stable) {
            auto& affected = measurement.quality == CalibrationSignal::Quality::NotHeard ? missing : unsteady;
            affected.append(id);
            if (!speaker)
                break;
            continue;
        }
        if (!speaker)
            continue;
        // The PCM shift compensates for the current offsets when reserving
        // slots. Include it again when computing lateness on the actual stream.
        const double shiftMs = ownOffsetMs_ - run->offsets[speaker];
        const double corrected = run->offsets[speaker] - (measurement.delayMs - shiftMs);
        const double clamped = clampedSpeakerOffset(corrected);
        if (corrected != clamped)
            unsteady.append(id);
        auto& offset = preferences_[id].offsetMs;
        offsetsChanged |= std::exchange(offset, clamped) != clamped;
    }
    QStringList quiet;
    bool levelsChanged = false;
    QStringList uneven;
    // A guest nobody hears has to be turned up first, and is asked to be.
    if (!missing.isEmpty() && !missing.contains(QString())) {
        tooQuiet_ = missing;
    } else if (const auto match = missing.isEmpty() ? CalibrationSignal::matchVolumes(detection) : std::nullopt) {
        for (qsizetype index = 1; index < match->volumes.size(); ++index) {
            if (!match->volumes[index])
                continue;
            auto& volume = preferences_[run->speakers[index]].volume;
            levelsChanged |= std::exchange(volume, *match->volumes[index]) != *match->volumes[index];
        }
        for (const auto index : match->quiet)
            quiet.append(run->speakers[index]);
        for (const auto index : match->uneven)
            uneven.append(run->speakers[index]);
        qCInfo(lcSpeakers) << "calibrated volumes: too quiet" << quiet.size() << "uneven" << uneven.size() << "of"
                           << match->volumes.size();
        // One whose level can't be told now is as it was found before.
        tooQuiet_.removeIf([&](const QString& id) { return !uneven.contains(id); });
        tooQuiet_ += quiet;
        if (match->volumes.first())
            setOwnTrim(*match->volumes.first());
    }
    publish();
    if (offsetsChanged || levelsChanged)
        emit membersChanged();
    if (!missing.isEmpty())
        setCalibration("failed", 1, "not_heard", missing + unsteady, spread, {}, detection.clipped);
    else if (!unsteady.isEmpty())
        setCalibration("failed", 1, "unsteady", unsteady, spread, {}, detection.clipped);
    else
        setCalibration("done", 1, {}, {}, spread, quiet, detection.clipped, uneven);
}

} // namespace WebRemote
