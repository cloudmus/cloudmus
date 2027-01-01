#pragma once

#include <QByteArray>
#include <QElapsedTimer>
#include <QList>
#include <QMap>
#include <QNetworkProxy>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTemporaryFile>
#include <QVector>

#include <array>
#include <functional>
#include <memory>
#include <optional>

#include "LevelFeed.h"
#include "SideStream.h"
#include "SoundTimeline.h"

class QTimer;
class QUrl;

struct mpv_handle;
struct mpv_event;

namespace Playback {

class PcmDecoder;
class StreamDownload;
class StreamRelay;

struct SpeakerMix {
    std::array<double, 2> left;
    std::array<double, 2> right;
    int highpassHz = 0;
    int lowpassHz = 0;
};

// Thin wrapper around libmpv — see docs/adr or the AudioPlayer.cpp comment
// for why this replaced Qt Multimedia's QMediaPlayer: on hybrid Intel/AMD +
// NVIDIA laptops, QMediaPlayer's FFmpeg backend woke the discrete GPU and
// held it awake for the whole session even for plain audio (see git log).
// mpv is configured with vid=no (audio only, no video output/GPU context).
// It plays files from disk, and anything remote through StreamRelay.
class AudioPlayer : public QObject {
    Q_OBJECT

public:
    // What a failed() was down to.
    enum class Failure {
        Stream, // the track didn't start: a stream refused or broken, say
        File, // what was given to play couldn't be opened or made sense of
        Output, // no audio output could be opened: no fault of the track's
    };
    Q_ENUM(Failure)

#ifdef Q_OS_WIN
    explicit AudioPlayer(QObject* parent = nullptr, const QByteArray& audioOutput = "wasapi");
#elif defined(Q_OS_MACOS)
    explicit AudioPlayer(QObject* parent = nullptr, const QByteArray& audioOutput = "coreaudio");
#elif defined(Q_OS_ANDROID)
    // The prebuilt libmpv's outputs: AudioTrack, and OpenSL ES as the other.
    explicit AudioPlayer(QObject* parent = nullptr, const QByteArray& audioOutput = "audiotrack,opensles");
#else
    explicit AudioPlayer(QObject* parent = nullptr, const QByteArray& audioOutput = "pipewire,pulse,alsa");
#endif
    ~AudioPlayer() override;

    static bool isLocalInput(const QUrl& url);
#ifdef Q_OS_ANDROID
    using ContentOpener = std::function<int(const QString&)>;
    void setContentOpener(ContentOpener opener);
    static void registerContentInput(mpv_handle* mpv, ContentOpener* opener);
#endif

    // A file on disk, or a stream fetched as mpv reads it. `route`: fetch
    // the stream through this proxy (NoProxy: explicitly directly); none —
    // as the system has it.
    // Where the next file to be played starts, instead of its beginning.
    void setStartPosition(qint64 positionMs);
    void play(const QString& url, const QString& title, const std::optional<QNetworkProxy>& route = std::nullopt,
        const QMap<QString, QString>& headers = { });
    // A track `download` is fetching, played while it still comes.
    struct DecodeSource {
        QString input;
        QPointer<StreamDownload> download;
    };
    using DownloadReplacement = std::function<DecodeSource()>;
    void play(StreamDownload* download, const QString& title, DownloadReplacement replacement = { });
    // Queues a file on disk behind what plays, to start without a gap when
    // that ends (see usePrepared()).
    void prepare(const QString& file, const QString& title);
    void clearPrepared();
    void usePrepared(bool manual);
    void pause();
    void resume();
    void stop(bool immediate = false);
    bool usesFilesUnder(const QString& directory) const;
    void seek(qint64 positionMs);
    void setVolume(int volume0To100);
    int volume() const { return volume_; }
    void setSpeakerTrim(int percent);
    // Turns the music down (under a sound of the app's own, the logo's) and
    // back up, on top of the volume the user set.
    void setDucked(bool ducked);

    // Soft edges: a pause, a stop, a seek or a track changed by hand first
    // takes the sound down over `fadeMs` and waits `settleMs` more for that
    // silence to reach the speakers, and only then does it — mpv cuts the
    // wave wherever it is, and the output's flush that follows (AudioTrack's
    // and OpenSL's alike) lets that be heard as a click. What starts after
    // comes up over the same `fadeMs`. 0: cut at once, as before. The fade is
    // mpv's volume gain, applied a whole output chunk at a time, so it's only
    // smooth with small chunks (setOutput()).
    void setEdges(int fadeMs, int settleMs);
    // mpv's audio output (its `ao` list) and, for OpenSL ES, how many frames
    // it hands over at a time (0: mpv's default, the whole 250 ms buffer).
    // Reopens the output.
    void setOutput(const QByteArray& output, int openslesFramesPerEnqueue);
    // Keeps the output open and running, with silence whenever no music goes
    // to it: over a pause, a seek, a stop, a change of track however long it
    // loads, the end of the queue. Closing it lets a Bluetooth speaker come
    // back with another delay.
    void setContinuousOutput(bool enabled);
    bool outputHasBeenContinuous() const;
    bool continuousOutput() const { return continuous_; }
#ifdef Q_OS_ANDROID
    // The Android audio session the output plays in (AudioManager's
    // generateAudioSessionId()). Equalizers such as Poweramp's attach their
    // effects to a session they're told about; left to itself, mpv's
    // AudioTrack gets one of its own nobody knows. AudioTrack only: OpenSL ES
    // makes a session of its own for each player, which can't be set
    // (docs/plans/mpv.md). Reopens the output.
    void setAudioSession(int sessionId);
#endif

