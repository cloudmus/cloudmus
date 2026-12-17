#include "MainScreen.h"

#include <utility>

#include "FileUrl.h"
#include "Caching.h"
#include "PlaybackController.h"
#include "Preload.h"

#include "ArtistRows.h"
#include "Core.h"

namespace ViewModel {

MainScreen::MainScreen(App::Core& core, QObject* parent)
    : QObject(parent)
    , core_(core)
{
    filter_.setSourceModel(&core.activeTracks());
    // After the filter's own: a mark that moved, rows that came and went, a
    // filter typed.
    connect(&filter_, &QAbstractItemModel::rowsInserted, this, &MainScreen::readCurrentRow);
    connect(&filter_, &QAbstractItemModel::rowsRemoved, this, &MainScreen::readCurrentRow);
    connect(&filter_, &QAbstractItemModel::rowsMoved, this, &MainScreen::readCurrentRow);
    connect(&filter_, &QAbstractItemModel::modelReset, this, &MainScreen::readCurrentRow);
    connect(&filter_, &QAbstractItemModel::layoutChanged, this, &MainScreen::readCurrentRow);
    connect(&filter_, &QAbstractItemModel::dataChanged, this,
        [this](const QModelIndex&, const QModelIndex&, const QList<int>& roles) {
            if (roles.isEmpty() || roles.contains(TrackListModel::IsCurrentRole))
                readCurrentRow();
        });
    readCurrentRow();
    connect(&core.connectionStatus(), &ConnectionStatus::changed, this, &MainScreen::offlineChanged);
    connect(&core.connectionStatus(), &ConnectionStatus::checkingChanged, this, &MainScreen::checkingConnectionChanged);
    connect(&core.caching(), &Caching::spaceWarningChanged, this, &MainScreen::spaceWarningChanged);
    connect(&core.preload(), &Preload::progressChanged, this, &MainScreen::preloadFractionsChanged);
    connect(&core.playback(), &Playback::PlaybackController::trackChanged, this, [this]() {
        const int current = core_.activePlaylist().currentRow();
        const QModelIndex source = core_.activeTracks().index(current);
        emit playingRowChanged(source.isValid() ? filter_.mapFromSource(source).row() : -1);
    });
    const auto refresh = [this]() { refreshNeighbors(); };
    connect(&core.playback(), &Playback::PlaybackController::trackChanged, this, refresh);
    connect(&core.playback(), &Playback::PlaybackController::queueChanged, this, refresh);
    connect(&core.playback(), &Playback::PlaybackController::playOrderChanged, this, refresh);
    connect(&core.nowPlaying(), &NowPlaying::playModesChanged, this, refresh);
    connect(&core.coverArtCache(), &Covers::CoverArtCache::pixmapReady, this, refresh);
    // Downloads turned on or off, a source coming up, another playlist playing.
    connect(&core.downloads(), &Downloads::changed, this, &MainScreen::readDownload);
    connect(&core.activePlaylist(), &ActivePlaylist::contextChanged, this, &MainScreen::readDownload);
    connect(&core.sources(), &Sources::sourceChanged, this, &MainScreen::readDownload);
    readDownload();
    connect(&core.nowPlaying(), &NowPlaying::trackChanged, this, &MainScreen::playingArtistsChanged);
    connect(&core.sources(), &Sources::sourceChanged, this, &MainScreen::playingArtistsChanged);
}

QVariantList MainScreen::playingArtists() const
{
    const NowPlaying& now = core_.nowPlaying();
    return now.hasTrack() ? artistRows(core_.trackActions().artists(now.sourceId(), now.track())) : QVariantList();
}

void MainScreen::downloadPlaylist()
{
    const PlaylistContext& context = core_.activePlaylist().context();
    if (canDownload_)
        core_.downloads().downloadPlaylist(context.sourceId, context.playlist);
}

void MainScreen::readDownload()
{
    const PlaylistContext& context = core_.activePlaylist().context();
    const bool can = !context.isHistory && !context.isRadio()
        && core_.trackActions().canDownloadPlaylist(context.sourceId, context.playlist);
    const Downloads::Job* job
        = (context.isHistory || !playlistHasSource(context.playlist))
        ? nullptr : core_.downloads().playlistJob(context.sourceId, context.playlist.id);
    const bool downloading = job != nullptr;
    const double progress = job != nullptr ? job->progress() : -1;
    if (can != canDownload_) {
        canDownload_ = can;
        emit canDownloadPlaylistChanged();
    }
    if (downloading != downloading_) {
        downloading_ = downloading;
        emit playlistDownloadingChanged();
    }
    if (progress != downloadProgress_) {
        downloadProgress_ = progress;
        emit playlistDownloadProgressChanged();
    }
}

bool MainScreen::offline() const { return core_.connectionStatus().visible(); }

QString MainScreen::connectionText() const { return core_.connectionStatus().text(); }

bool MainScreen::noNetwork() const { return core_.connectionStatus().state() == ConnectionStatus::NoNetwork; }

bool MainScreen::checkingConnection() const { return core_.connectionStatus().checking(); }

void MainScreen::checkConnection()
{
    ConnectionStatus& status = core_.connectionStatus();
    status.checkNow();
    core_.messages().info(status.text(), status.details());
}

void MainScreen::setViewShown(bool shown)
{
    core_.connectionStatus().setViewShown(shown);
    // With nothing loaded no track change brings the list to the saved track.
    if (shown && !core_.playback().hasCurrentTrack()) {
        const QModelIndex source = core_.activeTracks().index(core_.activePlaylist().savedRow());
        if (source.isValid())
            emit playingRowChanged(filter_.mapFromSource(source).row());
    }
}

QString MainScreen::spaceWarning() const { return core_.caching().spaceWarning(); }

QVariantList MainScreen::preloadFractions() const
{
    QVariantList fractions;
    for (const Preload::Slot& slot : core_.preload().tracks())
        fractions.append(slot.fraction);
    return fractions;
}

MainScreen::Neighbor MainScreen::neighbor(int delta) const
{
    Playback::PlaybackController& playback = core_.playback();
    const int index = playback.neighborIndex(delta);
    if (index < 0 || index >= playback.queue().size())
        return { };
    const Track& track = playback.queue().at(index).track;
    const QString cover = coverFileUrl(core_.coverArtCache(),
        track.coverUrl.value_or(track.album ? track.album->coverUrl.value_or(QString()) : QString()));
    return { true, cover, NowPlaying::backgroundSeed(track) };
}

bool MainScreen::radioGoesOn() const { return core_.playback().isRadio() && core_.playback().hasCurrentTrack(); }

void MainScreen::refreshNeighbors()
{
    const auto update = [](Neighbor& current, const Neighbor& fresh, auto&& exists, auto&& cover, auto&& seed) {
        const Neighbor before = std::exchange(current, fresh);
        if (before.exists != fresh.exists)
            exists();
        if (before.coverUrl != fresh.coverUrl)
            cover();
        if (before.seed != fresh.seed)
            seed();
    };
    update(next_, neighbor(1), [this]() { emit canGoNextChanged(); }, [this]() { emit nextCoverUrlChanged(); },
        [this]() { emit nextSeedChanged(); });
    update(previous_, neighbor(-1), [this]() { emit canGoPreviousChanged(); }, [this]() { emit previousCoverUrlChanged(); },
        [this]() { emit previousSeedChanged(); });
    // A station's going on doesn't change with the rows.
    emit canGoNextChanged();
}

void MainScreen::setFilter(const QString& text) { filter_.setNeedle(text); }

void MainScreen::readCurrentRow()
{
    const ActivePlaylist& playlist = core_.activePlaylist();
    const int playing = playlist.currentRow();
    const QModelIndex source = core_.activeTracks().index(playing >= 0 ? playing : playlist.savedRow());
    const int row = source.isValid() ? filter_.mapFromSource(source).row() : -1;
    if (row != currentRow_) {
        currentRow_ = row;
        emit currentRowChanged();
    }
}

void MainScreen::moveEntry(quint64 uid, quint64 beforeUid)
{
    if (!core_.activePlaylist().moveInQueue(uid, beforeUid))
        emit moveRefused(uid);
}

void MainScreen::playRow(int row)
{
    const int source = filter_.sourceRow(row);
    if (source >= 0)
        core_.activePlaylist().playRow(source);
}

} // namespace ViewModel
