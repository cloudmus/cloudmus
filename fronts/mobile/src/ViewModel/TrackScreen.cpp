#include "TrackScreen.h"

#include <algorithm>

#include "FileUrl.h"
#include "ActiveTracks.h"
#include "ArtistRows.h"
#include "Core.h"
#include "ImageCaption.h"
#include "MainScreen.h"
#include "PlaybackController.h"
#include "PlaylistScreens.h"
#include "TrackListModel.h"

namespace ViewModel {

TrackScreen::TrackScreen(App::Core& core, MainScreen& mainScreen, PlaylistScreens& playlists, QObject* parent)
    : QObject(parent)
    , core_(core)
    , largeCover_(core.coverArtCache())
    , mainScreen_(mainScreen)
    , playlistScreens_(playlists)
    , playlistRows_({ "playlistId", "title", "trackCount", "coverUrl", "coverIcon", "contains", "changing" })
{
    connect(&core.trackStates(), &Library::TrackStates::changed, this,
        [this](const QString& sourceId, const QString& trackId) {
            if (sourceId == sourceId_ && trackId == track_.id)
                announceState();
        });
    connect(&core.trackStates(), &Library::TrackStates::bulkChanged, this, &TrackScreen::announceState);
    Playback::PlaybackController& playback = core.playback();
    connect(&playback, &Playback::PlaybackController::queueChanged, this, &TrackScreen::announceQueue);
    connect(&playback, &Playback::PlaybackController::playOrderChanged, this, &TrackScreen::announceQueue);
    connect(&playback, &Playback::PlaybackController::trackChanged, this, &TrackScreen::announceQueue);
    connect(&playback, &Playback::PlaybackController::loadingChanged, this, &TrackScreen::announceQueue);
    connect(&core.coverArtCache(), &Covers::CoverArtCache::pixmapReady, this, [this](const QString& url) {
        if (largeCover_.ready(url))
            emit largeCoverUrlChanged();
        emit coverUrlChanged();
        // A playlist's cover, come in after the list.
        showPlaylists();
    });
}

QString TrackScreen::artist() const
{
    QStringList names;
    for (const Artist& artist : track_.artists)
        names.append(artist.name);
    return names.join(QStringLiteral(", "));
}

QString TrackScreen::coverUrl() const
{
    return localCoverUrl(
        track_.coverUrl.value_or(track_.album ? track_.album->coverUrl.value_or(QString()) : QString()));
}

QString TrackScreen::localCoverUrl(const QString& cover) const
{
    return coverFileUrl(core_.coverArtCache(), cover);
}

void TrackScreen::requestLargeCover()
{
    if (largeCover_.request())
        emit largeCoverUrlChanged();
}

QVariantList TrackScreen::captionLines() const
{
    Covers::ImageCaption caption;
    caption.kind = Covers::ImageCaption::Kind::Track;
    caption.title = track_.title;
    caption.artist = artist();
    caption.album = album();
    return caption.linesVariant();
}

QString TrackScreen::seed() const { return NowPlaying::backgroundSeed(track_); }

QString TrackScreen::sourceName() const { return core_.sources().model().sourceName(sourceId_); }

QString TrackScreen::quality() const
{
    const auto quality = core_.trackStates().state(sourceId_, track_.id).streamQuality;
    return quality ? Library::streamQualityText(*quality, tr("%1 kbps")) : QString();
}

QDateTime TrackScreen::lastPlayedAt() const { return core_.trackStates().state(sourceId_, track_.id).lastPlayedAt; }

bool TrackScreen::liked() const { return core_.trackStates().state(sourceId_, track_.id).liked.value_or(false); }

bool TrackScreen::disliked() const { return core_.trackStates().state(sourceId_, track_.id).disliked.value_or(false); }

bool TrackScreen::canLike() const { return core_.trackActions().available(sourceId_).like; }

bool TrackScreen::canDislike() const { return core_.trackActions().available(sourceId_).dislike; }

bool TrackScreen::canStartRadio() const { return core_.trackActions().available(sourceId_).radio; }

bool TrackScreen::canDownload() const { return core_.trackActions().available(sourceId_).download; }

bool TrackScreen::canDelete() const { return core_.trackDeletion().canDelete(sourceId_, track_); }

bool TrackScreen::canEditPlaylists() const { return core_.trackActions().available(sourceId_).playlists; }

void TrackScreen::showActiveRow(int filteredRow)
{
    const int row = mainScreen_.rows().sourceRow(filteredRow);
    TrackListModel& tracks = core_.activeTracks();
    if (row < 0 || row >= tracks.rowCount())
        return;
    const quint64 uid = tracks.data(tracks.index(row), ActiveTracks::UidRole).toULongLong();
    show(tracks.sourceIdAt(row), tracks.trackAt(row), [this, row] { core_.activePlaylist().playRow(row); }, uid);
}

void TrackScreen::showOpenRow(int filteredRow) { showOpenRowAt(0, filteredRow); }

void TrackScreen::showOpenRowAt(int depth, int filteredRow)
{
    PlaylistScreen& playlist = playlistScreens_.at(depth);
    const int row = playlist.rows().sourceRow(filteredRow);
    const TrackListModel& tracks = playlist.allRows();
    if (row < 0 || row >= tracks.rowCount())
        return;
    show(tracks.sourceIdAt(row), tracks.trackAt(row), [&playlist, row] { playlist.open().playRow(row); });
}

void TrackScreen::showSearchRow(int row)
{
    const auto& tracks = core_.search().tracks();
    if (row < 0 || row >= tracks.size())
        return;
    const QString sourceId = tracks[row].sourceId;
    const QString trackId = tracks[row].track.id;
    show(sourceId, tracks[row].track, [this, sourceId, trackId] {
        const auto& current = core_.search().tracks();
        for (int i = 0; i < current.size(); ++i) {
            if (current[i].sourceId == sourceId && current[i].track.id == trackId) {
                core_.search().playTrack(i);
                return;
            }
        }
    });
}

QVariantList TrackScreen::artistChoices() const
{
    return artistRows(core_.trackActions().artists(sourceId_, track_));
}

bool TrackScreen::canOpenAlbum() const { return core_.trackActions().album(sourceId_, track_).has_value(); }

void TrackScreen::openArtist(int depth, const QString& artistId)
{
    for (const Artist& artist : core_.trackActions().artists(sourceId_, track_)) {
        if (artist.id == artistId) {
            playlistScreens_.openArtist(depth, sourceId_, artist.id, artist.name);
            return;
        }
    }
}

void TrackScreen::openAlbum(int depth)
{
    if (const auto album = core_.trackActions().album(sourceId_, track_))
        playlistScreens_.openAlbum(depth, sourceId_, *album);
}

void TrackScreen::showPlaying()
{
    const NowPlaying& now = core_.nowPlaying();
    if (now.hasTrack())
        show(now.sourceId(), now.track(), { });
}

void TrackScreen::show(const QString& sourceId, const Track& track, std::function<void()> play, quint64 uid)
{
    uid_ = uid;
    sourceId_ = sourceId;
    track_ = track;
    play_ = std::move(play);
    playlists_.clear();
    containing_.clear();
    changing_.clear();
    showPlaylists();
    // A cached track's quality comes from its file, when asked for.
    core_.trackStates().requestStreamQuality(sourceId_, track_.id);
    announce();
}

int TrackScreen::queueIndex() const
{
    const auto& queue = core_.playback().queue();
    for (int index = 0; uid_ != 0 && index < queue.size(); ++index) {
        if (queue[index].uid == uid_)
            return index;
    }
    return -1;
}

bool TrackScreen::canPlayNext() const { return queueIndex() < 0 || core_.activePlaylist().canMoveToPlayNext(uid_); }

bool TrackScreen::canAddToEnd() const
{
    const int index = queueIndex();
    return index < 0 || core_.playback().canEditQueueIndex(index);
}

bool TrackScreen::canRemoveFromQueue() const { return core_.playback().canEditQueueIndex(queueIndex()); }

void TrackScreen::play()
{
    // An entry may have moved since it was shown, or gone.
    if (uid_ != 0) {
        const auto entries = core_.activePlaylist().entries();
        for (int row = 0; row < entries.size(); ++row) {
            if (entries[row].uid == uid_) {
                core_.activePlaylist().playRow(row);
                return;
            }
        }
        core_.trackActions().playNow(sourceId_, track_);
    } else if (play_) {
        play_();
    }
}

void TrackScreen::playNext()
{
    if (queueIndex() >= 0)
        core_.activePlaylist().moveToPlayNext(uid_);
    else
        core_.trackActions().playNext(sourceId_, track_);
}

void TrackScreen::addToQueue()
{
    if (queueIndex() >= 0)
        core_.activePlaylist().moveInQueue(uid_, 0);
    else
        core_.trackActions().addToQueue(sourceId_, track_);
}

void TrackScreen::removeFromQueue() { core_.activePlaylist().removeFromQueue(uid_); }

void TrackScreen::announceQueue()
{
    emit canPlayNextChanged();
    emit canAddToEndChanged();
    emit canRemoveFromQueueChanged();
}

void TrackScreen::toggleLiked()
{
    core_.nowPlaying().setTrackLiked(sourceId_, track_.id, !liked(), /*announce=*/true).detach();
}

void TrackScreen::toggleDisliked()
{
    core_.nowPlaying().setTrackDisliked(sourceId_, track_.id, !disliked(), /*announce=*/true).detach();
}

void TrackScreen::startRadio(const QString& title) { core_.trackActions().startRadio(sourceId_, track_, title); }

void TrackScreen::download() { core_.downloads().downloadTrack(sourceId_, track_); }

void TrackScreen::deleteTrack()
{
    if (canDelete())
        core_.trackDeletion().deleteTracks(sourceId_, { track_.id });
}

void TrackScreen::loadPlaylists() { fetchPlaylists(sourceId_, track_).detach(); }

Rpc::Task<void> TrackScreen::fetchPlaylists(QString sourceId, Track track)
{
    playlistsLoading_ = true;
    playlistsFailed_ = false;
    emit playlistsLoadingChanged();
    emit playlistsFailedChanged();
    const auto membership = co_await core_.playlistEditing().membership(sourceId, track.id);
    // The sheet may have moved on to another track meanwhile.
    if (sourceId != sourceId_ || track.id != track_.id)
        co_return;
    playlistsLoading_ = false;
    playlistsFailed_ = !membership.has_value();
    if (membership) {
        playlists_ = membership->playlists;
        containing_ = membership->containing;
    }
    showPlaylists();
    emit playlistsLoadingChanged();
    emit playlistsFailedChanged();
}

void TrackScreen::setInPlaylist(const QString& playlistId, bool in)
{
    const auto it = std::find_if(
        playlists_.cbegin(), playlists_.cend(), [&](const Playlist& playlist) { return playlist.id == playlistId; });
    if (it != playlists_.cend() && !changing_.contains(playlistId))
        changePlaylist(sourceId_, track_, *it, in).detach();
}

Rpc::Task<void> TrackScreen::changePlaylist(QString sourceId, Track track, Playlist playlist, bool in)
{
    changing_.append(playlist.id);
    showPlaylists();
    const bool done = co_await core_.playlistEditing().setTrackInPlaylist(sourceId, track, playlist, in);
    changing_.removeAll(playlist.id);
    if (sourceId == sourceId_ && track.id == track_.id && done) {
        if (in)
            containing_.append(playlist.id);
        else
            containing_.removeAll(playlist.id);
    }
    showPlaylists();
}

void TrackScreen::showPlaylists()
{
    QList<QVariantHash> rows;
    for (const Playlist& playlist : std::as_const(playlists_)) {
        rows.append({
            { QStringLiteral("playlistId"), playlist.id },
            { QStringLiteral("title"), playlist.title },
            { QStringLiteral("trackCount"), playlist.trackCount },
            { QStringLiteral("coverUrl"), localCoverUrl(playlist.coverUrl.value_or(QString())) },
            { QStringLiteral("coverIcon"), ViewModel::playlistCoverIcon(playlist) },
            { QStringLiteral("contains"), containing_.contains(playlist.id) },
            { QStringLiteral("changing"), changing_.contains(playlist.id) },
        });
    }
    playlistRows_.setRows(rows);
}

void TrackScreen::announceState()
{
    emit likedChanged();
    emit dislikedChanged();
    emit qualityChanged();
    emit lastPlayedAtChanged();
}

void TrackScreen::announce()
{
    emit captionLinesChanged();
    emit titleChanged();
    emit artistChoicesChanged();
    emit canOpenAlbumChanged();
    emit artistChanged();
    emit albumChanged();
    emit durationMsChanged();
    if (largeCover_.update(sourceId_, track_.id, QString(),
            track_.coverUrl.value_or(track_.album ? track_.album->coverUrl.value_or(QString()) : QString())))
        emit largeCoverUrlChanged();
    emit coverUrlChanged();
    emit seedChanged();
    emit sourceNameChanged();
    emit isExplicitChanged();
    emit webUrlChanged();
    emit locationChanged();
    emit canPlayChanged();
    announceQueue();
    emit canLikeChanged();
    emit canDislikeChanged();
    emit canStartRadioChanged();
    emit canDownloadChanged();
    emit canEditPlaylistsChanged();
    emit canDeleteChanged();
    announceState();
}

} // namespace ViewModel
