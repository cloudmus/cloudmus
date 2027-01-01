#pragma once

#include <QDateTime>
#include <QObject>
#include <QString>

#include <functional>

#include "Coro.h"
#include "LargeCover.h"
#include "Models.h"
#include "RowsModel.h"

namespace App {
class Core;
}

namespace ViewModel {

class MainScreen;
class PlaylistScreens;

// The details of one track, from any list, and what can be done with it: a
// sheet's worth of plain properties and slots over TrackActions, NowPlaying,
// and what Library::TrackStates knows. The track is picked first (show…()),
// then the sheet opens on what these say.
class TrackScreen : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList artistChoices READ artistChoices NOTIFY artistChoicesChanged)
    Q_PROPERTY(bool canOpenAlbum READ canOpenAlbum NOTIFY canOpenAlbumChanged)
    // What a picture shown large says of the track (Covers::ImageCaption::linesVariant()).
    Q_PROPERTY(QVariantList captionLines READ captionLines NOTIFY captionLinesChanged)
    Q_PROPERTY(QString title READ title NOTIFY titleChanged)
    Q_PROPERTY(QString artist READ artist NOTIFY artistChanged)
    Q_PROPERTY(QString album READ album NOTIFY albumChanged)
    Q_PROPERTY(qint64 durationMs READ durationMs NOTIFY durationMsChanged)
    Q_PROPERTY(QString coverUrl READ coverUrl NOTIFY coverUrlChanged)
    // It has a picture, whether or not that's at hand yet.
    Q_PROPERTY(bool hasCover READ hasCover NOTIFY coverUrlChanged)
    Q_PROPERTY(QString largeCoverUrl READ largeCoverUrl NOTIFY largeCoverUrlChanged)
    Q_PROPERTY(QString seed READ seed NOTIFY seedChanged)
    Q_PROPERTY(QString sourceName READ sourceName NOTIFY sourceNameChanged)
    Q_PROPERTY(QString quality READ quality NOTIFY qualityChanged)
    Q_PROPERTY(QDateTime lastPlayedAt READ lastPlayedAt NOTIFY lastPlayedAtChanged)
    Q_PROPERTY(bool isExplicit READ isExplicit NOTIFY isExplicitChanged)
    Q_PROPERTY(QString webUrl READ webUrl NOTIFY webUrlChanged)
    // Where its source keeps it, to read (Track.location): a file's path.
    Q_PROPERTY(QString location READ location NOTIFY locationChanged)
    Q_PROPERTY(bool liked READ liked NOTIFY likedChanged)
    Q_PROPERTY(bool disliked READ disliked NOTIFY dislikedChanged)
    Q_PROPERTY(bool canPlay READ canPlay NOTIFY canPlayChanged)
    // The queue's: a row of the main list is an entry to move or remove, a track
    // from elsewhere is added. Follows the queue while the sheet is open.
    Q_PROPERTY(bool canPlayNext READ canPlayNext NOTIFY canPlayNextChanged)
    Q_PROPERTY(bool canAddToEnd READ canAddToEnd NOTIFY canAddToEndChanged)
    Q_PROPERTY(bool canRemoveFromQueue READ canRemoveFromQueue NOTIFY canRemoveFromQueueChanged)
    Q_PROPERTY(bool canLike READ canLike NOTIFY canLikeChanged)
    Q_PROPERTY(bool canDislike READ canDislike NOTIFY canDislikeChanged)
    Q_PROPERTY(bool canStartRadio READ canStartRadio NOTIFY canStartRadioChanged)
    Q_PROPERTY(bool canDownload READ canDownload NOTIFY canDownloadChanged)
    Q_PROPERTY(bool canEditPlaylists READ canEditPlaylists NOTIFY canEditPlaylistsChanged)
    // Its source can delete it from where it keeps it (docs/protocol.md §7.11).
    Q_PROPERTY(bool canDelete READ canDelete NOTIFY canDeleteChanged)
    // loadPlaylists() under way; it failed.
    Q_PROPERTY(bool playlistsLoading READ playlistsLoading NOTIFY playlistsLoadingChanged)
    Q_PROPERTY(bool playlistsFailed READ playlistsFailed NOTIFY playlistsFailedChanged)

