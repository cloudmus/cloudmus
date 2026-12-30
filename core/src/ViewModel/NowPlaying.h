#pragma once

#include <QObject>
#include <QString>
#include <QVariantAnimation>

#include <optional>

#include "Coro.h"
#include "Models.h"
#include "PlayMode.h"
#include "Throttle.h"

namespace App {
class Outbox;
}
namespace Config {
class Settings;
}
namespace Covers {
class CoverArtCache;
}
namespace History {
class PlaybackHistory;
}
namespace Library {
class TrackStates;
}
namespace Playback {
class PlaybackController;
}
namespace Rpc {
class SourceManager;
}

namespace ViewModel {

class Downloads;
class Messages;

// What's playing and what can be done about it: the track, playback state,
// play modes, volume, and the track's like/dislike/download/playlists
// actions — for every view of it (the transport bar, the hero panel, the
// tray; MPRIS and SMTC talk to Playback::PlaybackController directly). Views read
// it through the getters and the change signals and act only through its
// methods; nothing here knows about widgets.
//
// QML views on mobile hold a Qt Remote Objects replica of this, which only
// carries properties, signals and slots: so actions are slots, and each
// property has a notify signal of its own — for properties sharing one, a
// replica only brings the last one up to date.
class NowPlaying : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool hasTrack READ hasTrack NOTIFY hasTrackChanged)
    Q_PROPERTY(QString title READ title NOTIFY titleChanged)
    Q_PROPERTY(QString artist READ artist NOTIFY artistChanged)
    Q_PROPERTY(QString coverUrl READ coverUrl NOTIFY coverUrlChanged)
    Q_PROPERTY(QString backgroundSeed READ backgroundSeed NOTIFY backgroundSeedChanged)
    // Which way the queue went to this track: 1 on, -1 back. Told before the
    // track's own properties, for a view to animate their change that way.
    Q_PROPERTY(int trackDirection READ trackDirection NOTIFY trackDirectionChanged)
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(qint64 positionMs READ positionMs NOTIFY positionMsChanged)
    Q_PROPERTY(qint64 durationMs READ durationMs NOTIFY durationMsChanged)
    // How far the track has been fetched; -1 for a local file, which isn't.
    Q_PROPERTY(qint64 bufferedMs READ bufferedMs NOTIFY bufferedChanged)
    Q_PROPERTY(bool queueAvailable READ queueAvailable NOTIFY queueAvailabilityChanged)
    Q_PROPERTY(QString webUrl READ webUrl NOTIFY webUrlChanged)
    Q_PROPERTY(bool shuffle READ shuffle WRITE setShuffle NOTIFY shuffleChanged)
    Q_PROPERTY(bool radio READ isRadio NOTIFY radioChanged)
    // Playback::RepeatMode, as an int for a replica.
    Q_PROPERTY(int repeat READ repeat NOTIFY repeatChanged)
    Q_PROPERTY(bool liked READ liked NOTIFY likedChanged)
    Q_PROPERTY(bool likeSupported READ likeSupported NOTIFY likeSupportedChanged)
    Q_PROPERTY(bool disliked READ disliked NOTIFY dislikedChanged)
    Q_PROPERTY(bool dislikeSupported READ dislikeSupported NOTIFY dislikeSupportedChanged)
    Q_PROPERTY(int volume READ volume WRITE setVolume NOTIFY volumeChanged)
    Q_PROPERTY(bool quiet READ quiet WRITE setQuiet NOTIFY quietChanged)

public:
    // How long the volume glides between normal and quiet. A full second: a
    // shorter fade was a jolt to the ears, not a fade. The volume slider
    // follows the same course.
    static constexpr int fadeMs = 1000;

    NowPlaying(Playback::PlaybackController& playback, Rpc::SourceManager& sourceManager,
        Library::TrackStates& trackStates, History::PlaybackHistory& history, Config::Settings& settings,
        Downloads& downloads, Messages& messages, QObject* parent = nullptr);

    // --- the track
    bool hasTrack() const;
    // The track to show while the player has none loaded: the one Play goes
    // on with, from where it was left (ActivePlaylist::savedEntry()).
    void setSavedTrack(const QString& sourceId, const std::optional<Track>& track);
    // Only meaningful while hasTrack().
    const Track& track() const;
    QString sourceId() const;
    QString webUrl() const;
    // Empty without a track.
    QString title() const;
    // Its artists, joined.
    QString artist() const;
    // A local file's URL (see setCovers()), once the cover is at hand.
    QString coverUrl() const;
    int trackDirection() const { return trackDirection_; }
    // What the generated background behind a track is made from: its album,
    // so it stays the same through an album, or else its title.
    static QString backgroundSeed(const Track& track);
    QString backgroundSeed() const { return hasTrack() ? backgroundSeed(track()) : QString(); }
    // Where coverUrl() comes from; without one it's empty.
    void setCovers(Covers::CoverArtCache* covers);
    // Where a like goes that the source can't be told yet; without one it
    // fails as it did.
    void setOutbox(App::Outbox* outbox) { outbox_ = outbox; }

    // --- playback
    bool playing() const;
    bool loading() const { return loading_; }
    bool queueAvailable() const;
    qint64 positionMs() const;
    qint64 durationMs() const;
    qint64 bufferedMs() const { return bufferedMs_; }
    // The level of the mode in effect: the quiet one while quiet(), else the
    // normal one. Quiet mode ducks the sound without pausing or muting, and
    // the playback volume glides between the two levels.
    int volume() const { return quiet_ ? quietVolume_ : volume_; }
    bool quiet() const { return quiet_; }
    void setQuiet(bool on);

    // --- play modes, as in effect for the current queue (a radio can't
    // shuffle or repeat its whole list — see PlaybackController)
    bool shuffle() const;
    Playback::RepeatMode repeatMode() const;
    bool isRadio() const;
    void setShuffle(bool on);
    void setRepeatMode(Playback::RepeatMode mode);
    int repeat() const { return int(repeatMode()); }
    // What the repeat button goes to next: a radio has no list to repeat.
    static Playback::RepeatMode nextRepeatMode(Playback::RepeatMode mode, bool radio);

    // --- what can be done about the track. `…Supported` is what its
    // source declares; `…Busy` is a request in flight — while it is,
    // liked/disliked already show the state asked for.
    struct Feedback {
        bool likeSupported = false;
        bool liked = false;
        bool likeBusy = false;
        bool dislikeSupported = false;
        bool disliked = false;
        bool dislikeBusy = false;
        bool downloadSupported = false;
        bool downloadBusy = false;
        bool playlistsSupported = false;
    };
    Feedback feedback() const;
    bool liked() const { return feedback().liked; }
    bool likeSupported() const { return feedback().likeSupported; }
    bool disliked() const { return feedback().disliked; }
    bool dislikeSupported() const { return feedback().dislikeSupported; }
    void download();

    // The same for any track (the track lists' context menus).
    // `announce`: tell the user once it's done — the toolbar's own button
    // already shows it. (Downloading any track: ViewModel::Downloads.)
    Rpc::Task<void> setTrackLiked(QString sourceId, QString trackId, bool liked, bool announce);
    Rpc::Task<void> setTrackDisliked(QString sourceId, QString trackId, bool disliked, bool announce);
    // What a like or dislike changes here once it's sent, or queued to be.
    void applyLiked(const QString& sourceId, const QString& trackId, bool liked, bool announce);
    void applyDisliked(const QString& sourceId, const QString& trackId, bool disliked, bool announce);
    // Into the outbox (true), when the source can't be told now.
    bool queueRating(const QString& sourceId, const QString& trackId, const QString& method);

