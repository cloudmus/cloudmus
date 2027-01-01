#include "Speakers.h"

#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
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
Q_LOGGING_CATEGORY(lcTelemetry, "cloudmus.webremote.telemetry")

using namespace std::chrono_literals;
constexpr auto kPreviousLifetime = 3s;
constexpr auto kAnchorRefresh = 3s;
constexpr auto kPromotionReadingTimeout = 2s;
constexpr auto kMissingReadingTimeout = 100ms;
constexpr double kPromotionPositionTolerance = 0.25;
// Some 9 s of them.
constexpr size_t kStartReadings = 900;
// A page sends one every 10 s, or 5 s when something happens.
constexpr int kTelemetryPerMinute = 30;
constexpr auto kReplacementPoll = 250ms;
constexpr double kAnchorErrorSeconds = 0.0005;
constexpr auto kCalibrationStartup = 4s;
constexpr auto kTestShown = 1500ms;
// A speaker that is turned all the way down should be heard in a test still.
constexpr int kTestMinimumVolume = 45;
constexpr auto kTrackPoll = 100ms;
constexpr auto kTrackWait = 15s;
// The calibration's sound is already quieter than music. A low master must
// not leave it below the noise floor on otherwise audible speakers.
constexpr int kCalibrationMinimumVolume = 60;
// An offset change flushes the browser's buffered audio. Leave time to
// refill it and reach a Bluetooth output before trusting what is heard.
constexpr double kOffsetSettlingSeconds = 2.0;
// What the player has queued for its own output, Bluetooth included.
constexpr double kVolumeSettlingSeconds = 1.2;
// The last of a window has yet to come through the microphone.
constexpr double kCaptureSeconds = 0.3;
// The guests, and mpv, have the knocks that far ahead already.
constexpr double kMelodyLeadSeconds = 3.2;
// By then another window has been looked into.
constexpr double kMelodySeconds = 15;
// The guests have a new stream to fetch before the chord.
constexpr double kChordLeadSeconds = 1.5;
// Sound to play past the end, while the last window is looked into.
constexpr double kTailSeconds = 5;
// The outputs' latency, and the ends of the chord in the room.
constexpr double kChordRestSeconds = 0.4;
// Even a quiet room gives more than this; a muted microphone, nothing.
constexpr float kSilentPeak = 1e-4f;
constexpr auto kSilentAfter = 1500ms;
constexpr int kMasterVolumeIntervalMs = 50;
constexpr int kCachedChunks = 12;
constexpr int kLoadIntervalMs = 1000;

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

// Of a speaker that plays the low notes alone, no code would be heard.
bool carriesCode(const SpeakerPlace& place) { return place.mix.lowpassHz == 0; }

