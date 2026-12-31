#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>

#include <array>
#include <future>
#include <memory>
#include <optional>

#include "AudioPlayer.h"
#include "CalibrationSignal.h"
#include "CalibrationTuning.h"
#include "DeliveryLoad.h"
#include "MicrophoneCapture.h"
#include "SoundEncoder.h"
#include "SyncCheck.h"
#include "Throttle.h"

namespace Playback {
class PcmDecoder;
}

namespace WebRemote {

struct SpeakerPlace {
    const char* id;
    const char* name;
    Playback::SpeakerMix mix;
    int delayMs = 0;
};

const std::array<SpeakerPlace, 9>& speakerPlaces();
const SpeakerPlace* speakerPlace(const QString& id);
inline constexpr int speakerOffsetMaxMs = 1000;
inline constexpr int speakerOffsetStepMs = 5;
double clampedSpeakerOffset(double ms);
double steadyMilliseconds(Playback::SoundTimeline::Clock::time_point time);

// Membership and stream handles belong to the remote's browser sessions.
// The playback engine supplies the input and timing of its actual output.
class Speakers : public QObject {
    Q_OBJECT

public:
    explicit Speakers(Playback::AudioPlayer& player);
    ~Speakers() override;

    bool allowed() const { return allowed_; }
    void setAllowed(bool allowed);
    bool contains(const QString& client) const { return members_.contains(client); }
    // The last measured loudness was too low to be evened out by the trims.
    bool tooQuiet(const QString& client) const { return tooQuiet_.contains(client); }
    bool configure(const QString& client, const QJsonObject& settings, bool connected);
    void setFormat(const QString& name);
    void setOwnPlace(const QString& id);
    void setOwnOffset(double ms);
    void setOwnTrim(int percent);
    void setMasterVolume(int percent);
    // Nothing has played for long (Api::resting()): the output isn't kept
    // running for it, whoever is still a member.
    void setResting(bool resting);
    // Plays a short sound there, over the music, to hear that it works. An
    // empty id is the player.
    void test(const QString& client);
    // Who is playing it now.
    const QStringList& tested() const { return tested_; }
    bool playing() const { return !members_.isEmpty(); }
    QVariantList members() const;
    void leave(const QString& client);
    void clear();

    const QVariantMap& calibration() const { return calibration_; }
    bool calibrationAvailable() const { return bool(capture_); }
    QVariantList microphones() const;
    void startCalibration(const QString& microphone);
    void cancelCalibration();
    void setCalibrationCapture(std::unique_ptr<MicrophoneCapture> capture);

    // Keeping them in step while the music plays, by the microphone: only when
    // the owner asked for it.
    SyncCheck& syncCheck() { return check_; }
    const SyncCheck& syncCheck() const { return check_; }

    QJsonObject state(const QString& client) const;
    // Null means there is no such handle. A valid empty body is a value.
    std::optional<QByteArray> sound(const QString& client, const QString& handle, qint64 firstFrame, qint64 frames) const;

    void report(const QString& client, const DeliveryReport& report);
    // By guest; without those that haven't fetched anything lately.
    const QHash<QString, DeliveryLoad::State>& loads() const { return loads_; }

    // Writes down what a guest's page tells of itself, for finding out later
    // why it went out of step. False if it tells too much.
    bool logTelemetry(const QString& client, const QJsonObject& report);

    enum class SoundStatus {
        Ready,
        Gone,
        Left,
        Failed
    };
    using SoundReply = std::function<void(SoundStatus, const QByteArray&, int frames)>;
    void compressedSound(const QString& client, const QString& handle, qint64 firstFrame, const SoundFormatInfo& format,
        SoundReply reply);

signals:
    void membersChanged();
    void loadsChanged();
    void calibrationChanged();
    void testedChanged();
    void ownTrimChanged(int percent);
    void changed(const QString& client, const QJsonObject& state);

private:
    using Clock = Playback::SoundTimeline::Clock;
    using Anchor = Playback::SoundTimeline::Anchor;

    struct Preference {
        const SpeakerPlace* place = speakerPlace(QStringLiteral("stereo"));
        double offsetMs = 0;
        int volume = 100;
        QList<SoundFormat> formats;
        // The page gets there without a gap: nobody waits to hear it.
        bool glides = false;
        bool operator==(const Preference&) const = default;
    };
    struct Stream {
        QString handle;
        std::unique_ptr<Playback::PcmDecoder> decoder;
    };

    struct ChunkKey {
        QString handle;
        SoundFormat format;
        qint64 firstFrame;
        int code = 0; // under the music, whose; 0: none
        bool operator==(const ChunkKey&) const = default;
        friend size_t qHash(const ChunkKey& key, size_t seed) noexcept
        {
            return qHashMulti(seed, key.handle, key.format, key.firstFrame, key.code);
        }
    };
    struct EncodedChunk {
        ChunkKey key;
        QByteArray bytes;
        int frames;
    };
    struct WaitingGuest {
        QString client;
        SoundReply reply;
    };

    struct CalibrationRun {
        CalibrationSignal signal;
        QList<QString> speakers;
        QHash<QString, QString> handles;
        double lastSecond; // what of the track may be used
        double end; // of the player's sound
        Clock::time_point deadline;
        CalibrationTuning tuning;
        // Where everyone plays steadily with the settings of now.
        double windowAt = CalibrationSignal::firstWindow;
        CalibrationSignal::Melody melody = {};
        std::optional<Clock::time_point> origin = std::nullopt;
        bool playback = true;
        Clock::time_point started = Clock::now();
        float loudest = 0;
        int window = 0;
        double progress = 0;
        QStringList limited = {};
        // How late each is heard as it is, by the last window that found it.
        QList<double> lateMs = QList<double>(speakers.size());
        // All is measured, and everyone plays the chord there.
        std::optional<double> chordAt = std::nullopt;
    };