    // Loudness readings of what plays (before the volume control), for
    // views that move with the music. Off by default: they cost a stream of
    // log lines from mpv while on.
    void setLevelsEnabled(bool enabled);
    // Applies a room place after the visualizer branch. An empty mix
    // restores the unfiltered output. False when mpv rejected the filter.
    bool setSpeakerMix(const std::optional<SpeakerMix>& mix);
    struct CalibrationPosition {
        qint64 positionMs;
        qint64 durationMs;
    };
    std::optional<CalibrationPosition> calibrationPosition() const;
    // Something is loaded, or on its way.
    bool loaded() const { return !stopped_; }
    // Loads so much silence for a calibration to play its notes in place of,
    // when nothing else is loaded. It isn't a track: none of the signals about
    // the track tell of it. Gone with unloadSilence() or anything played.
    bool loadSilence(int seconds);
    void unloadSilence();
    // Plays that in place of the track from its start, by the track's own
    // time: stereo, 48 kHz, 16 bits.
    bool beginCalibration(const QByteArray& sound, int volume = 100);
    // Another sound from that frame on. It has to be some seconds ahead, as
    // mpv reads in advance.
    void changeCalibration(qint64 firstFrame, const QByteArray& sound);
    // From here on in place of the filter it was begun with.
    bool setCalibrationFilter(const QByteArray& filter);
    void setCalibrationVolume(int volume);
    // Over whatever plays or doesn't, through an output of its own: mono,
    // 48 kHz, 16 bits.
    void playOver(const QByteArray& sound, int volume);
    // Another sound along with the music, to where that goes.
    std::unique_ptr<SideStream> sideStream() const;
    // As the output has it now, ducked and trimmed.
    double outputVolume() const;
    void endCalibration(bool restorePosition);
    // The readings the speakers have got to since the last call, oldest
    // first; none while off.
    QVector<LevelReading> takeLevels();

    // Sample mpv's latency-adjusted audio-pts on demand, on this object's
    // thread. The time is the midpoint of the property read on steady_clock.
    std::optional<AudiblePosition> audiblePosition() const;

    quint64 soundGeneration() const { return soundGeneration_; }
    bool soundPromoted() const { return soundPromoted_; }
    const QString& preparedSound() const { return preparedInput_; }
    bool hasSoundInput() const { return !soundInput_.isEmpty(); }
    bool soundPaused() const { return soundPaused_; }
    bool soundReady() const { return soundReady_ && !soundBuffering_; }
    bool soundBuffering() const { return soundBuffering_; }
    bool soundUsesDownload() const { return soundIsDownload_; }
    DecodeSource soundDecodeSource() const;
    void decodeSound(PcmDecoder& decoder, const DecodeSource& source) const;

signals:
    // Internal timing for speaker feeds. Commands have passed any fade/settle
    // by the time this is emitted.
    void soundChanged();
    void volumeChanged(int volume);
    void soundDiscontinuity();
    void calibrationInterrupted(bool restorePosition);
    // The track loaded has begun producing audio. Only once for it: mpv
    // restarts playback after a seek too, also a paused one, and that isn't
    // the music going on.
    void started();
    // Playback failed; no started()/endOfFile() will follow for this file.
    // Without an audio output, though, started() comes first: mpv 2.5
    // reports the file restarted before it gives up for want of one.
    void failed(QString message, Playback::AudioPlayer::Failure failure);
    // Natural end of the current track (not a manual stop/track change).
    void endOfFile();
    void positionChanged(qint64 positionMs, qint64 durationMs);
    // How far into the track the audio is already downloaded; -1 when
    // mpv doesn't cache this stream (a local file).
    void bufferedChanged(qint64 bufferedMs);
    void prepared();
    void preparedSoundChanged();

private:
    // Drains libmpv's event queue on the GUI thread. Invoked (via
    // Qt::QueuedConnection) from mpvWakeup(), which libmpv calls from one of
    // its own internal threads — never touch mpv_ directly from there.
    Q_INVOKABLE void processMpvEvents();
#ifdef Q_OS_ANDROID
    std::function<int(const QString&)> contentOpener_;
#endif
    void handleEvent(const mpv_event& event);

    static void mpvWakeup(void* ctx);