HiddenCode::Weights codeWeights(const SpeakerPlace& place)
{
    const auto& mix = place.mix;
    return { (mix.left[0] + mix.right[0]) / 2, (mix.left[1] + mix.right[1]) / 2 };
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
    , check_(player, { [this] { return syncScene(); }, [this] { return capture_.get(); } })
{
    soundWorker_.setMaxThreadCount(1);
    timer_.setInterval(10);
    timer_.setTimerType(Qt::PreciseTimer);
    connect(&timer_, &QTimer::timeout, this, &Speakers::tick);
    loadTimer_.setInterval(kLoadIntervalMs);
    connect(&loadTimer_, &QTimer::timeout, this, &Speakers::updateLoads);
    calibrationTimer_.setInterval(100);
    connect(&calibrationTimer_, &QTimer::timeout, this, &Speakers::updateCalibration);
    testTimer_.setSingleShot(true);
    testTimer_.setInterval(kTestShown);
    connect(&testTimer_, &QTimer::timeout, this, [this] {
        tested_.clear();
        emit testedChanged();
    });
    trackTimer_.setInterval(kTrackPoll);
    connect(&trackTimer_, &QTimer::timeout, this, [this] {
        if (preparing_.valid() && preparing_.wait_for(0s) != std::future_status::ready)
            return;
        const bool ready = player_.calibrationPosition().has_value();
        if (!ready && Clock::now() < trackDeadline_)
            return;
        trackTimer_.stop();
        if (ready)
            startCalibration(trackMicrophone_);
        else
            failToCalibrate("no_track");
    });
    connect(&check_, &SyncCheck::corrected, this, &Speakers::correct);
    connect(&check_, &SyncCheck::toggled, this, &Speakers::publishMembers);
    connect(&check_, &SyncCheck::codesChanged, this, &Speakers::dropChunks);
    connect(&player_, &Playback::AudioPlayer::calibrationInterrupted, this, &Speakers::interruptCalibration);
    connect(&player_, &Playback::AudioPlayer::soundChanged, this, &Speakers::playerChanged);
    connect(&player_, &Playback::AudioPlayer::soundDiscontinuity, this, &Speakers::resetTimeline);
    connect(&player_, &Playback::AudioPlayer::preparedSoundChanged, this, &Speakers::updateNext);
}

Speakers::~Speakers()
{
    soundWorker_.clear();
    soundWorker_.waitForDone();
    dropSoundRequests();
    disconnect(&player_, nullptr, this, nullptr);
    if (calibrationRun_) {
        capture_->stop();
        if (calibrationRun_->playback)
            player_.endCalibration(true);
        }
    if (!members_.isEmpty()) {
        player_.setContinuousOutput(false);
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
    const auto formats = settings.value("formats");
    const auto level = volume.toDouble();
    if ((!on.isUndefined() && !on.isBool()) || (on.toBool() && !connected)
        || (!offset.isUndefined() && (!offset.isDouble() || !std::isfinite(offset.toDouble())))
        || (!volume.isUndefined() && (!volume.isDouble() || !std::isfinite(level) || std::trunc(level) != level))
        || (!formats.isUndefined() && !formats.isArray())
        || int(!on.isUndefined()) + int(!place.isUndefined()) + int(!offset.isUndefined()) + int(!volume.isUndefined())
                + int(!formats.isUndefined())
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
    if (formats.isArray()) {
        preference.formats.clear();
        const auto names = formats.toArray();
        for (const auto& name : names) {
            if (const auto* format = soundFormat(name.toString());
                format && !preference.formats.contains(format->format))
                preference.formats.append(format->format);
        }
    }
    const bool joining = on.toBool() && !contains(client);
    const bool timingChanged = preference.place != previous.place || preference.offsetMs != previous.offsetMs;
    if (joining || (contains(client) && timingChanged))
        cancelCalibration();
    if (preference.offsetMs != previous.offsetMs) {
        preference.glides = false;
        // One that comes with its page is only remembered: a Bluetooth
        // speaker's delay is another one by now, and nobody has heard it yet.
        if (contains(client))
            check_.trustEar(client);
        qCInfo(lcSpeakers) << "correction of" << client.left(6) << "from ms" << previous.offsetMs << "to"
                           << preference.offsetMs;
    }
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
        updateOutput();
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

void Speakers::setFormat(const QString& name)
{
    const auto* format = soundFormat(name);
    if (!format || format->format == SoundFormat::Pcm || format_ == format->format)
        return;
    format_ = format->format;
    publishMembers();
    emit membersChanged();
}

const SoundFormatInfo& Speakers::formatFor(const Preference& preference) const
{
    if (!calibrationRun_ && preference.formats.contains(format_))
        return soundFormat(format_);
    if (preference.formats.contains(SoundFormat::Flac))
        return soundFormat(SoundFormat::Flac);
    return soundFormat(SoundFormat::Pcm);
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
    check_.trustEarForAll();
    cancelCalibration();
    qCInfo(lcSpeakers) << "correction of the player from ms" << ownOffsetMs_ << "to" << offset;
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

void Speakers::test(const QString& client)
{
    if (calibrationRun_ || (!client.isEmpty() && !contains(client)))
        return;
    if (client.isEmpty()) {
        player_.playOver(CalibrationSignal::testSound(), std::max(kTestMinimumVolume, masterVolume_ * ownTrim_ / 100));
    } else {
        guestTests_.insert(client, ++tests_);
        emit changed(client, state(client));
    }
    tested_ = { client };
    testTimer_.start();
    emit testedChanged();
}

QVariantList Speakers::members() const
{
    QVariantList rows { QVariantMap { { "id", QString() }, { "own", true }, { "emoji", QString() },
        { "place", QString::fromLatin1(ownPlace_->id) }, { "offsetMs", ownOffsetMs_ }, { "volume", ownTrim_ },
        { "format", QString() } } };
    for (const auto& client : members_) {
        const auto preference = preferences_.value(client);
        rows.append(QVariantMap { { "id", client }, { "own", false }, { "emoji", QString() },
            { "place", QString::fromLatin1(preference.place->id) }, { "offsetMs", preference.offsetMs },
            { "volume", preference.volume }, { "format", QString(formatFor(preference).name) } });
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
    deliveries_.remove(client);
    telemetry_.remove(client);
    updateLoads();
    dropSoundRequests(client);
    tooQuiet_.removeOne(client);
    guestTests_.remove(client);
    check_.forget(client);
    if (members_.isEmpty())
        release();
    emit changed(client, state(client));
    emit membersChanged();
}

void Speakers::clear()
{
    cancelCalibration();
    tooQuiet_.clear();
    guestTests_.clear();
    deliveries_.clear();
    telemetry_.clear();
    updateLoads();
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
    soundWorker_.clear();
    dropSoundRequests();
    encodedChunks_.clear();
    updateOutput();
    player_.setSpeakerTrim(100);
    applyOwnPlace();
    canObserve_ = false;
    current_ = { };
    discardNext();
    promotionUntil_.reset();
    previous_ = { };
    decodeFailed_ = false;
    decodeSource_ = { };
    timeline_.discontinuity();
    lastAnchor_.reset();
    lastEvent_ = { };
}

void Speakers::setResting(bool resting)
{
    if (std::exchange(resting_, resting) == resting || members_.isEmpty())
        return;
    qCInfo(lcSpeakers) << (resting ? "nothing plays for long: letting go of the output" : "keeping the output running");
    updateOutput();
}

void Speakers::updateOutput()
{
    const bool running = !members_.isEmpty() && !resting_;
    player_.setContinuousOutput(running);
    if (running) {
        timer_.start();
        loadTimer_.start();
    } else {
        timer_.stop();
        loadTimer_.stop();
    }
}

void Speakers::resetTimeline()
{
    if (members_.isEmpty())
        return;
    promotionUntil_.reset();
    missingReadingSince_.reset();
    startContinuous_ = player_.outputHasBeenContinuous();
    timeline_.discontinuity(startContinuous_);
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
        const auto source = player_.soundDecodeSource();
        const auto total = current_.decoder ? current_.decoder->totalFrames() : std::nullopt;
        const bool promotion = player_.soundPromoted() && next_.decoder && nextInput_ == source.input;
        if (!current_.handle.isEmpty()) {
            previous_ = std::exchange(current_, { });
            previousExpires_ = Clock::now() + kPreviousLifetime;
        }
        if (promotion) {
            current_ = std::exchange(next_, { });
            nextInput_.clear();
            decodeSource_ = source;
            decodeFailed_ = false;
            if (total && timeline_.anchor() && timeline_.anchor()->rate > 0 && !calibrationRun_) {
                timeline_.advanceTrack(double(*total) / Playback::PcmDecoder::sampleRate);
                promotionUntil_ = Clock::now() + kPromotionReadingTimeout;
                publish();
            } else {
                resetTimeline();
            }
        } else {
            discardNext();
            startStream(source);
            resetTimeline();
        }
    } else if (promotionUntil_ && !player_.soundPaused()) {
        // Restart and the first new timestamp can arrive in separate events.
        // Keep the old clock through both, unless the player buffers or pauses.
        if (player_.soundBuffering())
            resetTimeline();
    } else if (wasObserving != canObserve_ || promotionUntil_) {
        resetTimeline();
        if (canObserve_) {
            if (const auto reading = player_.audiblePosition())
                observe(*reading);
        }
    }
}

void Speakers::startStream(const Playback::AudioPlayer::DecodeSource& source)
{
    decodeFailed_ = false;
    decodeSource_ = source;
    if (player_.hasSoundInput())
        startDecoder(current_, source);
}

void Speakers::startDecoder(Stream& stream, const Playback::AudioPlayer::DecodeSource& source)
{
    stream.handle = newKey();
    stream.decoder = std::make_unique<Playback::PcmDecoder>(QDir::tempPath());
    auto* decoder = stream.decoder.get();
    connect(
        decoder, &Playback::PcmDecoder::completed, decoder,
        [this, decoder] {
            if (decoder == current_.decoder.get())
                updateNext();
            else if (decoder == next_.decoder.get())
                publish();
        },
        Qt::QueuedConnection);
    connect(decoder, &Playback::PcmDecoder::failed, this, [this, decoder](const QString& message) {
        qCWarning(lcSpeakers) << "no sound for the speakers:" << message;
        if (decoder == current_.decoder.get() && player_.soundUsesDownload()) {
            decodeFailed_ = true;
            retryAt_ = Clock::now();
        } else if (decoder == next_.decoder.get()) {
            // Discard outside the decoder's error signal.
            QMetaObject::invokeMethod(
                this,
                [this, decoder = QPointer(decoder)] {
                    if (decoder && decoder == next_.decoder.get()) {
                        next_ = { };
                        publish();
                    }
                },
                Qt::QueuedConnection);
        }
    });
    // Publish the handle before setting up mpv. It can already be read,
    // yielding zero frames until the decoder writes some.
    QMetaObject::invokeMethod(
        decoder,
        [this, decoder, source] {
            if (decoder == current_.decoder.get() || decoder == next_.decoder.get())
                player_.decodeSound(*decoder, source);
        },
        Qt::QueuedConnection);
}

void Speakers::discardNext()
{
    next_ = { };
    nextInput_.clear();
}

void Speakers::updateNext()
{
    if (members_.isEmpty())
        return;
    const auto& input = player_.preparedSound();
    if (nextInput_ != input) {
        discardNext();
        if (!input.isEmpty() && current_.decoder && current_.decoder->totalFrames()) {
            nextInput_ = input;
            startDecoder(next_, { input, { } });
        }
    }
    publish();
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
    if (promotionUntil_ && now >= *promotionUntil_)
        resetTimeline();
    if (canObserve_) {
        if (const auto reading = player_.audiblePosition()) {
            missingReadingSince_.reset();
            observe(*reading);
        } else if (!promotionUntil_ && !nearPreparedBorder(now) && timeline_.hasReadings()
            && !(calibrationRun_ && calibrationRun_->chordAt)) {
            // A file can change between property reads. Give its queued
            // events time to promote the prepared stream before resetting.
            if (!missingReadingSince_)
                missingReadingSince_ = now;
            else if (now - *missingReadingSince_ >= kMissingReadingTimeout)
                resetTimeline();
        }
    }
    const auto current = anchor();
    if (timeline_.revision() != lastRevision_ || current.has_value() != lastAnchor_.has_value()
        || (current && std::abs(current->positionAt(now) - lastAnchor_->positionAt(now)) > kAnchorErrorSeconds)
        || now - lastEvent_ >= kAnchorRefresh)
        publish();
}

bool Speakers::nearPreparedBorder(Clock::time_point time) const
{
    const auto& anchor = timeline_.anchor();
    if (!next_.decoder || !current_.decoder || !anchor || anchor->rate <= 0 || calibrationRun_)
        return false;
    const auto total = current_.decoder->totalFrames();
    return total
        && std::abs(anchor->positionAt(time) - double(*total) / Playback::PcmDecoder::sampleRate)
        < kPromotionPositionTolerance;
}

void Speakers::observe(Playback::AudiblePosition reading)
{
    if (promotionUntil_) {
        const auto expected = timeline_.anchor()->positionAt(reading.time);
        if (std::abs(reading.positionSeconds - expected) > kPromotionPositionTolerance)
            return;
        qCInfo(lcSpeakers) << "prepared track position offset ms" << (reading.positionSeconds - expected) * 1000;
        promotionUntil_.reset();
    }
    // During mpv's handoff, the old file can stop reporting new audio PTS
    // while its last buffer is still playing. Carry its clock across.
    if (nearPreparedBorder(reading.time))
        return;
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
                                         << "restarts" << timeline_.revision() - startRevision_ << "continuous output"
                                         << startContinuous_;
        }
    }
    if (settled && found && revision != timeline_.revision())
        qCInfo(lcSpeakers) << "the timeline starts anew, the position was off";
}

std::optional<Speakers::Anchor> Speakers::anchor() const
{
    const auto current = timeline_.anchor();
    return (canObserve_ || promotionUntil_) && current && current->rate > 0 ? current : std::nullopt;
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
        { "tellsPace", checked(client) },
        { "glides", preference.glides },
    };
    if (const int number = guestTests_.value(client)) {
        const int volume = std::max(kTestMinimumVolume, masterVolume_ * preference.volume / 100);
        object.insert("test", QJsonObject { { "number", number }, { "gain", speakerVolumeGain(volume) } });
    }
    const auto& format = formatFor(preference);
    object.insert(
        "format", QJsonObject { { "name", QString(format.name) }, { "chunk", format.chunk }, { "lead", format.lead } });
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
    if (!calibrationRun_ && object.contains("totalFrames") && next_.decoder) {
        QJsonObject next { { "stream", next_.handle } };
        if (const auto total = next_.decoder->totalFrames())
            next.insert("totalFrames", *total);
        object.insert("next", next);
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

Playback::PcmDecoder* Speakers::decoderFor(const QString& handle) const
{
    if (current_.decoder && handle == current_.handle)
        return current_.decoder.get();
    if (next_.decoder && handle == next_.handle)
        return next_.decoder.get();
    if (previous_.decoder && handle == previous_.handle && Clock::now() < previousExpires_)
        return previous_.decoder.get();
    return nullptr;
}

int Speakers::calibrationSpeaker(const QString& client, const QString& handle) const
{
    if (!calibrationRun_ || !calibrationRun_->playback)
        return -1;
    const auto& run = *calibrationRun_;
    const auto found = run.handles.constFind(client);
    return found != run.handles.cend() && *found == handle ? run.speakers.indexOf(client) : -1;
}

qint64 Speakers::calibrationEndFrame() const
{
    const auto& run = *calibrationRun_;
    const double end = run.chordAt ? *run.chordAt + CalibrationSignal::chordSeconds + 1 : run.end + kTailSeconds;
    return qint64(std::ceil(end * Playback::PcmDecoder::sampleRate));
}

std::optional<QByteArray> Speakers::sound(
    const QString& client, const QString& handle, qint64 firstFrame, qint64 frames) const
{
    if (calibrationRun_ && calibrationRun_->playback) {
        const auto speaker = calibrationSpeaker(client, handle);
        if (speaker < 0)
            return std::nullopt;
        const auto& run = *calibrationRun_;
        const auto count = std::clamp(calibrationEndFrame() - firstFrame, qint64(0), frames);
        return run.signal.pcm(speaker, firstFrame, count, run.melody, run.chordAt);
    }
    if (auto* decoder = decoderFor(handle))
        return decoder->readFrames(firstFrame, frames);
    return std::nullopt;
}

void Speakers::report(const QString& client, const DeliveryReport& report)
{
    if (!contains(client))
        return;
    deliveries_[client].report(report, Clock::now());
}

bool Speakers::logTelemetry(const QString& client, const QJsonObject& report)
{
    const auto now = Clock::now();
    auto& count = telemetry_[client];
    if (now - count.since > 1min)
        count = { now, 0 };
    if (++count.reports > kTelemetryPerMinute)
        return false;
    // Compact JSON escapes line breaks: a guest can't forge a line of the log.
    qCInfo(lcTelemetry).noquote() << client.left(6) << QJsonDocument(report).toJson(QJsonDocument::Compact);
    return true;
}

void Speakers::updateLoads()
{
    const auto now = Clock::now();
    QHash<QString, DeliveryLoad::State> loads;
    QStringList strained;
    for (auto it = deliveries_.begin(); it != deliveries_.end(); ++it) {
        const auto state = it->state(now);
        if (!state)
            continue;
        loads.insert(it.key(), *state);
        if (state->strained())
            strained.append(QStringLiteral("%1 %2% %3 Mbit/s buffer %4 ms broke off %5")
                    .arg(it.key().left(6))
                    .arg(state->percent)
                    .arg(state->mbps, 0, 'f', 2)
                    .arg(state->bufferMs)
                    .arg(state->missed));
    }
    if (!strained.isEmpty() && now - loadLogged_ >= DeliveryLoad::window) {
        loadLogged_ = now;
        qCInfo(lcSpeakers).noquote() << "sound at risk," << loads.size()
                                     << "guests:" << strained.join(QStringLiteral("; "));
    }
    if (loads_ == loads)
        return;
    loads_ = std::move(loads);
    emit loadsChanged();
}

void Speakers::compressedSound(
    const QString& client, const QString& handle, qint64 firstFrame, const SoundFormatInfo& format, SoundReply reply)
{
    const bool calibrating = calibrationRun_ && calibrationRun_->playback;
    auto* decoder = calibrating ? nullptr : decoderFor(handle);
    if (!decoder && calibrationSpeaker(client, handle) < 0) {
        reply(SoundStatus::Gone, { }, 0);
        return;
    }
    const auto& weights = codeWeights(*preferences_.value(client).place);
    const bool coded = decoder && checked(client);
    const ChunkKey key { handle, format.format, firstFrame, coded ? check_.codeOf(client) : 0 };
    // Not std::ranges: the AppImage's libstdc++ 10 doesn't take a QList.
    const auto cached = std::find_if(
        encodedChunks_.begin(), encodedChunks_.end(), [&key](const EncodedChunk& chunk) { return chunk.key == key; });
    if (cached != encodedChunks_.end()) {
        const auto chunk = *cached;
        encodedChunks_.erase(cached);
        encodedChunks_.append(chunk);
        reply(SoundStatus::Ready, chunk.bytes, chunk.frames);
        return;
    }
    const auto pending = waitingForSound_.find(key);
    if (pending != waitingForSound_.end()) {
        pending->append({ client, std::move(reply) });
        return;
    }

    const auto total = decoder ? decoder->totalFrames() : std::optional(calibrationEndFrame());
    const auto available = decoder ? decoder->availableFrames() : *total;
    const auto frames = total ? std::clamp(*total - firstFrame, qint64(0), qint64(format.chunk)) : format.chunk;
    // When EOF is unknown, wait for the real tail. Padding a short read
    // would change the sound under the same handle once decoding catches up.
    const auto needed
        = total ? std::min(*total - firstFrame, qint64(format.chunk + format.tail)) : format.chunk + format.tail;
    // The code is made from the music around as well.
    const auto awaited = total ? std::min(*total - firstFrame, needed + HiddenCode::margin) : needed + HiddenCode::margin;
    if (!frames || available - firstFrame < (coded ? awaited : needed)) {
        reply(SoundStatus::Ready, { }, 0);
        return;
    }
    const auto start = std::max(qint64(0), firstFrame - format.lead);
    const auto count = firstFrame - start + needed;
    auto pcm = sound(client, handle, start, count);
    if (!pcm || pcm->size() != count * Playback::PcmDecoder::bytesPerFrame) {
        reply(SoundStatus::Ready, { }, 0);
        return;
    }
    if (coded) {
        constexpr auto frameBytes = Playback::PcmDecoder::bytesPerFrame;
        const auto before = std::min(start, qint64(HiddenCode::margin));
        QByteArray around((HiddenCode::margin - before) * frameBytes, char(0));
        around += decoder->readFrames(start - before, before + count + HiddenCode::margin);
        around = around.leftJustified((count + 2 * HiddenCode::margin) * frameBytes, char(0), true);
        *pcm = HiddenCode::under(around, key.code, start, weights, check_.levelDb());
    }
    if (format.lead)
        pcm->prepend(QByteArray((format.lead - firstFrame + start) * Playback::PcmDecoder::bytesPerFrame, char(0)));
    const auto window = format.lead + format.chunk + format.tail;
    if (format.tail)
        pcm->append(window * Playback::PcmDecoder::bytesPerFrame - pcm->size(), char(0));

    waitingForSound_.insert(key, { WaitingGuest { client, std::move(reply) } });
    soundWorker_.start([this, key, pcm = std::move(*pcm), frames = int(frames)] {
        auto bytes = encodeSound(key.format, pcm);
        QMetaObject::invokeMethod(
            this,
            [this, key, bytes = std::move(bytes), frames]() mutable { finishSound(key, std::move(bytes), frames); },
            Qt::QueuedConnection);
    });
}

void Speakers::finishSound(const ChunkKey& key, QByteArray bytes, int frames)
{
    const auto guests = waitingForSound_.take(key);
    auto status = bytes.isEmpty() ? SoundStatus::Failed : SoundStatus::Ready;
    const bool ordinary = !(calibrationRun_ && calibrationRun_->playback) && decoderFor(key.handle);
    const bool valid = ordinary || std::any_of(guests.cbegin(), guests.cend(), [this, &key](const WaitingGuest& guest) {
        return calibrationSpeaker(guest.client, key.handle) >= 0;
    });
    if (!valid)
        status = SoundStatus::Gone;
    if (status == SoundStatus::Ready) {
        encodedChunks_.removeIf([this](const EncodedChunk& chunk) {
            const auto& handle = chunk.key.handle;
            return !decoderFor(handle)
                && !(calibrationRun_
                    && std::ranges::find(calibrationRun_->handles, handle) != calibrationRun_->handles.cend());
        });
        int count = 0;
        for (auto iter = encodedChunks_.rbegin(); iter != encodedChunks_.rend(); ++iter) {
            if (iter->key.handle == key.handle && iter->key.format == key.format && iter->key.code == key.code && ++count == kCachedChunks) {
                encodedChunks_.erase(std::next(iter).base());
                break;
            }
        }
        encodedChunks_.append({ key, bytes, frames });
    }
    for (const auto& guest : guests)
        guest.reply(status, bytes, frames);
}

void Speakers::dropSoundRequests(const QString& client)
{
    QList<WaitingGuest> dropped;
    if (client.isEmpty()) {
        const auto waiting = std::exchange(waitingForSound_, { });
        for (const auto& guests : waiting)
            dropped.append(guests);
    } else {
        for (auto& guests : waitingForSound_) {
            guests.removeIf([&](const WaitingGuest& guest) {
                if (guest.client != client)
                    return false;
                dropped.append(guest);
                return true;
            });
        }
    }
    for (const auto& guest : dropped)
        guest.reply(client.isEmpty() ? SoundStatus::Gone : SoundStatus::Left, { }, 0);
}

void Speakers::dropChunks() { encodedChunks_.clear(); }

// Whether its sound carries a code to find it by.
bool Speakers::checked(const QString& client) const
{
    const auto preference = preferences_.value(client);
    return check_.isOn() && !calibrationRun_ && contains(client) && carriesCode(*preference.place)
        && formatFor(preference).format != SoundFormat::Pcm;
}

std::optional<SyncCheck::Scene> Speakers::syncScene() const
{
    const auto timing = anchor();
    const auto total = current_.decoder ? current_.decoder->totalFrames() : std::nullopt;
    if (calibrationRun_ || !timing || !total || promotionUntil_ || !carriesCode(*ownPlace_))
        return std::nullopt;
    SyncCheck::Scene scene { current_.handle, current_.decoder.get(), *total, *timing, codeWeights(*ownPlace_),
        ownOffsetMs_, { } };
    for (const auto& member : members_) {
        const auto preference = preferences_.value(member);
        const int volume = masterVolume_ * preference.volume / 100;
        if (checked(member) && volume > 0)
            scene.guests.append({ member, codeWeights(*preference.place), preference.offsetMs,
                double(preference.place->delayMs), volume });
    }
    return scene;
}

void Speakers::correct(const QString& client, double offsetMs)
{
    if (!contains(client) || calibrationRun_)
        return;
    auto& preference = preferences_[client];
    const double before = std::exchange(preference.offsetMs, clampedSpeakerOffset(offsetMs));
    if (preference.offsetMs == before)
        return;
    preference.glides = true;
    qCInfo(lcSpeakers) << "correction of" << client.left(6) << "by the microphone from ms" << before << "to"
                       << preference.offsetMs;
    emit changed(client, state(client));
    emit membersChanged();
}

QVariantList Speakers::microphones() const
{
    return capture_ ? capture_->devices() : QVariantList();
}

void Speakers::setCalibrationCapture(std::unique_ptr<MicrophoneCapture> capture)
{
    cancelCalibration();
    check_.interrupt();
    capture_ = std::move(capture);
}

void Speakers::setCalibration(const QString& state, double progress, const QString& error,
    const QStringList& speakers, double spreadMs, const QStringList& quiet, bool loud,
    const QStringList& uneven, const QStringList& limited)
{
    const QVariantMap value { { "state", state }, { "progress", progress }, { "error", error },
        { "speakers", speakers }, { "spreadMs", spreadMs }, { "quiet", quiet }, { "loud", loud },
        { "uneven", uneven }, { "limited", limited }, { "level", state == QLatin1String("running") ? microphoneMeter_.level() : 0.0 },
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
    // With nothing loaded there is no need for a track: the calibration sounds
    // in place of silence as well.
    if (!player_.loaded()) {
        const double seconds = CalibrationSignal::duration(CalibrationSignal::maxWindows) + CalibrationSignal::marginMs / 1000.0 + kChordLeadSeconds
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
    if (!CalibrationSignal::prepared(sources.size())) {
        preparing_ = std::async(std::launch::async, [count = sources.size()] { CalibrationSignal::prepare(count); });
        trackMicrophone_ = microphone;
        trackDeadline_ = Clock::now() + kTrackWait;
        trackTimer_.start();
        setCalibration("running");
        return;
    }
    QList<QString> speakers { QString() };
    QHash<QString, QString> handles;
    for (const auto& member : members_) {
        speakers.append(member);
        handles.insert(member, newKey());
    }
    // It has the track's own time, so it starts where the track does.
    const double lastSecond = (position->durationMs - CalibrationSignal::marginMs) / 1000.0;
    int windows = CalibrationSignal::maxWindows;
    while (CalibrationSignal::duration(windows) > lastSecond && windows > CalibrationSignal::minWindows)
        --windows;
    const double end = CalibrationSignal::duration(windows);
    if (end > lastSecond) {
        failToCalibrate("no_track");
        return;
    }
    check_.interrupt();
    const QString error = capture_->start(microphone, end + 2 * kCalibrationStartup.count());
    if (!error.isEmpty()) {
        failToCalibrate(error);
        return;
    }
    microphoneMeter_.reset();
    microphoneSilent_ = false;
    signals_.clear();
    sounding_.clear();
    const int volume = std::clamp(masterVolume_, kCalibrationMinimumVolume, CalibrationTuning::maxVolume);
    // The source shifts start everyone together whatever the old offsets. In normal
    // playback the same correction is relative to the player's own offset.
    CalibrationTuning tuning(speakers.size(), volume,
        -speakerOffsetMaxMs - ownOffsetMs_, speakerOffsetMaxMs - ownOffsetMs_);
    calibrationRun_ = CalibrationRun { CalibrationSignal(sources), std::move(speakers), std::move(handles), lastSecond, end,
        Clock::now() + kCalibrationStartup, std::move(tuning) };
    const auto& run = *calibrationRun_;
    ++timingRevision_;
    if (!player_.setSpeakerMix(std::nullopt)
        || !player_.beginCalibration(run.signal.pcm(0, 0, calibrationEndFrame(), run.melody), volume)) {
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
        stopCapture();
        restoreCalibration(restorePosition);
        calibrationRun_.reset();
        publishMembers();
        emit membersChanged();
    }
    calibrationTimer_.stop();
    setCalibration("failed", 0, "interrupted");
}

// For finding out why someone wasn't heard: with CLOUDMUS_CALIBRATION_DIR set,
// what the microphone recorded is kept there.
MicrophoneCapture::Recording Speakers::stopCapture()
{
    auto recording = capture_->stop();
    const QString directory = qEnvironmentVariable("CLOUDMUS_CALIBRATION_DIR");
    if (directory.isEmpty() || recording.samples.empty())
        return recording;
    const auto& run = *calibrationRun_;
    QFile file(QDir(directory).filePath(
        QDateTime::currentDateTime().toString(QStringLiteral("'calibration-'yyyyMMdd-HHmmss'.f32'"))));
    if (!QDir().mkpath(directory) || !file.open(QIODevice::WriteOnly)
        || file.write(reinterpret_cast<const char*>(recording.samples.data()),
               qint64(recording.samples.size() * sizeof(float)))
            < 0) {
        qCWarning(lcSpeakers) << "can't keep the recording:" << file.errorString();
        return recording;
    }
    const double start = run.origin ? std::chrono::duration<double>(*run.origin - recording.firstSample).count() : 0;
    qCInfo(lcSpeakers) << "calibration recording" << file.fileName() << "rate" << recording.sampleRate << "starts at"
                       << start << "interrupted" << recording.interrupted;
    return recording;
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
    microphoneMeter_.add(peak);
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
            : CalibrationSignal::sounds(index, seconds);
        if (sounds)
            sounding_.append(run.speakers[index]);
    }
}

void Speakers::applyWindow(const CalibrationSignal::Detection& detection, double position)
{
    auto& run = *calibrationRun_;
    const auto previous = run.tuning.speakers();
    run.tuning.update(detection);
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
        if (arrival.delayMs)
            run.lateMs[index] = *arrival.delayMs;
        qCInfo(lcSpeakers).noquote() << "calibration window" << run.window + 1 << "at s" << run.windowAt << "speaker"
            << (id.isEmpty() ? "player" : id) << "level dB" << speaker.levelDb << "signal dB" << db << "peak dB"
            << arrival.peakDb << "over dB" << arrival.overDb << "volume" << before.volume << "lateness ms"
            << (arrival.delayMs ? QString::number(*arrival.delayMs, 'f', 2) : QStringLiteral("-"))
            << (arrival.steady ? "steady" : "unsteady") << "applied correction ms" << before.correctionMs
            << (arrival.clipped ? "clipped" : speaker.givenUp ? "unheard at maximum" : volume || offset ? "adjust"
                : run.tuning.unsteady(index) ? "measure again" : "matched")
            << "next volume" << speaker.volume << "next correction ms" << speaker.correctionMs;
    }

    if (volumeChanged || offsetsChanged)
        emit membersChanged();
    ++run.window;
    run.windowAt = position
        + (offsetsChanged ? kOffsetSettlingSeconds : volumeChanged ? kVolumeSettlingSeconds : 0);
    const double from = position + kMelodyLeadSeconds;
    run.melody.head(from, int(std::lround(run.tuning.settled() * CalibrationSignal::Melody::top)));
    const auto first = qint64(from * CalibrationCode::rate);
    const auto last = std::min(first + qint64(kMelodySeconds * CalibrationCode::rate), calibrationEndFrame());
    player_.changeCalibration(first, run.signal.pcm(0, first, std::max(qint64(0), last - first), run.melody));
    if (speakers.first().volume != previous.first().volume)
        player_.setCalibrationVolume(speakers.first().volume);
    if (volumeChanged || offsetsChanged)
        publishMembers();
}

void Speakers::updateCalibration()
{
    auto& run = *calibrationRun_;
    const auto now = Clock::now();
    const auto timing = anchor();
    if (run.chordAt) {
        const double end = *run.chordAt + CalibrationSignal::chordSeconds + kChordRestSeconds;
        if (now >= run.deadline || (timing && timing->positionAt(now) >= end))
            finishCalibration();
        else if (timing) {
            updateSounding(timing->positionAt(now));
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

    const auto position = timing->positionAt(now);
    if (!run.origin) {
        // Let the timeline settle after the seek before estimating where the
        // start lies in the recording. The first window is still seconds away.
        if (position < 0.35) {
            if (now >= run.deadline)
                interruptCalibration(true);
            return;
        }
    }
    // An output is off at first: the latest is the best till it's needed.
    if (run.window == 0 && !detection_.valid())
        run.origin = now - std::chrono::duration_cast<Clock::duration>(std::chrono::duration<double>(position));
    if (detection_.valid() && detection_.wait_for(0s) == std::future_status::ready) {
        applyWindow(detection_.get(), position);
        if (run.tuning.finished() || run.windowAt + CalibrationCode::windowSeconds + kCaptureSeconds > run.end) {
            if (!startChord(position))
                finishCalibration();
            return;
        }
    }
    if (!detection_.valid() && position >= run.windowAt + CalibrationCode::windowSeconds + kCaptureSeconds) {
        auto recording = capture_->recorded();
        if (recording.samples.empty()) {
            if (position >= run.end)
                interruptCalibration(true);
            return;
        }
        const double start = std::chrono::duration<double>(*run.origin - recording.firstSample).count();
        QList<double> corrections;
        for (const auto& speaker : run.tuning.speakers())
            corrections.append(speaker.correctionMs);
        detection_ = std::async(std::launch::async, [signal = run.signal, recording = std::move(recording), start,
                                                       from = run.windowAt, corrections = std::move(corrections)] {
            return signal.detect(recording.samples, recording.sampleRate, start + from, from, corrections);
        });
    }
    updateSounding(position);
    run.progress = std::max(run.progress, std::clamp(position / run.end, 0.0, 1.0));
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
        || !player_.setCalibrationFilter(CalibrationSignal::playerChordFilter(at)))
        return false;
    stopCapture();
    microphoneMeter_.reset();
    sounding_.clear();
    run.chordAt = at;
    run.deadline = Clock::now() + kCalibrationStartup + 1s;
    // The guests drop what they have fetched ahead.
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
    if (!calibrationRun_->chordAt && stopCapture().interrupted) {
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
            preference.glides = false;
            if (speaker.hasCorrection)
                preference.offsetMs = clampedSpeakerOffset(ownOffsetMs_ + speaker.correctionMs);
            preference.volume = *trims[index];
        }
    }
    tooQuiet_ = missing + quiet;
    if (missing.isEmpty() && unsteady.isEmpty())
        check_.trustCalibration();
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