    const SoundFormatInfo& formatFor(const Preference& preference) const;
    Playback::PcmDecoder* decoderFor(const QString& handle) const;
    int calibrationSpeaker(const QString& client, const QString& handle) const;
    qint64 calibrationEndFrame() const;
    void finishSound(const ChunkKey& key, QByteArray bytes, int frames);
    void dropSoundRequests(const QString& client = { });

    std::optional<SyncCheck::Scene> syncScene() const;
    bool checked(const QString& client) const;
    void dropChunks();
    void correct(const QString& client, double offsetMs);
    void tick();
    void updateLoads();
    void updateCalibration();
    void updateMicrophoneLevel();
    void updateSounding(double position);
    void applyWindow(const CalibrationSignal::Detection& detection, double position);
    void interruptCalibration(bool restorePosition);
    void restoreCalibration(bool restorePosition);
    MicrophoneCapture::Recording stopCapture();
    void awaitTrack(const QString& microphone);
    void failToCalibrate(const QString& error);
    QList<CalibrationSignal::Speaker> calibrationSources() const;
    void openCalibration(const QString& microphone);
    bool startChord(double position);
    void finishCalibration(bool restorePosition = true);
    void setCalibration(const QString& state, double progress = 0, const QString& error = {},
        const QStringList& speakers = {}, double spreadMs = 0, const QStringList& quiet = {}, bool loud = false,
        const QStringList& uneven = {}, const QStringList& limited = {});
    void playerChanged();
    void resetTimeline();
    void startStream(const Playback::AudioPlayer::DecodeSource& source);
    void startDecoder(Stream& stream, const Playback::AudioPlayer::DecodeSource& source);
    void updateNext();
    void discardNext();
    void observe(Playback::AudiblePosition reading);
    bool nearPreparedBorder(Clock::time_point time) const;
    void publish();
    void publishMembers();
    void release();
    void updateOutput();
    void applyOwnPlace();
    std::optional<Anchor> anchor() const;

    Playback::AudioPlayer& player_;
    QHash<QString, Preference> preferences_;
    QList<QString> members_;
    QHash<QString, DeliveryLoad> deliveries_;
    struct TelemetryCount {
        Clock::time_point since;
        int reports = 0;
    };
    QHash<QString, TelemetryCount> telemetry_;
    QHash<QString, DeliveryLoad::State> loads_;
    QTimer loadTimer_;
    Clock::time_point loadLogged_;
    SoundFormat format_ = defaultSpeakerFormat;
    QThreadPool soundWorker_;
    QHash<ChunkKey, QList<WaitingGuest>> waitingForSound_;
    QList<EncodedChunk> encodedChunks_;
    const SpeakerPlace* ownPlace_ = speakerPlace(QStringLiteral("stereo"));
    int ownDelayMs_ = 0;
    double ownOffsetMs_ = 0;
    int ownTrim_ = 100;
    int masterVolume_ = 100;
    int publishedMasterVolume_ = 100;
    Timing::Throttle masterVolumeThrottle_;
    quint64 timingRevision_ = 0;
    QTimer timer_;
    Playback::SoundTimeline timeline_;
    // The readings since the last start, for the log: how the position was off.
    std::vector<Playback::AudiblePosition> startReadings_;
    quint64 startRevision_ = 0;
    quint64 generation_ = 0;
    Stream current_;
    Stream next_;
    QString nextInput_;
    std::optional<Clock::time_point> promotionUntil_;
    std::optional<Clock::time_point> missingReadingSince_;
    bool startContinuous_ = false;
    Stream previous_;
    Clock::time_point previousExpires_;
    Clock::time_point lastEvent_;
    Clock::time_point retryAt_;
    Playback::AudioPlayer::DecodeSource decodeSource_;
    std::optional<Anchor> lastAnchor_;
    quint64 lastRevision_ = 0;
    bool allowed_ = false;
    bool resting_ = false;
    bool canObserve_ = false;
    bool decodeFailed_ = false;
    std::unique_ptr<MicrophoneCapture> capture_ = MicrophoneCapture::create();
    QVariantMap calibration_ { { "state", QStringLiteral("idle") }, { "progress", 0.0 }, { "error", QString() },
        { "speakers", QStringList() }, { "spreadMs", 0.0 }, { "quiet", QStringList() }, { "loud", false },
        { "uneven", QStringList() }, { "limited", QStringList() }, { "level", 0.0 }, { "silent", false },
        { "signals", QVariantMap() }, { "sounding", QStringList() } };
    MicrophoneMeter microphoneMeter_;
    bool microphoneSilent_ = false;
    QStringList sounding_; // whose note is heard now
    QVariantMap signals_; // by the speaker's id: {db over the noise, level 0..1, good}
    std::optional<CalibrationRun> calibrationRun_;
    SyncCheck check_;
    QStringList tooQuiet_;
    QStringList tested_;
    QTimer testTimer_;
    int tests_ = 0;
    QHash<QString, int> guestTests_; // by the number of its last one
    std::future<CalibrationSignal::Detection> detection_;
    QTimer calibrationTimer_;
    quint64 permissionRequest_ = 0;
    bool permissionPending_ = false;
    // A calibration waits for its sounds, and for what they play in place of.
    std::future<void> preparing_;
    QTimer trackTimer_;
    QString trackMicrophone_;
    Clock::time_point trackDeadline_;
};

} // namespace WebRemote