    void loadUrl(const QString& url, StreamDownload* download = nullptr, DownloadReplacement replacement = { });
    void setSoundInput(QString input, QPointer<StreamDownload> download = { }, DownloadReplacement replacement = { },
        bool promoted = false);
    void waitForSound();
    qint64 playingEntry() const;
    void interruptCalibration(bool restorePosition = true);
    bool seekForCalibration(qint64 positionMs);
    void runAtEdge(std::function<void()> run);
    QString soundInput_;
    QPointer<StreamDownload> soundDownload_;
    DownloadReplacement soundReplacement_;
    quint64 soundGeneration_ = 0;
    qint64 soundEntry_ = -1;
    bool soundIsDownload_ = false;
    bool soundPaused_ = false;
    bool soundReady_ = false;
    bool soundPromoted_ = false;
    bool continuous_ = false;
    std::optional<AudiblePosition::Clock::time_point> continuousSince_;
    // mpv closes its output once it has nothing to play, so with a continuous
    // output it always has: an endless silence stands behind every track, and
    // in place of one that was stopped. None of the signals tell of it.
    bool holding() const { return holdEntries_.contains(soundEntry_); }
    bool loadHold(const QByteArray& mode);
    void unloadToSilence();
    // Moves mpv on from that silence, if it's in it and shouldn't be.
    bool leaveHold();
    std::unique_ptr<QTemporaryFile> holdFile_;
    QList<qint64> holdEntries_;
    void reloadOutput(bool immediate = false);
    bool seekExactly(qint64 positionMs);
    bool trackStarting_ = false;
    bool soundBuffering_ = false;
    std::optional<qint64> startPositionMs_;

    // mpv commands and property changes go through these: while the sound
    // fades out they queue up, in order, until it's silent (see setEdges()).
    void command(QList<QByteArray> args);
    void runCommand(const QList<QByteArray>& args, quint64 reply = 0);
    static QList<QByteArray> loadCommand(
        const QByteArray& file, const QByteArray& mode, const QByteArray& options);
    void setProperty(const QByteArray& name, const QByteArray& value);
    void setPaused(bool paused);
    // Before something that cuts the sound: fade out first if it's heard.
    void fadeOutFirst();
    // Before a load or a seek with soft edges: what starts comes up from
    // silence once mpv says it restarted.
    void startSilent();
    void fadeTo(double level);
    void onFadeTick();
    void runQueued();
    void applyLevel(double level);
    void applyVolume();
    int volume_ = 100;
    std::optional<int> calibrationVolume_;
    void onSpeakerTrimTick();
    QTimer* speakerTrimTimer_ = nullptr;
    QElapsedTimer speakerTrimClock_;
    double speakerTrim_ = 1.0;
    double speakerTrimFrom_ = 1.0;
    double speakerTrimTarget_ = 1.0;
    bool ducked_ = false;
    // The duck's own ramp: duckShare_ (1 = music as it is) glides to its
    // target instead of jumping, so the music dips and returns smoothly.
    void onDuckTick();
    QTimer* duckTimer_ = nullptr;
    QElapsedTimer duckClock_;
    double duckShare_ = 1.0;
    double duckFrom_ = 1.0;
    double duckTarget_ = 1.0;
    int duckSpanMs_ = 1;
    QByteArray optionText(const char* name) const;
    bool heard() const;

    int fadeMs_ = 0;
    int settleMs_ = 0;
    QTimer* fadeTimer_ = nullptr;
    QTimer* settleTimer_ = nullptr;
    QElapsedTimer fadeClock_;
    double level_ = 1.0; // 0..1, the fade's own, on top of the volume
    double fadeFrom_ = 1.0;
    double fadeTarget_ = 1.0;
    int fadeSpanMs_ = 0;
    bool deferring_ = false;
    QList<std::function<void()>> queued_;
    // Logical state, as asked for — mpv's own lags while commands queue.
    bool paused_ = false;
    bool stopped_ = true;
    // A load or seek went out: the sound comes up on PLAYBACK_RESTART.
    bool awaitingRestart_ = false;
    StreamRelay* relay();

    mpv_handle* mpv_ = nullptr;
    qint64 lastPositionMs_ = 0;
    qint64 lastDurationMs_ = 0;
    qint64 lastBufferedMs_ = -1;

    // Created on first use: a local file needs none.
    StreamRelay* relay_ = nullptr;
    QString currentInput_;
    QString preparedInput_;
    QString preparedTitle_;
    bool preparedQueued_ = false;
    bool preparedPromoting_ = false;
    LevelFeed levelFeed_;
    bool levelsEnabled_ = false;
    bool speakerFilter_ = false;
    bool silence_ = false;
    std::unique_ptr<QTemporaryFile> silenceFile_;
    int silenceSeconds_ = 0;
    std::optional<qint64> pausedSeekPosition_;
    mpv_handle* over_ = nullptr;
    std::unique_ptr<QTemporaryFile> overFile_;
    std::unique_ptr<QTemporaryFile> calibrationFile_;
    QByteArray calibrationTrackBefore_;
    std::optional<qint64> calibrationRestorePosition_;
    bool calibrationRestoring_ = false;
};

} // namespace Playback