public:
    TrackScreen(App::Core& core, MainScreen& mainScreen, PlaylistScreens& playlists, QObject* parent = nullptr);

    RowsModel& playlistRows() { return playlistRows_; }

    QVariantList artistChoices() const;
    bool canOpenAlbum() const;
    QString title() const { return track_.title; }
    QString artist() const;
    QString album() const { return track_.album ? track_.album->title : QString(); }
    qint64 durationMs() const { return track_.durationMs; }
    QString coverUrl() const;
    bool hasCover() const { return !coverSource().isEmpty(); }
    QVariantList captionLines() const;
    QString largeCoverUrl() const { return largeCover_.url(); }
    QString seed() const;
    QString sourceName() const;
    QString quality() const;
    QDateTime lastPlayedAt() const;
    bool isExplicit() const { return track_.explicit_.value_or(false); }
    QString webUrl() const { return track_.webUrl.value_or(QString()); }
    QString location() const { return track_.location.value_or(QString()); }
    bool liked() const;
    bool disliked() const;
    bool canPlay() const { return bool(play_); }
    bool canPlayNext() const;
    bool canAddToEnd() const;
    bool canRemoveFromQueue() const;
    bool canLike() const;
    bool canDislike() const;
    bool canStartRadio() const;
    bool canDownload() const;
    bool canDelete() const;
    bool canEditPlaylists() const;
    bool playlistsLoading() const { return playlistsLoading_; }
    bool playlistsFailed() const { return playlistsFailed_; }

public slots:
    // The cover as large as there is, fetched for largeCoverUrl.
    void requestLargeCover();
    // A row of the main list, of the Playlist screen, or what plays.
    // (Rows as filtered there.)
    void showActiveRow(int filteredRow);
    void showOpenRow(int filteredRow);
    // ...of the playlist page at `depth` of the stack.
    void showOpenRowAt(int depth, int filteredRow);
    // A row of the search results.
    void showSearchRow(int row);
    void showPlaying();
    void openArtist(int depth, const QString& artistId);
    void openAlbum(int depth);

    void play();
    void playNext();
    // To the end of the queue.
    void addToQueue();
    void removeFromQueue();
    void toggleLiked();
    void toggleDisliked();
    // `title`: how the station is shown ("Radio: …"), in the view's language.
    void startRadio(const QString& title);
    void download();
    // Asked first, by the page.
    void deleteTrack();
    void loadPlaylists();
    void setInPlaylist(const QString& playlistId, bool in);

signals:
    void titleChanged();
    void captionLinesChanged();
    void artistChoicesChanged();
    void canOpenAlbumChanged();
    void artistChanged();
    void albumChanged();
    void locationChanged();
    void durationMsChanged();
    void coverUrlChanged();
    void largeCoverUrlChanged();
    void seedChanged();
    void sourceNameChanged();
    void qualityChanged();
    void lastPlayedAtChanged();
    void isExplicitChanged();
    void webUrlChanged();
    void likedChanged();
    void dislikedChanged();
    void canPlayChanged();
    void canPlayNextChanged();
    void canAddToEndChanged();
    void canRemoveFromQueueChanged();
    void canLikeChanged();
    void canDislikeChanged();
    void canStartRadioChanged();
    void canDownloadChanged();
    void canEditPlaylistsChanged();
    void canDeleteChanged();
    void playlistsLoadingChanged();
    void playlistsFailedChanged();

private:
    void show(const QString& sourceId, const Track& track, std::function<void()> play, quint64 uid = 0);
    // The queue's index of the entry shown, -1 if it wasn't one or has gone.
    int queueIndex() const;
    void announceQueue();
    void announce();
    void announceState();
    Rpc::Task<void> fetchPlaylists(QString sourceId, Track track);
    Rpc::Task<void> changePlaylist(QString sourceId, Track track, Playlist playlist, bool in);

    App::Core& core_;
    LargeCover largeCover_;
    MainScreen& mainScreen_;
    PlaylistScreens& playlistScreens_;
    RowsModel playlistRows_;
    QString sourceId_;
    Track track_;
    std::function<void()> play_;
    // Of the main list's row, once there's a queue; 0 otherwise.
    quint64 uid_ = 0;
    QList<Playlist> playlists_;
    QStringList containing_;
    QStringList changing_;
    bool playlistsLoading_ = false;
    bool playlistsFailed_ = false;
    void showPlaylists();
    // A cover as a file: URL for an Image, or empty while it downloads.
    QString localCoverUrl(const QString& cover) const;
    // The track's, or its album's.
    QString coverSource() const;
};

} // namespace ViewModel
