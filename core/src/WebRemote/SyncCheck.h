#pragma once

#include <QHash>
#include <QList>
#include <QObject>
#include <QTimer>
#include <QVariantMap>

#include <atomic>
#include <functional>
#include <future>
#include <memory>
#include <optional>

#include "AudioPlayer.h"
#include "MicrophoneCapture.h"
#include "PlayedPace.h"
#include "SyncWindow.h"

namespace Playback {
class PcmDecoder;
}

namespace WebRemote {

// Tells a speaker that has fallen silent, though its page plays on, from one
// that the microphone hardly makes out anyway.
class SilenceWatch {
public:
    enum class Found {
        Heard,
        Unheard,
        Lost, // was heard well before: worth listening again at once
        Silent // and again
    };
    // `volume`: its own at that time. Turned down since, it may just be too quiet.
    Found note(const QString& speaker, const SyncWindow::Found& found, int volume, const SyncTuning& tuning);
    void forget(const QString& speaker) { known_.remove(speaker); }
    void clear() { known_.clear(); }

private:
    struct Known {
        int volume;
        int missed = 0;
    };
    QHash<QString, Known> known_; // those that were heard well
};

// Keeps the speakers in step while the music plays: once a minute the
// microphone listens for the codes hidden under it (HiddenCode), and whoever is
// late or early is put right. Only the delays, never the volume.
//
// The guests' codes are mixed into their sound as it's served; the player's own
// goes out by a second quiet stream.
class SyncCheck : public QObject {
    Q_OBJECT

public:
    using Clock = Playback::SoundTimeline::Clock;

    struct Guest {
        QString id;
        HiddenCode::Weights weights;
        double offsetMs;
        double delayMs; // of its place in the room
        int volume;
    };
    // What plays now.
    struct Scene {
        QString stream;
        Playback::PcmDecoder* decoder;
        qint64 totalFrames;
        Playback::SoundTimeline::Anchor anchor;
        HiddenCode::Weights weights; // the player's
        double offsetMs; // the player's
        QList<Guest> guests;
    };
    struct Surroundings {
        // None while there is nothing to check: a pause, a calibration.
        std::function<std::optional<Scene>()> scene;
        std::function<MicrophoneCapture*()> microphone;
    };

    SyncCheck(Playback::AudioPlayer& player, Surroundings surroundings);
    ~SyncCheck() override;

    // Off, there are no codes in the sound and the microphone is left alone.
    void setOn(bool on);
    bool isOn() const { return on_; }
    void setMicrophone(const QString& id) { microphone_ = id; }

    double levelDb() const { return tuning_.levelDb; }
    // A speaker's own, the same as long as it's known. 0 is the player.
    int codeOf(const QString& client);

    bool addPace(const QString& client, const QJsonObject& report);
    // Lets go of the microphone at once.
    void interrupt();
    // The owner has set the correction by ear: how it's heard then is right.
    void trustEar(const QString& client);
    void trustEarForAll();
    bool trustsEar(const QString& client) const { return targets_.contains(client); }
    // They were all measured by the microphone and are in step.
    void trustCalibration();
    void forget(const QString& client);

    // {state: "off" | "waiting" | "listening" | "looking", error, checkedAt,
    //  speakers: {id: {found, offMs, correctedMs}}, delayed: it's long past due}
    // found: "in_step" | "corrected" | "doubtful" | "unheard" | "broken" (it
    // didn't play through what was listened to) | "silent" (it plays and was
    // heard before, but not any more)
    const QVariantMap& status() const { return status_; }
    // Of the microphone, 0 to 1; 0 while it isn't listening.
    double level() const { return meter_.level(); }

signals:
    void toggled();
    void statusChanged();
    void levelChanged();
    // The codes are of another loudness from now on.
    void codesChanged();
    void corrected(const QString& client, double offsetMs);

private:
    enum class Phase {
        Waiting,
        Listening,
        Gathering, // the pages' last reports
        Looking
    };
    struct Listened {
        SyncWindow window;
        QList<Guest> guests; // as they were then, by the window's order
        QStringList broken;
        QString folder;
    };

    void tick();
    void readSide();
    void setIdle(bool idle);
    void setLevel(std::optional<float> peak);
    void dropWindow();
    void playCode(const Scene& scene);
    void alignCode(const Scene& scene, Clock::time_point now);
    void silenceCode();
    void writeCode(const Scene& scene, qint64 from, qint64 to);
    void startListening(const Scene& scene, Clock::time_point now);
    void look(const Scene& scene);
    // Whether it had better listen again at once.
    bool apply(const SyncWindow::Result& result);
    void again(Clock::duration after);
    void readTuning();
    QString makeFolder() const;
    void setStatus(const QString& state, const QString& error = {});

    Playback::AudioPlayer& player_;
    Surroundings surroundings_;
    QTimer timer_;
    QTimer readingTimer_;
    SyncTuning tuning_;
    QString directory_; // for finding out why; empty: nothing is kept
    bool on_ = false;
    QString microphone_;

    QHash<QString, int> codes_;
    QHash<QString, PlayedPace> paces_;
    // Where each is against the player when it's in step, if that isn't
    // simply together with it; none: to be found out.
    QHash<QString, std::optional<double>> targets_;
    QHash<QString, double> before_;
    SilenceWatch silence_;
    QHash<QString, int> missed_; // so many times in a row not made out
    QHash<QString, double> doubted_; // found off, but not surely yet

    // The player's code.
    std::unique_ptr<Playback::SideStream> side_;
    QString sideStream_; // of which track it is
    HiddenCode::Weights sideWeights_ {};
    qint64 writtenFrom_ = 0;
    qint64 writtenTo_ = 0;
    double sideLead_ = 0; // how much ahead a seek has to aim
    Clock::time_point sideSought_;
    std::optional<Clock::time_point> sideAligned_;
    // Followed the way the music is: whatever that gets wrong about an output,
    // it gets wrong about both.
    Playback::SoundTimeline sideTimeline_;
    std::vector<Pace::Point> sideReadings_;

    Phase phase_ = Phase::Waiting;
    QString scenery_; // all that mustn't change while listening
    Clock::time_point steadySince_;
    Clock::time_point nextAt_;
    Clock::time_point listenedSince_;
    int playedTicks_ = 0; // since the last check
    MicrophoneCapture::Recording recording_;
    MicrophoneMeter meter_;
    std::optional<Listened> listened_;
    std::future<SyncWindow::Result> looking_;
    std::atomic_bool leaving_ = false;
    QVariantMap status_ { { "state", QStringLiteral("off") } };
};

} // namespace WebRemote
