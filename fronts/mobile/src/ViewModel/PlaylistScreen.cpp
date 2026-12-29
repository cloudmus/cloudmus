#include "PlaylistScreen.h"

#include <algorithm>

#include "FileUrl.h"
#include "ArtistRows.h"
#include "Core.h"
#include "ImageCaption.h"

namespace ViewModel {

PlaylistScreen::PlaylistScreen(App::Core& core, QObject* parent)
    : QObject(parent)
    , core_(core)
    , largeCover_(core.coverArtCache())
    , open_(core.sourceManager(), core.trackStates(), core.coverArtCache(), core.playbackHistory(),
          core.activePlaylist(), core.playlistEditing(), core.messages(), core.playlistTracks())
    , folders_({ "playlistId", "title", "trackCount", "sizeText", "coverUrl", "coverIcon" })
    , entries_(folders_, filter_, tracks_.roleNames())
{
    tracks_.setTrackStates(&core.trackStates());
    tracks_.setPreload(&core.preload());
    tracks_.setCaching(&core.caching());
    tracks_.setCovers(&core.coverArtCache());
    filter_.setSourceModel(&tracks_);

    connect(&open_, &OpenPlaylist::rowsChanged, this, &PlaylistScreen::refill);
    connect(&open_, &OpenPlaylist::headerChanged, this, &PlaylistScreen::announce);
    connect(&open_, &OpenPlaylist::loadingChanged, this, &PlaylistScreen::loadingChanged);
    connect(&core.nowPlaying(), &NowPlaying::trackChanged, this, &PlaylistScreen::markCurrent);
    connect(&core.sources(), &Sources::sourceChanged, this, &PlaylistScreen::announce);
    connect(&core.coverArtCache(), &Covers::CoverArtCache::pixmapReady, this, [this](const QString& url) {
        if (largeCover_.ready(url))
            emit largeCoverUrlChanged();
        if (open_.context().playlist.coverUrl == url)
            emit coverUrlChanged();
    });
    connect(&core.savedItems(), &Library::SavedItems::changed, this, [this](const QString& sourceId) {
        if (open_.context().sourceId == sourceId) {
            emit isSavedChanged();
            emit isFavoriteChanged();
        }
    });
    connect(&core.trackDeletion(), &App::TrackDeletion::deleted, &open_, &OpenPlaylist::dropTracks);
    connect(&core.downloads(), &Downloads::changed, this, &PlaylistScreen::readDownload);
    connect(&core.sources(), &Sources::sourceRemoved, this, [this](const QString& sourceId) {
        if (!open_.context().isHistory && open_.context().sourceId == sourceId) {
            close();
            emit closed();
        }
    });
}

QString PlaylistScreen::title() const
{
    const PlaylistContext& context = open_.context();
    return context.isHistory ? tr("History") : context.playlist.title;
}

QString PlaylistScreen::sizeText() const
{
    const PlaylistContext& context = open_.context();
    return context.isHistory ? QString() : ViewModel::playlistSizeText(context.playlist);
}

QString PlaylistScreen::coverUrl() const
{
    return coverFileUrl(core_.coverArtCache(), open_.context().playlist.coverUrl.value_or(QString()));
}

QString PlaylistScreen::coverIcon() const
{
    const PlaylistContext& context = open_.context();
    return context.isHistory ? QStringLiteral("history") : ViewModel::playlistCoverIcon(context.playlist);
}

bool PlaylistScreen::isFavorite() const
{
    const PlaylistContext& context = open_.context();
    return context.playlist.kind == QStringLiteral("album") ? isSaved()
        : isListed() && core_.sources().isFavorite(context.sourceId, context.playlist.id);
}

bool PlaylistScreen::canSave() const
{
    const auto& context = open_.context();
    return context.playlist.kind == QStringLiteral("album")
        && core_.savedItems().canSave(context.sourceId, Library::SavedItems::Kind::Album);
}

bool PlaylistScreen::isSaved() const
{
    const auto& context = open_.context();
    return context.playlist.kind == QStringLiteral("album")
        && core_.savedItems().isSaved(context.sourceId, Library::SavedItems::Kind::Album, context.playlist.id);
}

bool PlaylistScreen::canStar() const
{
    return open_.context().playlist.kind == QStringLiteral("album") ? canSave() : isListed();
}

void PlaylistScreen::toggleSaved()
{
    const auto& context = open_.context();
    if (canSave())
        core_.savedItems().setSaved(context.sourceId, context.playlist, !isSaved());
}

QList<PlaylistArtist> PlaylistScreen::albumArtists() const
{
    const auto& context = open_.context();
    return core_.trackActions().artists(context.sourceId, context.playlist);
}

QVariantList PlaylistScreen::artistChoices() const { return artistRows(albumArtists()); }

QVariantList PlaylistScreen::captionLines() const
{
    Covers::ImageCaption caption;
    caption.kind = Covers::ImageCaption::Kind::Album;
    caption.title = open_.context().playlist.title;
    QStringList names;
    for (const PlaylistArtist& artist : albumArtists())
        names.append(artist.name);
    caption.artist = names.join(QStringLiteral(", "));
    return caption.linesVariant();
}

QVariantList PlaylistScreen::links() const
{
    QVariantList rows;
    for (const ArtistLink& link : about_.links)
        rows.append(QVariantMap { { QStringLiteral("title"), link.title }, { QStringLiteral("url"), link.url },
            { QStringLiteral("kind"), link.kind } });
    return rows;
}

void PlaylistScreen::requestLargeCover()
{
    if (largeCover_.request())
        emit largeCoverUrlChanged();
}

bool PlaylistScreen::canDownload() const
{
    const PlaylistContext& context = open_.context();
    return !context.isHistory && core_.trackActions().canDownloadPlaylist(context.sourceId, context.playlist);
}

void PlaylistScreen::openPlaylist(const QString& sourceId, const QString& playlistId) { show(sourceId, playlistId); }

bool PlaylistScreen::canDeletePlaylist() const
{
    const PlaylistContext& context = open_.context();
    return !context.isHistory && core_.trackDeletion().canDelete(context.sourceId, context.playlist);
}

bool PlaylistScreen::canDeleteTracks() const
{
    return std::any_of(open_.rows().cbegin(), open_.rows().cend(), [this](const OpenPlaylist::Row& row) {
        return core_.trackDeletion().canDelete(row.sourceId, row.track);
    });
}

void PlaylistScreen::deleteRows(const QVariantList& rows)
{
    // By source: History mixes them.
    QHash<QString, QStringList> bySource;
    for (const QVariant& value : rows) {
        const int row = filter_.sourceRow(value.toInt());
        if (row < 0 || row >= open_.rows().size())
            continue;
        const OpenPlaylist::Row& entry = open_.rows().at(row);
        if (core_.trackDeletion().canDelete(entry.sourceId, entry.track))
            bySource[entry.sourceId].append(entry.track.id);
    }
    for (auto it = bySource.cbegin(); it != bySource.cend(); ++it)
        core_.trackDeletion().deleteTracks(it.key(), it.value());
}

void PlaylistScreen::deletePlaylist()
{
    if (!canDeletePlaylist())
        return;
    const PlaylistContext& context = open_.context();
    core_.trackDeletion().deletePlaylist(context.sourceId, context.playlist);
    // It's gone: its page with it, back where it was opened from.
    emit closed();
}

void PlaylistScreen::show(const QString& sourceId, const QString& playlistId)
{
    const QList<Playlist> playlists = core_.sources().playlists(sourceId);
    const auto it = std::find_if(
        playlists.cbegin(), playlists.cend(), [&](const Playlist& playlist) { return playlist.id == playlistId; });
    if (it == playlists.cend())
        return;
    openAlbum(sourceId, *it);
}

void PlaylistScreen::prepareOpen()
{
    filter_.setNeedle(QString());
    folderNeedle_.clear();
}

void PlaylistScreen::openAlbum(const QString& sourceId, const Playlist& album)
{
    prepareOpen();
    open_.open(sourceId, album);
}

void PlaylistScreen::openHistory()
{
    prepareOpen();
    open_.openHistory();
}

void PlaylistScreen::refresh()
{
    if (!canRefresh())
        return;
    const PlaylistContext& context = open_.context();
    if (!context.isHistory && !context.sourceId.isEmpty()
        && (context.playlist.kind == QStringLiteral("folder") || folders_.rowCount() > 0)) {
        core_.sources().refresh(context.sourceId);
    }
    open_.refresh();
}

void PlaylistScreen::close()
{
    open_.close();
}

void PlaylistScreen::playRow(int row) { open_.playRow(filter_.sourceRow(row)); }

void PlaylistScreen::playAll() { open_.playAll(); }

void PlaylistScreen::setFilter(const QString& text)
{
    filter_.setNeedle(text);
    // The subfolders are filtered by their titles, as the tracks are.
    folderNeedle_ = text.trimmed();
    rebuildFolders();
}

void PlaylistScreen::toggleFavorite()
{
    const PlaylistContext& context = open_.context();
    if (context.playlist.kind == QStringLiteral("album"))
        toggleSaved();
    else if (isListed())
        core_.sources().toggleFavorite(context.sourceId, context.playlist.id);
}

void PlaylistScreen::downloadAll()
{
    if (canDownload())
        core_.downloads().downloadPlaylist(open_.context().sourceId, open_.context().playlist);
}

void PlaylistScreen::readDownload()
{
    const PlaylistContext& context = open_.context();
    const Downloads::Job* job
        = (context.isHistory || !playlistHasSource(context.playlist))
        ? nullptr : core_.downloads().playlistJob(context.sourceId, context.playlist.id);
    // Saving turned on or off in Settings.
    if (const bool can = canDownload(); can != canDownload_) {
        canDownload_ = can;
        emit canDownloadChanged();
    }
    const bool downloading = job != nullptr;
    const double progress = job != nullptr ? job->progress() : -1;
    if (downloading != downloading_) {
        downloading_ = downloading;
        emit downloadingChanged();
    }
    if (progress != downloadProgress_) {
        downloadProgress_ = progress;
        emit downloadProgressChanged();
    }
}

void PlaylistScreen::refill()
{
    QList<TrackListModel::MixedSourceEntry> rows;
    rows.reserve(open_.rows().size());
    for (const OpenPlaylist::Row& row : open_.rows())
        rows.append({ row.sourceId, row.track, row.playedAt });
    // In place: the cached list first, then the fetched one, then edits; a
    // view far down the list stays where it is, and only what changed is sent
    // to the views' process. Another playlist's rows start over.
    tracks_.updateMixedSourceTracks(rows);
    markCurrent();
    emit countChanged();
    emit canDeleteTracksChanged();
}

void PlaylistScreen::markCurrent()
{
    const NowPlaying& now = core_.nowPlaying();
    tracks_.setCurrentTrack(now.sourceId(), now.hasTrack() ? now.track().id : QString());
}

void PlaylistScreen::announce()
{
    const auto& context = open_.context();
    if (largeCover_.update(context.sourceId, context.playlist.id, context.playlist.largeCoverUrl.value_or(QString()),
            context.playlist.coverUrl.value_or(QString())))
        emit largeCoverUrlChanged();
    emit canSaveChanged();
    emit isSavedChanged();
    emit canStarChanged();
    emit artistChoicesChanged();
    about_ = albumAbout(context.playlist);
    emit descriptionChanged();
    emit linksChanged();
    emit captionLinesChanged();
    emit titleChanged();
    emit subtitleChanged();
    emit isListedChanged();
    emit countChanged();
    emit sizeTextChanged();
    emit coverUrlChanged();
    emit coverIconChanged();
    emit canRefreshChanged();
    emit isRadioChanged();
    emit isHistoryChanged();
    emit isFavoriteChanged();
    canDownload_ = canDownload();
    emit canDownloadChanged();
    readDownload();
    emit canDeletePlaylistChanged();
    emit canDeleteTracksChanged();
    rebuildFolders();
}

void PlaylistScreen::rebuildFolders()
{
    QList<QVariantHash> rows;
    const PlaylistContext& context = open_.context();
    if (!context.isHistory && playlistHasSource(context.playlist) && !context.sourceId.isEmpty()) {
        for (const Playlist& playlist : core_.sources().playlists(context.sourceId)) {
            if (playlist.parentId != context.playlist.id)
                continue;
            if (!matchesFilter(playlist.title, folderNeedle_))
                continue;
            const QString cover = coverFileUrl(core_.coverArtCache(), playlist.coverUrl.value_or(QString()));
            rows.append({
                { QStringLiteral("playlistId"), playlist.id },
                { QStringLiteral("title"), playlist.title },
                { QStringLiteral("trackCount"), playlist.trackCount },
                { QStringLiteral("sizeText"), ViewModel::playlistSizeText(playlist) },
                { QStringLiteral("coverIcon"), ViewModel::playlistCoverIcon(playlist) },
                { QStringLiteral("coverUrl"), cover },
            });
        }
    }
    // The last navigation level can be reused for another folder without
    // closing first; its delegates must not carry pictures into that folder.
    const bool contextChanged = !context.sameAs(folderContext_);
    folderContext_ = context;
    folders_.setRows(rows, contextChanged);
    if (folders_.rowCount() != shownFolderCount_) {
        shownFolderCount_ = folders_.rowCount();
        emit folderCountChanged();
    }
}

} // namespace ViewModel
