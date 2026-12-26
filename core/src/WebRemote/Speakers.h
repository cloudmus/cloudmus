#pragma once

#include <QHash>
#include <QJsonObject>
#include <QList>
#include <QObject>
#include <QTimer>
#include <QVariantList>

#include <array>
#include <future>
#include <memory>
#include <optional>

#include "AudioPlayer.h"
#include "CalibrationSignal.h"
#include "CalibrationTuning.h"
#include "MicrophoneCapture.h"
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
    void setOwnPlace(const QString& id);
    void setOwnOffset(double ms);
    void setOwnTrim(int percent);
    void setMasterVolume(int percent);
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

    QJsonObject state(const QString& client) const;
    // Null means there is no such handle. A valid empty body is a value.
    std::optional<QByteArray> sound(const QString& client, const QString& handle, qint64 firstFrame, qint64 frames) const;

signals:
    void membersChanged();
    void calibrationChanged();
    void ownTrimChanged(int percent);
    void changed(const QString& client, const QJsonObject& state);

private:
    using Clock = Playback::SoundTimeline::Clock;
    using Anchor = Playback::SoundTimeline::Anchor;

    struct Preference {
        const SpeakerPlace* place = speakerPlace(QStringLiteral("stereo"));
        double offsetMs = 0;
        int volume = 100;
        bool operator==(const Preference&) const = default;
    };
    struct Stream {
        QString handle;
        std::unique_ptr<Playback::PcmDecoder> decoder;
    };

    struct CalibrationRun {
        CalibrationSignal signal;
        QList<QString> speakers;
        QHash<QString, QString> handles;
        qint64 startMs;
        double lastSecond; // what of the track may be used, from the start
        Clock::time_point deadline;
        CalibrationTuning tuning;
        CalibrationSignal::Corrections corrections;
        std::optional<Clock::time_point> origin = std::nullopt;
        bool playback = true;
        Clock::time_point started = Clock::now();
        float loudest = 0;
        int round = 0;
        double progress = 0;
        QStringList limited = {};
        // How late each is heard as it is, by the last round that found it.
        QList<double> lateMs = QList<double>(speakers.size());
        // All is measured, and everyone plays the chord there, in seconds
        // from the start.
        std::optional<double> chordAt = std::nullopt;
    };

    void tick();
    void updateCalibration();
    void updateMicrophoneLevel();
    void updateSounding(double position);
    void applyRound(const CalibrationSignal::Detection& detection, double position);
    void interruptCalibration(bool restorePosition);
    void restoreCalibration(bool restorePosition);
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
    void observe(Playback::AudiblePosition reading);
    void publish();
    void publishMembers();
    void release();
    void applyOwnPlace();
    std::optional<Anchor> anchor() const;

    Playback::AudioPlayer& player_;
    QHash<QString, Preference> preferences_;
    QList<QString> members_;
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
    Stream previous_;
    Clock::time_point previousExpires_;
    Clock::time_point lastEvent_;
    Clock::time_point retryAt_;
    Playback::AudioPlayer::DecodeSource decodeSource_;
    std::optional<Anchor> lastAnchor_;
    quint64 lastRevision_ = 0;
    bool allowed_ = false;
    bool canObserve_ = false;
    bool decodeFailed_ = false;
    std::unique_ptr<MicrophoneCapture> capture_ = MicrophoneCapture::create();
    QVariantMap calibration_ { { "state", QStringLiteral("idle") }, { "progress", 0.0 }, { "error", QString() },
        { "speakers", QStringList() }, { "spreadMs", 0.0 }, { "quiet", QStringList() }, { "loud", false },
        { "uneven", QStringList() }, { "limited", QStringList() }, { "level", 0.0 }, { "silent", false },
        { "signals", QVariantMap() }, { "sounding", QStringList() } };
    double microphoneLevel_ = 0;
    bool microphoneSilent_ = false;
    QStringList sounding_; // whose note is heard now
    QVariantMap signals_; // by the speaker's id: {db over the noise, level 0..1, good}
    std::optional<CalibrationRun> calibrationRun_;
    QStringList tooQuiet_;
    std::future<CalibrationSignal::Detection> detection_;
    QTimer calibrationTimer_;
    quint64 permissionRequest_ = 0;
    bool permissionPending_ = false;
    // A calibration waits for what it plays in place of to load.
    QTimer trackTimer_;
    QString trackMicrophone_;
    Clock::time_point trackDeadline_;
};

} // namespace WebRemote
