#include "AudioPlayer.h"

#include <clocale>
#include <cmath>
#include <cstring>
#include <numbers>
#include <utility>

#include <QByteArray>
#include <QDataStream>
#include <QDir>
#include <QFileInfo>
#include <QLoggingCategory>
#include <QMetaObject>
#include <QNetworkProxy>
#include <QTimer>
#include <QUrl>

#include <mpv/client.h>

#ifdef Q_OS_ANDROID
#include <mpv/stream_cb.h>
#include <poll.h>
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <cerrno>
#endif

#include "PcmDecoder.h"
#include "StreamDownload.h"
#include "StreamRelay.h"
#include "WaveFile.h"

namespace Playback {

namespace {
Q_LOGGING_CATEGORY(lcAudioPlayer, "cloudmus.playback.audio")

// A loudness analyzer on a side branch: what's played goes through `anull`
// untouched (checked bit-exact), a copy is mixed to mono, split into the
// full band (channel 1) and the bass below 150 Hz (channel 2), cut into
// 1024-sample frames (~23 ms) and measured; ametadata prints each frame's
// timestamp and levels to mpv's log, where LevelFeed picks them up (see
// takeLevels()). Uses filters also available in older system FFmpeg builds.
// "@cmlevel" labels it for `af remove`.
constexpr char kLevelFilterLabel[] = "@cmlevel";
constexpr char kSpeakerFilterLabel[] = "@cmspeaker";
constexpr char kCalibrationFilterLabel[] = "@cmcalibration";
constexpr char kLevelFilter[] = "@cmlevel:lavfi=[asplit[play][an];"
                                "[an]pan=mono|c0=0.5*c0+0.5*c1,asplit[full][low];"
                                "[low]lowpass=f=150[bass];"
                                "[full][bass]join=inputs=2:channel_layout=stereo,asetnsamples=n=1024:p=0,"
                                "astats=metadata=1:reset=1,"
                                "ametadata=mode=print:key=lavfi.astats.1.RMS_level,"
                                "ametadata=mode=print:key=lavfi.astats.2.RMS_level,anullsink;"
                                "[play]anull]";

// The fade's floor: mpv's volume-gain goes no lower by default, and it's
// below anything audible.
constexpr double kSilentDb = -96.0;
// A step of the fade: finer than an OpenSL chunk of 256 frames, so each
// chunk the output takes has a level of its own.
constexpr int kFadeTickMs = 4;
constexpr int kSpeakerTrimRampMs = 40;
// Ducking under the logo's sound: down quickly so it doesn't fight the
// music, up more slowly so the return isn't a jolt.
constexpr int kDuckTickMs = 16;
constexpr int kDuckDownMs = 300;
constexpr int kDuckUpMs = 800;
// The share of the music's volume left while ducked.
constexpr double kDuckedShare = 0.2;
constexpr auto kContinuousWarmup = std::chrono::seconds(3);
// The silence that holds the output open goes round and round; its length
// matters to nobody.
constexpr int kHoldSeconds = 60;
// Marks the reply to the command that loads it (0: every other command).
constexpr uint64_t kHoldReply = 1;

// Stereo silence as a file, for a guest's decoder reads it as any other. Its
// zeros are left to the file system, which mostly doesn't even store them.
std::unique_ptr<QTemporaryFile> makeSilence(int seconds)
{
    const quint32 bytes = quint32(seconds) * 48000 * 4;
    auto file = std::make_unique<QTemporaryFile>(QDir::tempPath() + QStringLiteral("/cloudmus-silence-XXXXXX.wav"));
    if (!file->open() || file->write(waveHeader(2, bytes)) != waveHeaderBytes || !file->resize(waveHeaderBytes + bytes)) {
        qCWarning(lcAudioPlayer) << "no silence to play:" << file->errorString();
        return { };
    }
    file->close();
    return file;
}

std::unique_ptr<QTemporaryFile> makeSound(const QByteArray& pcm, quint16 channels)
{
    auto file = std::make_unique<QTemporaryFile>(QDir::tempPath() + QStringLiteral("/cloudmus-sound-XXXXXX.wav"));
    if (!file->open() || file->write(waveHeader(channels, quint32(pcm.size()))) != waveHeaderBytes
        || file->write(pcm) != pcm.size() || !file->flush()) {
        qCWarning(lcAudioPlayer) << "no sound to play:" << file->errorString();
        return { };
    }
    file->close();
    return file;
}
}

AudioPlayer::AudioPlayer(QObject* parent, const QByteArray& audioOutput)
    : QObject(parent)
{
    // libmpv requires LC_NUMERIC == "C" before mpv_create() — it parses/
    // formats numeric option values with the C locale's decimal point, and
    // silently misbehaves (crashes, in practice) if Qt or the environment
    // has switched it to something else (a comma-decimal locale here).
    std::setlocale(LC_NUMERIC, "C");

    mpv_ = mpv_create();

    // Audio only: no video output means no GPU context ever gets created
    // for it (see git log for why that matters on hybrid Intel+NVIDIA
    // laptops). Native PipeWire first: through pipewire-pulse the same
    // playback costs ~3x the CPU (7.8% vs 2.6% of a core, measured on
    // libmpv 0.41 with a Bluetooth sink) — libpulse wakes ~400 times a
    // second. It was dropped once (commit 322cd07): a libpipewire bundled
    // with the app and a system server of another version break locking
    // inside pw_stream_*. A build against the system's libmpv is safe; a
    // bundle isn't, so the AppImage builds libmpv with pulse/alsa only. A libmpv
    // without pipewire skips the unknown entry anyway.
    QByteArray output = audioOutput;
    if (qEnvironmentVariableIsSet("APPIMAGE") && output.startsWith("pipewire,"))
        output.remove(0, int(sizeof("pipewire,")) - 1);
    mpv_set_option_string(mpv_, "vid", "no");
    mpv_set_option_string(mpv_, "ao", output.constData());
    mpv_set_option_string(mpv_, "gapless-audio", "yes");
    // mpv's default of 100 ms makes PipeWire run its whole graph at the largest
    // buffer (2048 frames), and any stream that asks for less, such as the level
    // meters of Plasma's volume widget, switches it to 1024 and back. EasyEffects
    // drops out at each switch. With 60 ms the graph is at 1024 from the start.
    // Only the pulse output reads this: the pipewire one asks for no latency.
    mpv_set_option_string(mpv_, "pulse-buffer", "60");
    // Without these, mpv reports itself to PipeWire/Pulse (and thus to the
    // desktop's per-stream volume widget) as "mpv" playing a title derived
    // from the raw stream URL, with mpv's default "${media-title} - mpv"
    // title template tacking " - mpv" onto the end.
    mpv_set_option_string(mpv_, "audio-client-name", "CloudMus");
    mpv_set_option_string(mpv_, "title", "${media-title}");

    // The AppImage's libavformat and Qt share OpenSSL 3, but the default
    // CA path still varies between distros. Reuse the bundled certifi CA
    // list for mpv's HTTPS streams rather than rely on a host-specific
    // trust-store path or ship a second certificate list. Windows uses
    // schannel and its system trust store without a bundled CA file.
    QByteArray tlsCaFile = qgetenv("CLOUDMUS_TLS_CA_FILE");
    if (!tlsCaFile.isEmpty()) {
        mpv_set_option_string(mpv_, "tls-ca-file", tlsCaFile.constData());
    }

    if (mpv_initialize(mpv_) < 0) {
        qCWarning(lcAudioPlayer) << "mpv_initialize failed";
    }

    mpv_observe_property(mpv_, 0, "paused-for-cache", MPV_FORMAT_FLAG);
    mpv_observe_property(mpv_, 0, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(mpv_, 0, "duration", MPV_FORMAT_DOUBLE);
    // How far into the track the demuxer cache reaches; unavailable (NONE)
    // without a cache, e.g. for a local file.
    mpv_observe_property(mpv_, 0, "demuxer-cache-time", MPV_FORMAT_DOUBLE);
    mpv_set_wakeup_callback(mpv_, &AudioPlayer::mpvWakeup, this);

    fadeTimer_ = new QTimer(this);
    fadeTimer_->setTimerType(Qt::PreciseTimer);
    fadeTimer_->setInterval(kFadeTickMs);
    connect(fadeTimer_, &QTimer::timeout, this, &AudioPlayer::onFadeTick);
    duckTimer_ = new QTimer(this);
    duckTimer_->setTimerType(Qt::PreciseTimer);
    duckTimer_->setInterval(kDuckTickMs);
    connect(duckTimer_, &QTimer::timeout, this, &AudioPlayer::onDuckTick);
    speakerTrimTimer_ = new QTimer(this);
    speakerTrimTimer_->setTimerType(Qt::PreciseTimer);
    speakerTrimTimer_->setInterval(kFadeTickMs);
    connect(speakerTrimTimer_, &QTimer::timeout, this, &AudioPlayer::onSpeakerTrimTick);
    settleTimer_ = new QTimer(this);
    settleTimer_->setSingleShot(true);
    settleTimer_->setTimerType(Qt::PreciseTimer);
    connect(settleTimer_, &QTimer::timeout, this, &AudioPlayer::runQueued);

    // mpv's own internal log (network/demuxer/protocol errors — much more
    // specific than the generic mpv_error_string() surfaced from
    // MPV_END_FILE_REASON_ERROR, e.g. "unrecognized file format" gives no
    // hint of *why* on its own) forwarded through the same logging
    // category, warn/error at qCWarning, everything else at qCDebug.
    mpv_request_log_messages(mpv_, "info");
}

AudioPlayer::~AudioPlayer()
{
    if (over_)
        mpv_terminate_destroy(over_);
    mpv_set_wakeup_callback(mpv_, nullptr, nullptr);
    mpv_terminate_destroy(mpv_);
}

void AudioPlayer::mpvWakeup(void* ctx)
{
    // Called from one of libmpv's internal threads — never touch mpv_ here,
    // just hop to the GUI thread where processMpvEvents() actually drains
    // the queue.
    QMetaObject::invokeMethod(static_cast<AudioPlayer*>(ctx), "processMpvEvents", Qt::QueuedConnection);
}

void AudioPlayer::processMpvEvents()
{
    for (;;) {
        mpv_event* event = mpv_wait_event(mpv_, 0);
        if (event->event_id == MPV_EVENT_NONE)
            break;
        handleEvent(*event);
    }
}

void AudioPlayer::handleEvent(const mpv_event& event)
{
    switch (event.event_id) {
        case MPV_EVENT_START_FILE:
            soundEntry_ = static_cast<const mpv_event_start_file*>(event.data)->playlist_entry_id;
            // Entries are numbered as they are added, and never played again.
            holdEntries_.removeIf([this](qint64 entry) { return entry < soundEntry_; });
            calibrationRestoring_ = false;
            waitForSound();
            if (holding()) {
                leaveHold();
                break;
            }
            if (preparedQueued_) {
                const QByteArray title = preparedTitle_.toUtf8();
                mpv_set_property_string(mpv_, "force-media-title", title.constData());
            }
            break;

        case MPV_EVENT_COMMAND_REPLY: {
            if (event.reply_userdata != kHoldReply)
                break;
            // It comes before the entry can start.
            const auto* result = &static_cast<const mpv_event_command*>(event.data)->result;
            if (event.error < 0 || result->format != MPV_FORMAT_NODE_MAP)
                break;
            for (int i = 0; i < result->u.list->num; ++i) {
                const auto& value = result->u.list->values[i];
                if (std::strcmp(result->u.list->keys[i], "playlist_entry_id") == 0 && value.format == MPV_FORMAT_INT64)
                    holdEntries_.append(value.u.int64);
            }
            break;
        }

        case MPV_EVENT_FILE_LOADED:
            if (preparedPromoting_ && !holding()) {
                const char* args[] = { "playlist-clear", nullptr };
                mpv_command_async(mpv_, 0, args);
                preparedPromoting_ = false;
                loadHold("append");
            }
            break;

        case MPV_EVENT_IDLE:
            continuousSince_.reset();
            break;

        case MPV_EVENT_AUDIO_RECONFIG:
            // mpv tears down a file's filter chain before END_FILE. The
            // prepared track can still use the same physical output.
            if (continuous_ && soundReady_ && preparedQueued_ && !soundPaused_ && !audiblePosition())
                break;
            if (soundReady_)
                emit soundDiscontinuity();
            break;

        case MPV_EVENT_PLAYBACK_RESTART: {
            if (holding()) {
                if (continuous_ && !continuousSince_)
                    continuousSince_ = AudiblePosition::Clock::now();
                break;
            }
            if (stopped_)
                break;
            startPositionMs_.reset();
            awaitingRestart_ = false;
            // The reported position while paused can include output buffers.
            // Keep the restored position frozen in the view until resume.
            if (!paused_)
                calibrationRestoring_ = false;
            const bool pausedForOutput = calibrationRestorePosition_ ? soundPaused_ : paused_;
            if (fadeMs_ > 0 && !pausedForOutput && !deferring_)
                fadeTo(1.0);
            soundReady_ = hasSoundInput();
            if (continuous_ && !continuousSince_ && soundReady_)
                continuousSince_ = AudiblePosition::Clock::now();
            emit soundChanged();
            if (std::exchange(trackStarting_, false) && !silence_)
                emit started();
            break;
        }

        case MPV_EVENT_END_FILE: {
            if (stopped_)
                break;
            const auto* data = static_cast<mpv_event_end_file*>(event.data);
            if (holdEntries_.contains(data->playlist_entry_id))
                break;
            if (data->reason == MPV_END_FILE_REASON_EOF || data->reason == MPV_END_FILE_REASON_ERROR) {
                interruptCalibration(false);
                if (data->reason != MPV_END_FILE_REASON_EOF || !preparedQueued_ || !continuous_)
                    waitForSound();
            }
            if (data->reason == MPV_END_FILE_REASON_EOF) {
                // Nothing heard until the next file (queued or not) restarts:
                // a change now has no sound to fade out.
                awaitingRestart_ = true;
                const auto generation = soundGeneration_;
                if (!silence_)
                    emit endOfFile();
                if (soundGeneration_ == generation)
                    waitForSound();
            } else if (data->reason == MPV_END_FILE_REASON_ERROR) {
                awaitingRestart_ = true;
                const QString message = QString::fromUtf8(mpv_error_string(data->error));
                qCWarning(lcAudioPlayer) << "playback failed:" << message;
                Failure failure = Failure::Stream;
                if (data->error == MPV_ERROR_LOADING_FAILED || data->error == MPV_ERROR_UNKNOWN_FORMAT)
                    failure = Failure::File;
                else if (data->error == MPV_ERROR_AO_INIT_FAILED)
                    failure = Failure::Output;
                if (!silence_)
                    emit failed(message, failure);
            }
            // STOP/QUIT/REDIRECT are our own doing (stop()/next loadfile) — no
            // signal, same as the old QMediaPlayer wrapper's stop() not firing
            // endOfFile().
            break;
        }

        case MPV_EVENT_LOG_MESSAGE: {
            const auto* msg = static_cast<mpv_event_log_message*>(event.data);
            if (std::strcmp(msg->level, "v") == 0) {
                // Asked for only for the analyzer's lines (setLevelsEnabled());
                // the rest of mpv's verbose chatter stays out of our log.
                if (std::strcmp(msg->prefix, "ffmpeg") == 0)
                    levelFeed_.addLogLine(QByteArrayView(msg->text));
                break;
            }
            const QString text = QString::fromUtf8(msg->text).trimmed();
            if (text.isEmpty())
                break;
            // AUDIO_RECONFIG also covers the filter chain. mpv logs this
            // line only when it opens a physical audio output.
            if (continuous_ && std::strcmp(msg->prefix, "cplayer") == 0 && text.startsWith("AO: ["))
                continuousSince_ = AudiblePosition::Clock::now();
            if (std::strcmp(msg->level, "error") == 0 || std::strcmp(msg->level, "warn") == 0)
                qCWarning(lcAudioPlayer) << "[mpv]" << text;
            else
                qCDebug(lcAudioPlayer) << "[mpv]" << text;
            break;
        }

        case MPV_EVENT_PROPERTY_CHANGE: {
            const auto* prop = static_cast<mpv_event_property*>(event.data);
            if (std::strcmp(prop->name, "paused-for-cache") == 0) {
                const bool buffering = prop->format == MPV_FORMAT_FLAG && *static_cast<int*>(prop->data);
                if (std::exchange(soundBuffering_, buffering) != buffering)
                    emit soundChanged();
                break;
            }
            if (std::strcmp(prop->name, "demuxer-cache-time") == 0) {
                const qint64 ms = prop->format == MPV_FORMAT_DOUBLE && !holding()
                    ? static_cast<qint64>(*static_cast<double*>(prop->data) * 1000.0)
                    : -1;
                // It moves with every packet read; a quarter second is finer
                // than a slider pixel anyway.
                if ((ms < 0) != (lastBufferedMs_ < 0) || qAbs(ms - lastBufferedMs_) >= 250) {
                    lastBufferedMs_ = ms;
                    if (!silence_)
                        emit bufferedChanged(ms);
                }
                break;
            }
            if (prop->format != MPV_FORMAT_DOUBLE || holding())
                break;
            const qint64 ms = static_cast<qint64>(*static_cast<double*>(prop->data) * 1000.0);
            if (std::strcmp(prop->name, "time-pos") == 0)
                lastPositionMs_ = ms;
            else if (std::strcmp(prop->name, "duration") == 0)
                lastDurationMs_ = ms;
            else
                break;
            // A position queued by the silence file can arrive after it has
            // been unloaded, when silence_ is already clear.
            if (!stopped_ && !calibrationRestorePosition_ && !calibrationRestoring_ && !silence_) {
                const auto position = soundPaused_ && continuous_
                    ? pausedSeekPosition_.value_or(lastPositionMs_)
                    : lastPositionMs_;
                emit positionChanged(position, lastDurationMs_);
            }
            break;
        }

        default:
            break;
    }
}

void AudioPlayer::setStartPosition(qint64 positionMs)
{
    startPositionMs_ = positionMs;
}

bool AudioPlayer::isLocalInput(const QUrl& url)
{
#ifdef Q_OS_ANDROID
    if (url.scheme() == QStringLiteral("content"))
        return true;
#endif
    return url.isLocalFile();
}

#ifdef Q_OS_ANDROID
namespace {
struct ContentFile {
    int fd;
    qint64 size;
    bool seekable;
    std::atomic<bool> cancelled { false };
};

int64_t readContent(void* cookie, char* buffer, uint64_t size)
{
    auto* file = static_cast<ContentFile*>(cookie);
    if (!file->seekable) {
        // A content provider may stream through a pipe. Poll so a changed
        // track can cancel the read even when the provider sends no data.
        pollfd info { file->fd, POLLIN, 0 };
        while (!file->cancelled.load()) {
            const int ready = ::poll(&info, 1, 100);
            if (ready > 0)
                break;
            if (ready < 0 && errno != EINTR)
                return MPV_ERROR_GENERIC;
        }
    }
    if (file->cancelled.load())
        return MPV_ERROR_GENERIC;
    ssize_t result;
    do {
        result = ::read(file->fd, buffer, size_t(size));
    } while (result < 0 && errno == EINTR);
    return result;
}

int64_t seekContent(void* cookie, int64_t position)
{
    const auto offset = ::lseek(static_cast<ContentFile*>(cookie)->fd, position, SEEK_SET);
    return offset < 0 ? MPV_ERROR_UNSUPPORTED : offset;
}

int64_t sizeContent(void* cookie) { return static_cast<ContentFile*>(cookie)->size; }

void cancelContent(void* cookie) { static_cast<ContentFile*>(cookie)->cancelled.store(true); }

void closeContent(void* cookie)
{
    auto* file = static_cast<ContentFile*>(cookie);
    ::close(file->fd);
    delete file;
}
}

void AudioPlayer::setContentOpener(ContentOpener opener)
{
    contentOpener_ = std::move(opener);
    registerContentInput(mpv_, &contentOpener_);
}

void AudioPlayer::registerContentInput(mpv_handle* mpv, ContentOpener* opener)
{
    const int error
        = mpv_stream_cb_add_ro(mpv, "content", opener, [](void* user, char* uri, mpv_stream_cb_info* info) -> int {
              const auto& open = *static_cast<ContentOpener*>(user);
              if (!open)
                  return MPV_ERROR_LOADING_FAILED;
              const int fd = open(QString::fromUtf8(uri));
              if (fd < 0)
                  return MPV_ERROR_LOADING_FAILED;
              struct stat metadata { };
              const bool seekable = ::lseek(fd, 0, SEEK_CUR) >= 0;
              const bool sized = ::fstat(fd, &metadata) == 0 && S_ISREG(metadata.st_mode);
              info->cookie = new ContentFile { fd, sized ? metadata.st_size : MPV_ERROR_UNSUPPORTED, seekable };
              info->read_fn = readContent;
              info->seek_fn = seekable ? seekContent : nullptr;
              info->size_fn = sized ? sizeContent : nullptr;
              info->close_fn = closeContent;
              info->cancel_fn = cancelContent;
              return 0;
          });
    if (error < 0)
        qCWarning(lcAudioPlayer) << "content stream registration failed:" << mpv_error_string(error);
}
#endif

void AudioPlayer::play(const QString& url, const QString& title, const std::optional<QNetworkProxy>& route,
    const QMap<QString, QString>& headers)
{
    interruptCalibration(false);
    unloadSilence();
    fadeOutFirst();
    clearPrepared();
    // Set before loadfile, not after, so the incoming file picks it up
    // immediately instead of racing mpv's own URL-derived fallback title.
    setProperty("force-media-title", title.toUtf8());

    // A file on disk has no connection to route, and the relay can't serve
    // it (Qt's file reply has no HTTP status) — whatever route or headers
    // the source carries.
    const QUrl parsed(url);
    if (isLocalInput(parsed) || parsed.scheme().isEmpty()) {
        loadUrl(url);
        return;
    }

    // Anything remote plays from the relay, mpv only ever reads plain HTTP
    // from loopback. The relay fetches through the source's proxy (or
    // explicitly directly — mpv itself would take http_proxy from the
    // environment), follows redirects with Qt's network stack — some
    // stream URLs (Yandex Music's get-mp3) are a bare 308 the AppImage's
    // libavformat doesn't follow — and resumes a stream that breaks off.
    // On Windows it is also what keeps libmpv alive: it crashed the whole
    // app when a track change cut off an HTTPS stream it was downloading
    // itself.
    loadUrl(relay()->urlFor(parsed, route.value_or(QNetworkProxy(QNetworkProxy::DefaultProxy)), headers).toString());
}

void AudioPlayer::play(StreamDownload* download, const QString& title, DownloadReplacement replacement)
{
    interruptCalibration(false);
    unloadSilence();
    fadeOutFirst();
    clearPrepared();
    setProperty("force-media-title", title.toUtf8());
    loadUrl(relay()->urlFor(download).toString(), download, std::move(replacement));
}

void AudioPlayer::prepare(const QString& file, const QString& title)
{
    clearPrepared();
    preparedTitle_ = title;
    preparedInput_ = file;
    command({ "playlist-clear" });
    command({ "loadfile", file.toUtf8(), "append" });
    runAtEdge([this] { loadHold("append"); });
    preparedQueued_ = true;
    emit prepared();
    emit preparedSoundChanged();
}

StreamRelay* AudioPlayer::relay()
{
    if (relay_ == nullptr)
        relay_ = new StreamRelay(this);
    return relay_;
}

void AudioPlayer::clearPrepared()
{
    if (preparedQueued_ || preparedPromoting_) {
        command({ "playlist-clear" });
        runAtEdge([this] { loadHold("append"); });
    }
    preparedQueued_ = false;
    preparedPromoting_ = false;
    preparedTitle_.clear();
    if (!std::exchange(preparedInput_, { }).isEmpty())
        emit preparedSoundChanged();
}

void AudioPlayer::usePrepared(bool manual)
{
    interruptCalibration(false);
    unloadSilence();
    pausedSeekPosition_.reset();
    if (manual)
        fadeOutFirst();
    setProperty("force-media-title", preparedTitle_.toUtf8());
    currentInput_ = std::exchange(preparedInput_, { });
    preparedQueued_ = false;
    preparedPromoting_ = true;
    if (manual) {
        stopped_ = false;
        startSilent();
        runAtEdge([this, input = currentInput_] { setSoundInput(input); });
        command({ "playlist-next" });
        paused_ = false;
        setPaused(false);
    } else {
        setSoundInput(currentInput_, { }, { }, true);
    }
    emit preparedSoundChanged();
}

void AudioPlayer::loadUrl(const QString& url, StreamDownload* download, DownloadReplacement replacement)
{
    qCDebug(lcAudioPlayer) << "loading URL:" << url;
    pausedSeekPosition_.reset();
    currentInput_ = url;
    fadeOutFirst();
    levelFeed_.clear();

    // mpv's "pause" property isn't reset by loadfile, so a new track must
    // clear it to always start audible regardless of whatever pause state
    // was left over from before.
    paused_ = false;
    stopped_ = false;
    setPaused(false);
    startSilent();
    runAtEdge([this, url, download = QPointer<StreamDownload>(download), replacement = std::move(replacement)] {
        setSoundInput(url, download, replacement);
    });
    // An option of the file's own: whatever is queued behind it starts at
    // its beginning.
    command(startPositionMs_
            ? loadCommand(url.toUtf8(), "replace", "start=" + QByteArray::number(*startPositionMs_ / 1000.0, 'f', 3))
            : QList<QByteArray> { "loadfile", url.toUtf8(), "replace" });
    runAtEdge([this] { loadHold("append"); });
}

void AudioPlayer::pause()
{
    interruptCalibration();
    fadeOutFirst();
    paused_ = true;
    setPaused(true);
}

void AudioPlayer::resume()
{
    interruptCalibration();
    calibrationRestoring_ = false;
    paused_ = false;
    setPaused(false);
    // While a fade out is under way runQueued() brings it back up; after a
    // load or a seek, PLAYBACK_RESTART does.
    if (fadeMs_ > 0 && !deferring_ && !stopped_ && !awaitingRestart_)
        fadeTo(1.0);
}

bool AudioPlayer::usesFilesUnder(const QString& directory) const
{
    const auto canonical = [](const QString& path) {
        const QFileInfo info(path);
        const QString resolved = info.canonicalFilePath();
        return resolved.isEmpty() ? QDir::cleanPath(info.absoluteFilePath()) : resolved;
    };
    QString root = canonical(directory);
    if (!root.endsWith(u'/'))
        root += u'/';
    const auto matches = [&](const QString& input) {
        const QUrl url(input);
        const QString file = url.isLocalFile() ? url.toLocalFile() : input;
        return QDir::isAbsolutePath(file) && canonical(file).startsWith(root);
    };
    if (matches(currentInput_) || matches(preparedInput_))
        return true;
    // During a fade the next load can be queued while mpv still has the
    // previous file open. It can also have promoted the next file itself.
    char* playing = mpv_get_property_string(mpv_, "path");
    const bool found = playing != nullptr && matches(QString::fromUtf8(playing));
    mpv_free(playing);
    return found;
}

void AudioPlayer::stop(bool immediate)
{
    interruptCalibration(false);
    unloadSilence();
    if (immediate) {
        // The system is about to unmount this file. A queued load or a
        // fade/settle must neither delay the stop nor open another file.
        fadeTimer_->stop();
        settleTimer_->stop();
        deferring_ = false;
        queued_.clear();
        awaitingRestart_ = false;
        startPositionMs_.reset();
        mpv_wait_async_requests(mpv_);
    } else {
        fadeOutFirst();
    }
    stopped_ = true;
    pausedSeekPosition_.reset();
    calibrationRestoring_ = false;
    currentInput_.clear();
    clearPrepared();
    runAtEdge([this] { setSoundInput({ }); });
    runAtEdge([this] { unloadToSilence(); });
    levelFeed_.clear();
}

void AudioPlayer::seek(qint64 positionMs)
{
    interruptCalibration();
    calibrationRestoring_ = false;
    if (paused_)
        pausedSeekPosition_ = positionMs;
    fadeOutFirst();
    startSilent();
    runAtEdge([this] {
        soundReady_ = false;
        emit soundDiscontinuity();
    });
    command({ "seek", QByteArray::number(positionMs / 1000.0, 'f', 3), "absolute" });
    levelFeed_.clear();
}

void AudioPlayer::setEdges(int fadeMs, int settleMs)
{
    fadeMs_ = qMax(0, fadeMs);
    settleMs_ = qMax(0, settleMs);
    if (fadeMs_ > 0)
        return;
    // Off: whatever was faded or waiting goes on at once, at full level.
    fadeTimer_->stop();
    settleTimer_->stop();
    if (deferring_)
        runQueued();
    awaitingRestart_ = false;
    applyLevel(1.0);
}

void AudioPlayer::setOutput(const QByteArray& output, int openslesFramesPerEnqueue)
{
    interruptCalibration();
    qCInfo(lcAudioPlayer) << "audio output" << output << "opensles frames per enqueue" << openslesFramesPerEnqueue;
    mpv_set_property_string(mpv_, "ao", output.constData());
    const QByteArray frames = QByteArray::number(qMax(0, openslesFramesPerEnqueue));
    mpv_set_property_string(mpv_, "opensles-frames-per-enqueue", frames.constData());
    reloadOutput();
}

void AudioPlayer::setContinuousOutput(bool enabled)
{
    if (continuous_ == enabled)
        return;
    auto pausedPosition = soundPaused_ ? pausedSeekPosition_ : std::nullopt;
    if (soundPaused_ && !pausedPosition) {
        if (const auto position = calibrationPosition())
            pausedPosition = position->positionMs;
    }
    if (mpv_set_property_string(mpv_, "audio-stream-silence", enabled ? "yes" : "no") < 0) {
        qCWarning(lcAudioPlayer) << "mpv can't keep the output running";
        return;
    }
    continuous_ = enabled;
    continuousSince_.reset();
    if (!enabled && leaveHold())
        return;
    if (enabled) {
        // Nothing loaded, or the queue at its end: the silence alone opens
        // the output. A load still waiting for a fade brings its own.
        mpv_wait_async_requests(mpv_);
        int idle = 0;
        mpv_get_property(mpv_, "idle-active", MPV_FORMAT_FLAG, &idle);
        if (idle && !deferring_) {
            unloadToSilence();
            return;
        }
        loadHold("append");
    }
    auto* output = mpv_get_property_string(mpv_, "current-ao");
    if (output) {
        mpv_free(output);
        reloadOutput(true);
        // The refresh seek used by ao-reload follows mpv's buffered
        // timestamp. A paused track must resume from the saved position.
        if (pausedPosition && seekExactly(*pausedPosition)) {
            pausedSeekPosition_ = pausedPosition;
            soundReady_ = false;
        }
    }
}

QList<QByteArray> AudioPlayer::loadCommand(
    const QByteArray& file, const QByteArray& mode, const QByteArray& options)
{
    // mpv 0.38 put an index in front of the options.
    if (mpv_client_api_version() >= MPV_MAKE_VERSION(2, 3))
        return { "loadfile", file, mode, "-1", options };
    return { "loadfile", file, mode, options };
}

bool AudioPlayer::loadHold(const QByteArray& mode)
{
    if (!continuous_)
        return false;
    if (!holdFile_)
        holdFile_ = makeSilence(kHoldSeconds);
    if (!holdFile_)
        return false;
    runCommand(loadCommand(holdFile_->fileName().toUtf8(), mode, "loop-file=inf"), kHoldReply);
    return true;
}

void AudioPlayer::unloadToSilence()
{
    if (!loadHold("replace")) {
        runCommand({ "stop" });
        return;
    }
    mpv_set_property_string(mpv_, "force-media-title", "CloudMus");
    // An output opened by a paused file wouldn't run.
    setPaused(false);
}

bool AudioPlayer::leaveHold()
{
    if (!holdFile_ || (continuous_ && !preparedQueued_ && !preparedPromoting_))
        return false;
    // What this has seen of mpv lags behind it: a track sent since must not
    // be stopped or skipped in place of the silence.
    mpv_wait_async_requests(mpv_);
    int64_t index = -1;
    if (mpv_get_property(mpv_, "playlist-current-pos", MPV_FORMAT_INT64, &index) < 0 || index < 0)
        return false;
    const auto property = "playlist/" + QByteArray::number(qint64(index)) + "/filename";
    char* file = mpv_get_property_string(mpv_, property.constData());
    const bool silent = file != nullptr && holdFile_->fileName().toUtf8() == file;
    mpv_free(file);
    if (!silent)
        return false;
    // Still open: a track queued just as the one before it ended is behind
    // the silence that came in its place.
    runCommand({ continuous_ ? "playlist-next" : "stop" });
    return true;
}

bool AudioPlayer::outputHasBeenContinuous() const
{
    return continuousSince_ && AudiblePosition::Clock::now() - *continuousSince_ >= kContinuousWarmup;
}

void AudioPlayer::reloadOutput(bool immediate)
{
    continuousSince_.reset();
    const char* args[] = { "ao-reload", nullptr };
    if (immediate)
        mpv_command(mpv_, args);
    else
        mpv_command_async(mpv_, 0, args);
    emit soundDiscontinuity();
}

#ifdef Q_OS_ANDROID
void AudioPlayer::setAudioSession(int sessionId)
{
    qCInfo(lcAudioPlayer) << "audio session" << sessionId;
    const QByteArray id = QByteArray::number(qMax(0, sessionId));
    if (mpv_set_property_string(mpv_, "audiotrack-session-id", id.constData()) < 0)
        qCWarning(lcAudioPlayer) << "mpv has no audiotrack-session-id: equalizers won't find the music";
    reloadOutput();
}
#endif

void AudioPlayer::command(QList<QByteArray> args)
{
    runAtEdge([this, args = std::move(args)] { runCommand(args); });
}

void AudioPlayer::runCommand(const QList<QByteArray>& args, quint64 reply)
{
    QVector<const char*> argv;
    for (const QByteArray& arg : args)
        argv.append(arg.constData());
    argv.append(nullptr);
    mpv_command_async(mpv_, reply, argv.data());
}

void AudioPlayer::setProperty(const QByteArray& name, const QByteArray& value)
{
    runAtEdge([this, name, value] { mpv_set_property_string(mpv_, name.constData(), value.constData()); });
}

void AudioPlayer::runAtEdge(std::function<void()> run)
{
    if (deferring_)
        queued_.append(std::move(run));
    else
        run();
}

void AudioPlayer::setPaused(bool paused)
{
    runAtEdge([this, paused] {
        if (mpv_set_property_string(mpv_, "pause", paused ? "yes" : "no") >= 0
            && std::exchange(soundPaused_, paused) != paused) {
            if (!paused) {
                pausedSeekPosition_.reset();
            } else if (continuous_ && !pausedSeekPosition_) {
                if (const auto position = calibrationPosition())
                    pausedSeekPosition_ = position->positionMs;
            }
            emit soundChanged();
        }
    });
}

void AudioPlayer::setSoundInput(
    QString input, QPointer<StreamDownload> download, DownloadReplacement replacement, bool promoted)
{
    soundInput_ = std::move(input);
    soundIsDownload_ = download || replacement;
    soundDownload_ = download;
    soundReplacement_ = std::move(replacement);
    soundReady_ = false;
    trackStarting_ = hasSoundInput();
    soundPromoted_ = promoted;
    ++soundGeneration_;
    emit soundChanged();
}

void AudioPlayer::waitForSound()
{
    if (std::exchange(soundReady_, false))
        emit soundChanged();
}

AudioPlayer::DecodeSource AudioPlayer::soundDecodeSource() const
{
    if (!soundIsDownload_)
        return { soundInput_, { } };
    if (soundDownload_ && soundDownload_->isComplete())
        return { soundDownload_->filePath(), { } };
    if (soundDownload_ && !soundDownload_->isAbandoned())
        return { { }, soundDownload_ };
    return soundReplacement_ ? soundReplacement_() : DecodeSource { };
}

void AudioPlayer::decodeSound(PcmDecoder& decoder, const DecodeSource& source) const
{
#ifdef Q_OS_ANDROID
    decoder.setContentOpener(contentOpener_);
#endif
    if (source.input.isEmpty())
        decoder.decodeDownload(source.download);
    else
        decoder.decodeInput(source.input);
}

bool AudioPlayer::heard() const { return !paused_ && !stopped_ && !awaitingRestart_ && level_ > 0.0; }

void AudioPlayer::fadeOutFirst()
{
    if (fadeMs_ <= 0 || deferring_ || !heard())
        return;
    qCDebug(lcAudioPlayer) << "fading out over" << qRound(fadeMs_ * level_) << "ms, then" << settleMs_
                           << "ms to settle";
    deferring_ = true;
    fadeClock_.start();
    fadeTo(0.0);
}

void AudioPlayer::startSilent()
{
    if (fadeMs_ <= 0)
        return;
    awaitingRestart_ = true;
    // While fading out it gets to silence before the load goes out anyway.
    if (!deferring_) {
        fadeTimer_->stop();
        applyLevel(0.0);
    }
}

void AudioPlayer::fadeTo(double level)
{
    fadeFrom_ = level_;
    fadeTarget_ = level;
    // A fade from halfway takes half as long: the same slope.
    fadeSpanMs_ = qMax(1, qRound(fadeMs_ * std::abs(level - level_)));
    fadeClock_.start();
    if (!fadeTimer_->isActive())
        fadeTimer_->start();
    onFadeTick();
}

void AudioPlayer::onFadeTick()
{
    const double t = qMin(1.0, double(fadeClock_.elapsed()) / fadeSpanMs_);
    // Raised cosine: no corner where the fade starts or ends.
    const double shape = 0.5 - 0.5 * std::cos(std::numbers::pi * t);
    applyLevel(fadeFrom_ + (fadeTarget_ - fadeFrom_) * shape);
    if (t < 1.0)
        return;
    fadeTimer_->stop();
    if (fadeTarget_ == 0.0 && deferring_)
        settleTimer_->start(settleMs_);
}

void AudioPlayer::runQueued()
{
    deferring_ = false;
    const QList<std::function<void()>> queued = std::exchange(queued_, { });
    qCDebug(lcAudioPlayer) << "silent; running" << queued.size() << "queued after" << fadeClock_.elapsed() << "ms";
    for (const auto& run : queued)
        run();
    // A pause taken back while it faded: up again. A load or a seek comes up
    // on PLAYBACK_RESTART instead.
    if (fadeMs_ > 0 && !paused_ && !stopped_ && !awaitingRestart_)
        fadeTo(1.0);
}

void AudioPlayer::applyLevel(double level)
{
    level_ = level;
    double db = level <= 0.0 ? kSilentDb : qMax(kSilentDb, 20.0 * std::log10(level));
    mpv_set_property(mpv_, "volume-gain", MPV_FORMAT_DOUBLE, &db);
}

void AudioPlayer::setVolume(int volume0To100)
{
    if (std::exchange(volume_, volume0To100) == volume0To100)
        return;
    applyVolume();
    emit volumeChanged(volume_);
}

void AudioPlayer::setSpeakerTrim(int percent)
{
    const double target = percent / 100.0;
    if (std::exchange(speakerTrimTarget_, target) == target)
        return;
    speakerTrimFrom_ = speakerTrim_;
    speakerTrimClock_.start();
    speakerTrimTimer_->start();
}

void AudioPlayer::onSpeakerTrimTick()
{
    const double t = qMin(1.0, double(speakerTrimClock_.elapsed()) / kSpeakerTrimRampMs);
    const double shape = 0.5 - 0.5 * std::cos(std::numbers::pi * t);
    speakerTrim_ = speakerTrimFrom_ + (speakerTrimTarget_ - speakerTrimFrom_) * shape;
    applyVolume();
    if (t >= 1.0)
        speakerTrimTimer_->stop();
}

void AudioPlayer::setDucked(bool ducked)
{
    if (ducked_ == ducked)
        return;
    ducked_ = ducked;
    duckFrom_ = duckShare_;
    duckTarget_ = ducked ? kDuckedShare : 1.0;
    // A ramp begun midway takes the share of the time still to cover.
    const double whole = 1.0 - kDuckedShare;
    const int fullMs = ducked ? kDuckDownMs : kDuckUpMs;
    duckSpanMs_ = qMax(1, qRound(fullMs * std::abs(duckTarget_ - duckShare_) / whole));
    duckClock_.start();
    duckTimer_->start();
}

void AudioPlayer::onDuckTick()
{
    const double t = qMin(1.0, double(duckClock_.elapsed()) / duckSpanMs_);
    // Raised cosine, as the fades: no corner at either end.
    const double shape = 0.5 - 0.5 * std::cos(t * M_PI);
    duckShare_ = duckFrom_ + (duckTarget_ - duckFrom_) * shape;
    applyVolume();
    if (t >= 1.0)
        duckTimer_->stop();
}

void AudioPlayer::applyVolume()
{
    // mpv cubes this percentage. Multiplying before that step keeps the
    // master and trim curves independent without rebuilding the audio chain.
    double volume = calibrationVolume_ ? *calibrationVolume_ : qRound(volume_ * duckShare_) * speakerTrim_;
    mpv_set_property(mpv_, "volume", MPV_FORMAT_DOUBLE, &volume);
}

void AudioPlayer::setLevelsEnabled(bool enabled)
{
    if (levelsEnabled_ == enabled)
        return;
    levelsEnabled_ = enabled;
    levelFeed_.clear();
    // The analyzer is in mpv's filter chain only while someone reads the
    // levels: with nobody to show them it would just burn CPU (~0.8% of a
    // core). Adding and removing it mid-track is seamless — checked
    // bit-exact against playback without it, over dozens of toggles.
    const char* args[] = { "af", enabled ? "pre" : "remove", enabled ? kLevelFilter : kLevelFilterLabel, nullptr };
    if (mpv_command(mpv_, args) < 0)
        qCWarning(lcAudioPlayer) << "couldn't" << (enabled ? "add" : "remove") << "the level analyzer";
    // It prints at ffmpeg's INFO, which mpv logs at "v": asked for only
    // while it runs, the rest of the time it's just mpv's chatter.
    mpv_request_log_messages(mpv_, enabled ? "v" : "info");
}

bool AudioPlayer::setSpeakerMix(const std::optional<SpeakerMix>& mix)
{
    if (speakerFilter_) {
        const char* remove[] = { "af", "remove", kSpeakerFilterLabel, nullptr };
        if (mpv_command(mpv_, remove) < 0) {
            qCWarning(lcAudioPlayer) << "couldn't remove the speaker filter";
            return false;
        }
        speakerFilter_ = false;
    }
    if (!mix)
        return true;

    const auto channel = [](const std::array<double, 2>& gains) {
        return QByteArray::number(gains[0]) + "*c0" + (gains[1] < 0 ? "" : "+") + QByteArray::number(gains[1])
            + "*c1";
    };
    // aformat lets lavfi insert the standard stereo downmix before pan.
    QByteArray graph = QByteArray(kSpeakerFilterLabel) + ":lavfi=[aformat=channel_layouts=stereo,pan=stereo|c0="
        + channel(mix->left) + "|c1=" + channel(mix->right);
    const auto appendBand = [&graph](const char* filter, int hz) {
        if (hz <= 0)
            return;
        // The same fourth-order Butterworth cascade as in the browser.
        const QByteArray stage = QByteArray(",") + filter + "=f=" + QByteArray::number(hz) + ":p=2:t=q:w=";
        graph += stage + "0.5411961" + stage + "1.306563";
    };
    appendBand("highpass", mix->highpassHz);
    appendBand("lowpass", mix->lowpassHz);
    graph += ']';

    const char* add[] = { "af", "add", graph.constData(), nullptr };
    speakerFilter_ = mpv_command(mpv_, add) >= 0;
    if (!speakerFilter_)
        qCWarning(lcAudioPlayer) << "couldn't add the speaker filter:" << graph;
    return speakerFilter_;
}

std::optional<AudioPlayer::CalibrationPosition> AudioPlayer::calibrationPosition() const
{
    if (stopped_ || deferring_ || awaitingRestart_ || calibrationRestorePosition_ || !soundReady()
        || !hasSoundInput())
        return std::nullopt;
    int seekable = 0;
    double position = 0;
    double duration = 0;
    if (mpv_get_property(mpv_, "seekable", MPV_FORMAT_FLAG, &seekable) < 0 || !seekable
        || mpv_get_property(mpv_, "time-pos", MPV_FORMAT_DOUBLE, &position) < 0
        || mpv_get_property(mpv_, "duration", MPV_FORMAT_DOUBLE, &duration) < 0 || !std::isfinite(position)
        || !std::isfinite(duration) || duration <= 0)
        return std::nullopt;
    // At a paused seek, mpv reports the target minus queued output latency.
    // The target itself is where audio will start on resume.
    return CalibrationPosition { pausedSeekPosition_.value_or(qRound64(position * 1000)), qRound64(duration * 1000) };
}

bool AudioPlayer::loadSilence(int seconds)
{
    if (loaded())
        return false;
    if (!silenceFile_ || silenceSeconds_ < seconds) {
        auto file = makeSilence(seconds);
        if (!file)
            return false;
        silenceFile_ = std::move(file);
        silenceSeconds_ = seconds;
    }
    silence_ = true;
    setProperty("force-media-title", "CloudMus");
    loadUrl(silenceFile_->fileName());
    return true;
}

void AudioPlayer::unloadSilence()
{
    if (!std::exchange(silence_, false))
        return;
    stopped_ = true;
    awaitingRestart_ = false;
    calibrationRestoring_ = false;
    currentInput_.clear();
    runAtEdge([this] { setSoundInput({ }); });
    runAtEdge([this] { unloadToSilence(); });
    levelFeed_.clear();
}

bool AudioPlayer::beginCalibration(const QByteArray& sound, int volume)
{
    const auto position = calibrationPosition();
    if (!position)
        return false;
    calibrationFile_ = makeSound(sound, 2);
    if (!calibrationFile_)
        return false;
    calibrationRestorePosition_ = position->positionMs;
    setPaused(true);
    calibrationVolume_ = volume;
    applyVolume();
    // The calibration's sound is short: switched to it further into the track,
    // before the seek, mpv may find it at its end and go on to the next track.
    mpv_set_property_string(mpv_, "keep-open-pause", "no");
    mpv_set_property_string(mpv_, "keep-open", "always");
    // Another audio track of the same file, as mpv sees it, on the same clock.
    char* before = mpv_get_property_string(mpv_, "aid");
    calibrationTrackBefore_ = before;
    mpv_free(before);
    const auto path = calibrationFile_->fileName().toUtf8();
    const char* add[] = { "audio-add", path.constData(), "select", nullptr };
    if (mpv_command(mpv_, add) < 0 || !seekForCalibration(0)) {
        endCalibration(true);
        return false;
    }
    setPaused(false);
    return true;
}

void AudioPlayer::changeCalibration(qint64 firstFrame, const QByteArray& sound)
{
    if (!calibrationFile_)
        return;
    QFile file(calibrationFile_->fileName());
    if (!file.open(QIODevice::ReadWrite) || !file.seek(waveHeaderBytes + firstFrame * 4) || file.write(sound) != sound.size())
        qCWarning(lcAudioPlayer) << "couldn't change the calibration:" << file.errorString();
}

bool AudioPlayer::setCalibrationFilter(const QByteArray& filter)
{
    if (!calibrationVolume_)
        return false;
    // One already there under the label is replaced.
    const auto graph = QByteArray(kCalibrationFilterLabel) + ':' + filter;
    const char* add[] = { "af", "add", graph.constData(), nullptr };
    return mpv_command(mpv_, add) >= 0;
}

void AudioPlayer::setCalibrationVolume(int volume)
{
    if (!calibrationVolume_)
        return;
    calibrationVolume_ = volume;
    applyVolume();
}

QByteArray AudioPlayer::optionText(const char* name) const
{
    char* value = mpv_get_property_string(mpv_, name);
    const QByteArray text(value);
    mpv_free(value);
    return text;
}

std::unique_ptr<SideStream> AudioPlayer::sideStream() const
{
    return std::make_unique<SideStream>(optionText("ao"), optionText("audio-device"));
}

double AudioPlayer::outputVolume() const
{
    double volume = 0;
    mpv_get_property(mpv_, "volume", MPV_FORMAT_DOUBLE, &volume);
    return volume;
}

void AudioPlayer::playOver(const QByteArray& sound, int volume)
{
    auto file = makeSound(sound, 1);
    if (!file)
        return;
    if (!over_) {
        over_ = mpv_create();
        if (!over_)
            return;
        // Where the music goes.
        for (const char* option : { "ao", "audio-device" }) {
            if (const auto value = optionText(option); !value.isEmpty())
                mpv_set_option_string(over_, option, value.constData());
        }
        mpv_set_option_string(over_, "vid", "no");
        mpv_set_option_string(over_, "audio-client-name", "CloudMus");
        mpv_set_option_string(over_, "force-media-title", "CloudMus");
        if (mpv_initialize(over_) < 0) {
            mpv_terminate_destroy(std::exchange(over_, nullptr));
            return;
        }
    }
    mpv_set_property_string(over_, "volume-max", "130");
    mpv_set_property_string(over_, "volume", QByteArray::number(volume).constData());
    const auto path = file->fileName().toUtf8();
    const char* load[] = { "loadfile", path.constData(), nullptr };
    mpv_command(over_, load);
    overFile_ = std::move(file);
}

void AudioPlayer::endCalibration(bool restorePosition)
{
    if (!calibrationRestorePosition_)
        return;
    setPaused(true);
    const char* remove[] = { "af", "remove", kCalibrationFilterLabel, nullptr };
    mpv_command(mpv_, remove);
    char* added = mpv_get_property_string(mpv_, "aid");
    if (added && calibrationTrackBefore_ != added) {
        mpv_set_property_string(mpv_, "aid", calibrationTrackBefore_.constData());
        const char* drop[] = { "audio-remove", added, nullptr };
        mpv_command(mpv_, drop);
    }
    mpv_free(added);
    mpv_set_property_string(mpv_, "keep-open", "no");
    calibrationFile_.reset();
    calibrationRestoring_ = restorePosition && seekForCalibration(*calibrationRestorePosition_);
    if (calibrationRestoring_ && paused_)
        pausedSeekPosition_ = calibrationRestorePosition_;
    calibrationRestorePosition_.reset();
    calibrationVolume_.reset();
    applyVolume();
    setPaused(paused_);
    if (paused_ && fadeMs_ > 0)
        fadeTo(0);
}

void AudioPlayer::interruptCalibration(bool restorePosition)
{
    emit calibrationInterrupted(restorePosition);
}

bool AudioPlayer::seekExactly(qint64 positionMs)
{
    const auto seconds = QByteArray::number(positionMs / 1000.0, 'f', 3);
    const char* seek[] = { "seek", seconds.constData(), "absolute+exact", nullptr };
    return mpv_command(mpv_, seek) >= 0;
}

bool AudioPlayer::seekForCalibration(qint64 positionMs)
{
    if (!seekExactly(positionMs))
        return false;
    soundReady_ = false;
    emit soundDiscontinuity();
    return true;
}

qint64 AudioPlayer::playingEntry() const
{
    int64_t index = -1;
    if (mpv_get_property(mpv_, "playlist-playing-pos", MPV_FORMAT_INT64, &index) < 0 || index < 0)
        return -1;
    const auto property = "playlist/" + QByteArray::number(qint64(index)) + "/id";
    int64_t entry = -1;
    if (mpv_get_property(mpv_, property.constData(), MPV_FORMAT_INT64, &entry) < 0)
        return -1;
    return entry;
}

std::optional<AudiblePosition> AudioPlayer::audiblePosition() const
{
    // mpv can advance its playing entry before the owning thread sees the
    // queued end/start events. Check both sides of the audio timestamp.
    if (!soundReady() || soundPaused_ || soundEntry_ < 0 || playingEntry() != soundEntry_)
        return std::nullopt;
    double position = 0;
    const auto before = AudiblePosition::Clock::now();
    if (mpv_get_property(mpv_, "audio-pts", MPV_FORMAT_DOUBLE, &position) < 0 || !std::isfinite(position))
        return std::nullopt;
    const auto after = AudiblePosition::Clock::now();
    if (playingEntry() != soundEntry_)
        return std::nullopt;
    return AudiblePosition { position, before + (after - before) / 2 };
}

QVector<LevelReading> AudioPlayer::takeLevels()
{
    double audioPts = 0;
    if (!levelsEnabled_ || mpv_get_property(mpv_, "audio-pts", MPV_FORMAT_DOUBLE, &audioPts) < 0)
        return { };
    return levelFeed_.take(audioPts);
}

} // namespace Playback
