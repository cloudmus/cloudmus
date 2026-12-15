#include "Search.h"

#include <QPointer>

#include <algorithm>
#include <utility>

#include "ActivePlaylist.h"
#include "AuthStates.h"
#include "CoverArtCache.h"
#include "RpcMethods.h"
#include "Settings.h"
#include "SourceManager.h"
#include "Sources.h"
#include "TrackStates.h"

namespace ViewModel {

namespace {

template <typename Row, typename Item>
void merge(QList<Row>& rows, const QStringList& ids, const QList<SearchResult>& answers,
    QList<Item> SearchResult::* items)
{
    for (qsizetype row = 0;; ++row) {
        bool more = false;
        for (qsizetype source = 0; source < answers.size(); ++source) {
            const auto& list = answers[source].*items;
            if (row < list.size()) {
                rows.append(Row { ids[source], list[row] });
                more = true;
            }
        }
        if (!more)
            return;
    }
}

template <typename Item>
void deduplicate(QList<Item>& items)
{
    QSet<QString> seen;
    items.removeIf([&](const Item& item) {
        if (seen.contains(item.id))
            return true;
        seen.insert(item.id);
        return false;
    });
}

} // namespace

Search::Search(Rpc::SourceManager& manager, Sources& sources, Rpc::AuthStates& auth, Config::Settings& settings,
    Library::TrackStates& trackStates, Covers::CoverArtCache& covers, ActivePlaylist& activePlaylist)
    : manager_(manager)
    , sourceModel_(sources)
    , auth_(auth)
    , settings_(settings)
    , trackStates_(trackStates)
    , covers_(covers)
    , activePlaylist_(activePlaylist)
    , debounce_(400, [this] { start(); })
{
    const QStringList off = settings_.disabledSearchSources();
    switchedOff_ = QSet<QString>(off.cbegin(), off.cend());
    batchTimer_.setSingleShot(true);
    batchTimer_.setInterval(700);
    batchTimer_.setTimerType(Qt::PreciseTimer);
    connect(&batchTimer_, &QTimer::timeout, this, &Search::finishBatch);
    connect(&manager_, &Rpc::SourceManager::sourceReady, this, [this](const Rpc::RpcClient* client) {
        readyClients_.insert(client->sourceId(), client);
        refreshSources();
    });
    const auto unavailable = [this](const QString& id) {
        readyClients_.remove(id);
        refreshSources();
    };
    connect(&manager_, &Rpc::SourceManager::sourceCrashed, this, unavailable);
    connect(&sourceModel_, &Sources::sourceRemoved, this, unavailable);
    connect(&sourceModel_, &Sources::sourceChanged, this, &Search::refreshSources);
    connect(&auth_, &Rpc::AuthStates::changed, this, &Search::refreshSources);
    connect(&auth_, &Rpc::AuthStates::authenticationConfirmedChanged, this, &Search::refreshSources);
    refreshSources();
}

bool Search::searching() const
{
    if (query_.isEmpty() || sources_.isEmpty())
        return false;
    return debounce_.isPending() || batchOpen_ || std::any_of(sources_.cbegin(), sources_.cend(),
        [this](const Source& source) {
            const auto it = requests_.constFind(source.id);
            return source.enabled && it != requests_.cend() && it->pending;
        });
}

bool Search::showSources() const
{
    return std::count_if(sources_.cbegin(), sources_.cend(), [](const Source& source) { return source.enabled; }) > 1;
}

Search::State Search::state() const
{
    if (query_.isEmpty())
        return State::NoQuery;
    if (sources_.isEmpty())
        return State::NoSources;
    if (!artists_.isEmpty() || !albums_.isEmpty() || !tracks_.isEmpty())
        return State::Results;
    if (searching())
        return State::Searching;
    const auto enabled = std::count_if(sources_.cbegin(), sources_.cend(), [](const Source& source) {
        return source.enabled;
    });
    return failures().size() == enabled ? State::Failed : State::Empty;
}

QStringList Search::failures() const
{
    QStringList names;
    for (const Source& source : sources_) {
        const auto it = requests_.constFind(source.id);
        if (source.enabled && it != requests_.cend() && !it->pending && !it->result)
            names.append(source.name);
    }
    return names;
}

QString Search::error() const
{
    return failed() ? tr("Search failed in all selected sources.") : QString();
}

void Search::setQuery(const QString& text)
{
    const QString trimmed = text.trimmed();
    if (query_ == trimmed)
        return;
    query_ = trimmed;
    ++revision_;
    requests_.clear();
    savedResults_.clear();
    deletedTracks_.clear();
    ready_.clear();
    initialIds_.clear();
    batchOpen_ = false;
    refreshing_ = false;
    batchTimer_.stop();
    debounce_.cancel();
    if (query_.isEmpty() || sources_.isEmpty())
        clearRows();
    if (!query_.isEmpty())
        debounce_.trigger();
    notify();
}

void Search::submit()
{
    if (debounce_.isPending())
        debounce_.flush();
    else
        retry();
}

void Search::retry()
{
    if (query_.isEmpty())
        return;
    if (debounce_.isPending()) {
        debounce_.flush();
        return;
    }
    QStringList ids;
    for (const Source& source : sources_) {
        const auto it = requests_.constFind(source.id);
        if (source.enabled && (it == requests_.cend() || (!it->pending && !it->result)))
            ids.append(source.id);
    }
    ask(ids);
}

void Search::refresh()
{
    if (query_.isEmpty() || sources_.isEmpty())
        return;
    if (shownQuery_ == query_) {
        refreshing_ = true;
        for (auto it = requests_.cbegin(); it != requests_.cend(); ++it) {
            if (it->result)
                savedResults_.insert(it.key(), *it->result);
        }
    } else {
        refreshing_ = false;
        savedResults_.clear();
    }
    ++revision_;
    requests_.clear();
    ready_.clear();
    initialIds_.clear();
    batchOpen_ = false;
    batchTimer_.stop();
    debounce_.cancel();
    start();
}

void Search::start()
{
    for (const Source& source : sources_) {
        if (source.enabled)
            initialIds_.append(source.id);
    }
    batchOpen_ = !initialIds_.isEmpty();
    if (!batchOpen_)
        clearRows();
    notify();
    ask(initialIds_);
}

void Search::refreshSources()
{
    QList<Source> available;
    QSet<QString> availableIds;
    const auto& sidebar = sourceModel_.model();
    for (int row = 0; row < sidebar.rowCount(); ++row) {
        const auto index = sidebar.index(row, 0);
        if (index.data(SidebarModel::KindRole).toInt() != int(SidebarModel::Kind::SourceHeader))
            continue;
        const QString id = index.data(SidebarModel::SourceIdRole).toString();
        const auto* client = manager_.client(id);
        if (!client || readyClients_.value(id) != client || !client->available() || !manager_.isEnabled(id))
            continue;
        const auto caps = client->capabilities();
        const auto auth = auth_.state(id);
        if (!caps.value(QStringLiteral("browse")).toObject().value(QStringLiteral("search")).toBool()
            || auth.hasProblem
            || (caps.value(QStringLiteral("auth")).toObject().value(QStringLiteral("required")).toBool()
                && !auth.authenticated))
            continue;
        available.append({ id, client->sourceName(), sourceModel_.iconPath(id), !switchedOff_.contains(id) });
        availableIds.insert(id);
    }
    if (std::none_of(available.cbegin(), available.cend(), [](const Source& source) { return source.enabled; })) {
        for (Source& source : available)
            source.enabled = true;
    }
    if (available == sources_)
        return;

    const QList<Source> previous = std::exchange(sources_, std::move(available));
    for (const Source& source : previous) {
        if (!availableIds.contains(source.id)) {
            requests_.remove(source.id);
            savedResults_.remove(source.id);
        }
        const auto current = std::find_if(sources_.cbegin(), sources_.cend(),
            [&](const Source& candidate) { return candidate.id == source.id && candidate.enabled; });
        if (current == sources_.cend()) {
            removeRows(source.id);
            initialIds_.removeAll(source.id);
            ready_.removeAll(source.id);
        }
    }

    QStringList ids;
    if (!query_.isEmpty() && !debounce_.isPending()) {
        for (const Source& source : sources_) {
            if (!source.enabled)
                continue;
            const bool wasEnabled = std::any_of(previous.cbegin(), previous.cend(),
                [&](const Source& old) { return old.id == source.id && old.enabled; });
            if (wasEnabled)
                continue;
            const auto it = requests_.constFind(source.id);
            if (it == requests_.cend() || (!it->pending && !it->result))
                ids.append(source.id);
            else if (it->result)
                ready_.append(source.id);
        }
    }
    finishBatchIfReady();
    appendReady();
    notify(false, true);
    ask(ids);
}

void Search::setSourceEnabled(const QString& sourceId, bool enabled)
{
    const auto source = std::find_if(sources_.cbegin(), sources_.cend(),
        [&](const Source& item) { return item.id == sourceId; });
    if (source == sources_.cend() || source->enabled == enabled)
        return;
    if (!enabled && std::count_if(sources_.cbegin(), sources_.cend(),
        [](const Source& item) { return item.enabled; }) == 1)
        return;

    // Fallback-enabled chips represent what the user sees now before this edit.
    for (const Source& item : sources_) {
        if (item.enabled)
            switchedOff_.remove(item.id);
    }
    if (enabled)
        switchedOff_.remove(sourceId);
    else
        switchedOff_.insert(sourceId);
    QStringList off(switchedOff_.cbegin(), switchedOff_.cend());
    off.sort();
    settings_.setDisabledSearchSources(off);
    refreshSources();
}

void Search::ask(const QStringList& ids)
{
    if (ids.isEmpty())
        return;
    const QStringList pending = ids;
    for (const QString& id : pending)
        requests_.insert(id, Request { ++nextToken_, true, std::nullopt });
    const QPointer<Search> self(this);
    const quint64 revision = revision_;
    for (const QString& id : pending) {
        if (!self || revision != revision_)
            return;
        const auto it = requests_.constFind(id);
        if (it != requests_.cend())
            fetch(id, query_, revision, it->token).detach();
    }
    if (self && revision == revision_)
        notify();
}

Rpc::Task<void> Search::fetch(QString sourceId, QString query, quint64 revision, quint64 token)
{
    const QPointer<Search> self(this);
    std::optional<SearchResult> result;
    if (auto* client = manager_.client(sourceId)) {
        try {
            result = co_await Rpc::catalogSearch(*client, SearchParams { query });
        } catch (const std::exception&) {
            // Source errors can include the request text. The view gets only the source name.
        }
    }
    const auto current = [&] {
        if (!self || revision != revision_)
            return false;
        const auto it = requests_.constFind(sourceId);
        return it != requests_.cend() && it->token == token;
    };
    if (!current())
        co_return;
    if (result) {
        deduplicateResult(*result);
        const auto deleted = [&](const Track& track) {
            const auto it = deletedTracks_.constFind(sourceId);
            return it != deletedTracks_.cend() && it->contains(track.id);
        };
        result->tracks.removeIf(deleted);
        for (const SavedArtist& artist : result->artists)
            covers_.assignSource(sourceId, artist.coverUrl.value_or(QString()));
        for (const Playlist& album : result->albums) {
            covers_.assignSource(sourceId, album.coverUrl.value_or(QString()));
            covers_.assignSource(sourceId, album.largeCoverUrl.value_or(QString()));
        }
        covers_.assignSource(sourceId, result->tracks);
        trackStates_.observe(sourceId, result->tracks);
        if (!current())
            co_return;
        result->tracks.removeIf(deleted);
    }
    Request& request = requests_[sourceId];
    request.pending = false;
    request.result = std::move(result);
    if (request.result)
        savedResults_.remove(sourceId);
    const auto enabled = std::any_of(sources_.cbegin(), sources_.cend(),
        [&](const Source& source) { return source.id == sourceId && source.enabled; });
    if (enabled && request.result)
        ready_.append(sourceId);
    if (batchOpen_ && initialIds_.contains(sourceId) && !batchTimer_.isActive())
        batchTimer_.start();
    finishBatchIfReady();
    appendReady();
    notify();
}

void Search::finishBatchIfReady()
{
    if (batchOpen_ && std::none_of(initialIds_.cbegin(), initialIds_.cend(), [this](const QString& id) {
        const auto it = requests_.constFind(id);
        return it != requests_.cend() && it->pending;
    }))
        finishBatch();
}

void Search::finishBatch()
{
    batchOpen_ = false;
    batchTimer_.stop();
    const bool refreshing = std::exchange(refreshing_, false);
    const QString preferred = activePlaylist_.context().sourceId;
    const auto preferredIndex = initialIds_.indexOf(preferred);
    if (preferredIndex > 0)
        initialIds_.move(preferredIndex, 0);
    QStringList ids;
    QList<SearchResult> answers;
    bool anyAnswered = false;
    for (const QString& id : std::as_const(initialIds_)) {
        if (ready_.removeAll(id)) {
            ids.append(id);
            answers.append(*requests_.constFind(id)->result);
            anyAnswered = true;
        } else if (refreshing) {
            const auto saved = savedResults_.constFind(id);
            if (saved != savedResults_.cend()) {
                ids.append(id);
                answers.append(*saved);
            }
        }
    }
    initialIds_.clear();
    if (refreshing && !anyAnswered) {
        notify();
        appendReady();
        return;
    }
    clearRows();
    shownQuery_ = query_;
    mergeResults(ids, answers, artists_, albums_, tracks_);
    notify(!artists_.isEmpty() || !albums_.isEmpty() || !tracks_.isEmpty());
    appendReady();
}

void Search::deduplicateResult(SearchResult& result)
{
    deduplicate(result.artists);
    deduplicate(result.albums);
    deduplicate(result.tracks);
}

void Search::mergeResults(const QStringList& ids, const QList<SearchResult>& answers,
    QList<ArtistRow>& artists, QList<AlbumRow>& albums, QList<TrackRow>& tracks)
{
    merge(artists, ids, answers, &SearchResult::artists);
    merge(albums, ids, answers, &SearchResult::albums);
    merge(tracks, ids, answers, &SearchResult::tracks);
    // Songs of every source first, then the videos.
    std::stable_partition(tracks.begin(), tracks.end(), [](const TrackRow& row) { return !row.track.video.value_or(false); });
}

void Search::appendReady()
{
    if (batchOpen_ || ready_.isEmpty())
        return;
    if (shownQuery_ != query_) {
        clearRows();
        shownQuery_ = query_;
    }
    bool changed = false;
    for (const QString& id : std::as_const(ready_)) {
        removeRows(id);
        const SearchResult& result = *requests_.constFind(id)->result;
        changed |= !result.artists.isEmpty() || !result.albums.isEmpty() || !result.tracks.isEmpty();
        for (const auto& artist : result.artists)
            artists_.append({ id, artist });
        for (const auto& album : result.albums)
            albums_.append({ id, album });
        for (const auto& track : result.tracks)
            tracks_.append({ id, track });
    }
    ready_.clear();
    notify(changed);
}

void Search::removeRows(const QString& sourceId)
{
    const auto matches = [&](const auto& row) { return row.sourceId == sourceId; };
    const auto artists = artists_.removeIf(matches);
    const auto albums = albums_.removeIf(matches);
    const auto tracks = tracks_.removeIf(matches);
    if (artists || albums || tracks)
        notify(true);
}

void Search::clearRows()
{
    if (!artists_.isEmpty() || !albums_.isEmpty() || !tracks_.isEmpty())
        notify(true);
    artists_.clear();
    albums_.clear();
    tracks_.clear();
    shownQuery_.clear();
}

void Search::notify(bool results, bool sources)
{
    resultsDirty_ |= results;
    sourcesDirty_ |= sources;
    if (std::exchange(notificationPending_, true))
        return;
    // Publish after the whole transition. A slot can start a new transition
    // without interrupting a merge or a batch of requests.
    QMetaObject::invokeMethod(this, [this] {
        notificationPending_ = false;
        const bool results = std::exchange(resultsDirty_, false);
        const bool sources = std::exchange(sourcesDirty_, false);
        const QPointer<Search> self(this);
        if (results)
            emit resultsChanged();
        if (self && sources)
            emit sourcesChanged();
        if (self)
            emit stateChanged();
    }, Qt::QueuedConnection);
}

void Search::playTrack(int row)
{
    if (row < 0 || row >= tracks_.size())
        return;
    const QString sourceId = tracks_[row].sourceId;
    QVector<Playback::QueueEntry> queue;
    int start = 0;
    for (qsizetype i = 0; i < tracks_.size(); ++i) {
        if (tracks_[i].sourceId != sourceId)
            continue;
        if (i == row)
            start = int(queue.size());
        queue.append({ sourceId, tracks_[i].track });
    }
    Playlist playlist {};
    playlist.id = QStringLiteral("search:") + shownQuery_;
    playlist.title = tr("Search: %1").arg(shownQuery_);
    playlist.kind = QStringLiteral("search");
    playlist.trackCount = int(queue.size());
    activePlaylist_.activate({ sourceId, playlist }, queue, start);
}

void Search::dropTracks(const QString& sourceId, const QStringList& trackIds)
{
    if (!query_.isEmpty())
        deletedTracks_[sourceId].unite(QSet<QString>(trackIds.cbegin(), trackIds.cend()));
    const auto it = requests_.find(sourceId);
    if (it != requests_.end() && it->result)
        it->result->tracks.removeIf([&](const Track& track) { return trackIds.contains(track.id); });
    if (const auto saved = savedResults_.find(sourceId); saved != savedResults_.end())
        saved->tracks.removeIf([&](const Track& track) { return trackIds.contains(track.id); });
    if (tracks_.removeIf([&](const TrackRow& row) {
        return row.sourceId == sourceId && trackIds.contains(row.track.id);
    }))
        notify(true);
}

} // namespace ViewModel