public slots:
    void setVolume(int volume0To100);
    // The same, fading there: for a change nobody makes by hand at the moment.
    void glideToVolume(int volume0To100);
    // Plays or pauses whatever the state: for what asks for one or the other
    // (a media button, the audio focus).
    void play();
    void pause();
    void togglePause();
    void next();
    void previous();
    void stop();
    void seek(qint64 positionMs);
    void setLiked(bool liked);
    void setDisliked(bool disliked);
    void toggleShuffle();
    void cycleRepeat();

signals:
    // A new track started, or the current one went away (hasTrack() false).
    void trackChanged();
    // Play was asked for with nothing loaded: only a saved track, if that.
    void resumeRequested();
    // Next (1) or previous (-1) from the saved track.
    void stepRequested(int delta);
    // Asked to stop: on Android the playback service ends with it.
    void stopped();
    // The same, per property (see the class's comment).
    void hasTrackChanged();
    void titleChanged();
    void artistChanged();
    void coverUrlChanged();
    void backgroundSeedChanged();
    void trackDirectionChanged();
    void webUrlChanged();
    void shuffleChanged();
    void radioChanged();
    void repeatChanged();
    void likedChanged();
    void likeSupportedChanged();
    void dislikedChanged();
    void dislikeSupportedChanged();
    // At most a few times a second: they cross a process on mobile.
    void positionMsChanged();
    void durationMsChanged();
    void playingChanged(bool playing);
    void loadingChanged(bool loading);
    void positionChanged(qint64 positionMs, qint64 durationMs);
    // The position jumped, rather than moved on as it plays.
    void seeked();
    void bufferedChanged(qint64 bufferedMs); // -1: not cached (a local file)
    void queueAvailabilityChanged(bool available);
    void playModesChanged();
    // The level shown for the mode in effect — also emitted when quiet mode
    // switches it.
    void volumeChanged(int volume0To100);
    void quietChanged(bool quiet);
    void feedbackChanged();
    // The source took a like/dislike from the user: `action` is "like",
    // "unlike", "dislike" or "undislike".
    void feedbackSent(const QString& sourceId, const QString& action);

private:
    void changeVolume(int volume0To100, bool animated);
    void emitTrackChanged();
    void step(int delta);
    void updateTrackDirection();
    QString coverSource() const;
    bool isCurrent(const QString& sourceId, const QString& trackId) const;
    bool isShownTrack(const QString& sourceId, const QString& trackId) const;
    QJsonObject capabilities(const QString& sourceId) const;
    void resetBusy();
    void applyVolume(bool animated);

    Playback::PlaybackController& playback_;
    Rpc::SourceManager& sourceManager_;
    Library::TrackStates& trackStates_;
    History::PlaybackHistory& history_;
    Config::Settings& settings_;
    Downloads& downloads_;
    Messages& messages_;
    Covers::CoverArtCache* covers_ = nullptr;
    Timing::Throttle positionThrottle_;

    bool loading_ = false;
    qint64 durationMs_ = 0;
    int trackDirection_ = 1;
    QString lastSourceId_;
    QString lastTrackId_;
    qint64 bufferedMs_ = 0;
    int volume_ = 100;
    int quietVolume_ = 30;
    bool quiet_ = false;
    // Drives the volume mpv gets, so switching modes fades instead of jumping.
    QVariantAnimation fade_;
    // In-flight requests for the current track, with the state asked for.
    std::optional<bool> pendingLiked_;
    std::optional<bool> pendingDisliked_;
    // Likes and dislikes, one after another (see setTrackLiked()).
    Rpc::Sequence rating_;
    App::Outbox* outbox_ = nullptr;
    // Shown while the player has nothing loaded (setSavedTrack()).
    QString savedSourceId_;
    std::optional<Track> savedTrack_;
};

} // namespace ViewModel
