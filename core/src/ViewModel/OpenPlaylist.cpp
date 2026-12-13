#include "OpenPlaylist.h"

#include <QLoggingCategory>
#include <QPointer>

#include "ActivePlaylist.h"
#include "CoverArtCache.h"
#include "Messages.h"
#include "PlaybackHistory.h"
#include "PlaylistEditing.h"
#include "RpcClient.h"
#include "TrackFetch.h"

namespace ViewModel {

namespace {
Q_LOGGING_CATEGORY(lcOpenPlaylist, "cloudmus.viewmodel.openplaylist")
}

OpenPlaylist::OpenPlaylist(Rpc::SourceManager& sourceManager, Library::TrackStates& trackStates,
    Covers::CoverArtCache& coverArtCache, History::PlaybackHistory& history, ActivePlaylist& activePlaylist,
    App::PlaylistEditing& playlistEditing, Messages& messages, const App::PlaylistTrackCache& playlistTracks,
    QObject* parent)
    : QObject(parent)
    , sourceManager_(sourceManager)
    , trackStates_(trackStates)
    , coverArtCache_(coverArtCache)
    , history_(history)
    , activePlaylist_(activePlaylist)
    , messages_(messages)
    , playlistTracks_(playlistTracks)
{
    connect(&history_, &History::PlaybackHistory::changed, this, [this]() {
        // Refresh in place — a track just started playing.
        if (context_.isHistory)
            fillHistory();
    });
    connect(&playlistEditing, &App::PlaylistEditing::playlistEdited, this, &OpenPlaylist::applyEdit);
}

void OpenPlaylist::open(const QString& sourceId, const Playlist& playlist)
{
    setContext(PlaylistContext { sourceId, playlist });
    emit headerChanged();
    load();
}

void OpenPlaylist::openHistory()
{
    setContext(activePlaylist_.historyContext());
    emit headerChanged();
    fillHistory();
}

void OpenPlaylist::refresh()
{
    if (!context_.isValid())
        return;
    if (context_.isHistory) {
        fillHistory();
        return;
    }
    if (context_.isRadio()) {
        playAll();
        return;
    }
    if (!playlistHasSource(context_.playlist) || loading_)
        return;
    fetch(context_, ++revision_).detach();
}

void OpenPlaylist::close()
{
    setContext(PlaylistContext());
    emit headerChanged();
    announceRows();
}

void OpenPlaylist::setContext(const PlaylistContext& context)
{
    ++revision_;
    context_ = context;
    coverArtCache_.assignSource(context.sourceId, context.playlist.coverUrl.value_or(QString()));
    rows_.clear();
    if (loading_) {
        loading_ = false;
        emit loadingChanged(false);
    }
}

void OpenPlaylist::load()
{
    // What it listed last is there at once, with the fresh list to follow.
    if (!playlistHasSource(context_.playlist)) {
        if (activePlaylist_.context().sameAs(context_)) {
            for (const Playback::QueueEntry& entry : activePlaylist_.entries())
                rows_.append(Row { entry.sourceId, entry.track, QDateTime() });
        }
    } else if (!context_.isRadio()) {
        const auto cached
            = App::cachedTracks(playlistTracks_, trackStates_, coverArtCache_, context_.sourceId, context_.playlist);
        if (cached) {
            for (const Playback::QueueEntry& entry : *cached)
                rows_.append(Row { entry.sourceId, entry.track, QDateTime() });
        }
    }
    const quint64 revision = revision_;
    emit rowsChanged();
    if (revision == revision_ && !context_.isRadio() && playlistHasSource(context_.playlist))
        fetch(context_, revision).detach();
}

void OpenPlaylist::fillHistory()
{
    rows_.clear();
    for (const History::HistoryEntry& e : history_.entries())
        rows_.append(Row { e.sourceId, e.track, e.playedAt });
    emit rowsChanged();
}

void OpenPlaylist::playRow(int row)
{
    if (!context_.isValid() || row < 0 || row >= rows_.size())
        return;
    QVector<Playback::QueueEntry> entries;
    entries.reserve(rows_.size());
    for (const Row& r : std::as_const(rows_))
        entries.append(Playback::QueueEntry { r.sourceId, r.track });
    activePlaylist_.activate(context_, entries, row);
}

void OpenPlaylist::playAll()
{
    if (!context_.isValid())
        return;
    if (context_.isRadio())
        activePlaylist_.activate(context_, { }, 0);
    else
        playRow(0);
}

Rpc::Task<void> OpenPlaylist::fetch(PlaylistContext context, quint64 revision)
{
    const QPointer<OpenPlaylist> self(this);
    loading_ = true;
    emit loadingChanged(true);
    if (!self || revision != revision_)
        co_return;
    QList<Row> rows;
    std::optional<Playlist> playlist;
    bool failed = false;
    try {
        App::FetchedTracks fetched = co_await App::fetchTracks(
            sourceManager_, trackStates_, coverArtCache_, context.sourceId, context.playlist, &playlistTracks_);
        playlist = std::move(fetched.playlist);
        const auto& entries = fetched.entries;
        rows.reserve(entries.size());
        for (const Playback::QueueEntry& entry : entries)
            rows.append(Row { entry.sourceId, entry.track, QDateTime() });
    } catch (const std::exception& e) {
        if (!self || revision != revision_)
            co_return;
        qCWarning(lcOpenPlaylist) << "loading tracks failed for" << context.sourceId << ":" << e.what();
        messages_.failure(QString(), e, /*quietOffline=*/true);
        failed = true;
    }
    if (!self)
        co_return;
    // The cached rows may already be playing, even if their page has closed.
    if (playlist && (revision == revision_ || !context_.sameAs(context))) {
        context.playlist = *playlist;
        activePlaylist_.refreshHeader(context);
    }
    // The user may have opened something else while this was loading.
    if (!self || revision != revision_)
        co_return;
    // What's shown from the saved copy stays if the fresh list didn't come.
    if (!failed || rows_.isEmpty())
        rows_ = rows;
    if (playlist)
        context_.playlist = *playlist;
    loading_ = false;
    emit loadingChanged(false);
    if (!self || revision != revision_)
        co_return;
    if (playlist)
        emit headerChanged();
    if (self && revision == revision_)
        emit rowsChanged();
}

void OpenPlaylist::applyEdit(
    const QString& sourceId, const Track& track, const QString& playlistId, bool added, int trackCount)
{
    if (context_.isHistory || !playlistHasSource(context_.playlist) || context_.sourceId != sourceId
        || context_.playlist.id != playlistId)
        return;
    context_.playlist.trackCount = trackCount;
    if (added) {
        rows_.append(Row { sourceId, track, QDateTime() });
    } else {
        for (int i = 0; i < rows_.size(); ++i) {
            if (rows_[i].sourceId == sourceId && rows_[i].track.id == track.id) {
                rows_.removeAt(i);
                break;
            }
        }
    }
    emit rowsChanged();
}

void OpenPlaylist::dropTracks(const QString& sourceId, const QStringList& trackIds)
{
    const qsizetype removed
        = rows_.removeIf([&](const Row& row) { return row.sourceId == sourceId && trackIds.contains(row.track.id); });
    if (removed > 0)
        emit rowsChanged();
}

} // namespace ViewModel
