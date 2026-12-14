#include "Sources.h"

#include "SavedItems.h"

#include "PlaylistContext.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLoggingCategory>
#include <QSaveFile>
#include <QUrl>

#include <algorithm>

#include "AuthStates.h"
#include "CoverArtCache.h"
#include "Messages.h"
#include "PlaylistEditing.h"
#include "RpcClient.h"
#include "RpcMethods.h"
#include "Settings.h"
#include "SourceManager.h"
#include "SourceSession.h"

namespace ViewModel {

namespace {
Q_LOGGING_CATEGORY(lcSources, "cloudmus.viewmodel.sources")
}

Sources::Sources(Rpc::SourceManager& sourceManager, App::SourceSession& sourceSession, Rpc::AuthStates& authStates,
    App::PlaylistEditing& playlistEditing, Covers::CoverArtCache& coverArtCache, Config::Settings& settings,
    Messages& messages, QObject* parent)
    : QObject(parent)
    , sourceManager_(sourceManager)
    , authStates_(authStates)
    , playlistEditing_(playlistEditing)
    , coverArtCache_(coverArtCache)
    , settings_(settings)
    , messages_(messages)
{
    model_.ensureSearchItem();
    model_.ensureHistoryItem();
    const QStringList collapsed = settings_.sidebarCollapsed();
    collapsed_ = QSet<QString>(collapsed.cbegin(), collapsed.cend());

    // Every backend gets its header row as soon as its process is spawned,
    // not once it has listed its playlists — a backend that's slow to
    // start or still signing in must stay visible, shown as loading.
    connect(&sourceManager_, &Rpc::SourceManager::sourceStarting, this, [this](const Rpc::BackendManifest& manifest) {
        model_.setSourceIconPath(manifest.id, manifest.iconPath);
        logoPaths_.insert(manifest.id, manifest.logoPath);
        model_.setFavorites(manifest.id, settings_.favorites(manifest.id));
        // What it listed last, until it lists anew: which may be never, with
        // no network.
        const QList<Playlist> saved = savedList(manifest.id);
        for (const Playlist& playlist : saved)
            coverArtCache_.assignSource(manifest.id, playlist.coverUrl.value_or(QString()));
        if (savedItems_)
            model_.setSaved(manifest.id, savedItems_->artists(manifest.id), savedItems_->albums(manifest.id));
        model_.setSource(manifest.id, sourceManager_.displayName(manifest), saved);
        playlistEditing_.setPlaylists(manifest.id, saved);
        model_.setSourceLoading(manifest.id, sourceManager_.displayName(manifest), true);
        showAuthState(manifest.id);
        emit sourceChanged(manifest.id);
    });
    connect(&sourceManager_, &Rpc::SourceManager::sourceStopped, this, [this](const QString& sourceId) {
        authStates_.remove(sourceId);
        removeSource(sourceId);
    });
    connect(&sourceManager_, &Rpc::SourceManager::sourceUnavailable, this,
        [this](const QString& manifestId, const QString& name) {
            removeSource(manifestId);
            messages_.error(tr("%1 is unavailable").arg(name));
        });
    // Listed as soon as it's up, again once signed in or reconfigured.
    connect(&sourceSession, &App::SourceSession::sourceReady, this,
        [this](Rpc::RpcClient* client) { load(client).detach(); });
    connect(
        &sourceSession, &App::SourceSession::signedIn, this, [this](Rpc::RpcClient* client) { load(client).detach(); });
    // Behind the scenes: while a playlist is being saved, the host's media
    // library changes every few seconds and the source is listed again each
    // time; the views mustn't be stirred unless something changed.
    connect(&sourceManager_, &Rpc::SourceManager::settingsChanged, this, [this](const QString& sourceId) {
        if (Rpc::RpcClient* client = sourceManager_.client(sourceId))
            load(client, true).detach();
    });
    connect(&authStates_, &Rpc::AuthStates::changed, this, &Sources::showAuthState);
    // auth.logout (from the source's Settings page) leaves the playlists
    // listed until something reloads them; they're no longer the user's to see.
    connect(&authStates_, &Rpc::AuthStates::signedOut, this, [this](const QString& sourceId) {
        if (Rpc::RpcClient* client = sourceManager_.client(sourceId)) {
            model_.setSource(sourceId, client->sourceName(), { });
            playlistEditing_.setPlaylists(sourceId, { });
            QFile::remove(listFile(sourceId));
            showAuthState(sourceId);
            emit sourceChanged(sourceId);
        }
    });
    connect(&playlistEditing_, &App::PlaylistEditing::playlistEdited, this,
        [this](const QString& sourceId, const Track&, const QString& playlistId, bool, int trackCount) {
            model_.setPlaylistTrackCount(sourceId, playlistId, trackCount);
        });
}

void Sources::setSavedItems(Library::SavedItems& items)
{
    savedItems_ = &items;
    connect(this, &Sources::playlistsLoaded, &items, [&items, this](const QString& sourceId) {
        if (!authStates_.state(sourceId).hasProblem)
            items.refresh(sourceId);
    });
    connect(&items, &Library::SavedItems::changed, this, [this, &items](const QString& sourceId) {
        model_.setSaved(sourceId, items.artists(sourceId), items.albums(sourceId));
        emit sourceChanged(sourceId);
    });
}

void Sources::refresh(const QString& sourceId)
{
    if (Rpc::RpcClient* client = sourceManager_.client(sourceId))
        load(client).detach();
}

namespace {
bool samePlaylists(const QList<Playlist>& a, const QList<Playlist>& b)
{
    return std::equal(a.cbegin(), a.cend(), b.cbegin(), b.cend(),
        [](const Playlist& x, const Playlist& y) { return x.toJson() == y.toJson(); });
}
} // namespace

Rpc::Task<void> Sources::load(Rpc::RpcClient* client, bool quiet)
{
    const QString sourceId = client->sourceId();
    if (!quiet) {
        model_.setSourceLoading(sourceId, client->sourceName(), true);
        emit sourceChanged(sourceId);
    }
    const QJsonObject browse = client->capabilities().value(QStringLiteral("browse")).toObject();
    const bool shouldFetch = browse.value(QStringLiteral("playlists")).toBool()
        || browse.value(QStringLiteral("likedTracks")).toBool() || browse.value(QStringLiteral("radio")).toBool();
    QList<Playlist> playlists;
    // Why the fetch failed, for the user. Left empty for the auth range
    // (1000–1099, docs/protocol.md §9): a not-yet-signed-in source rejects
    // this routinely at startup, and its sign-in prompt already says so.
    QString fetchError;
    bool failed = false;
    bool offline = false;
    bool notSignedIn = false;
    if (shouldFetch) {
        try {
            ListPlaylistsResult result = co_await Rpc::catalogListPlaylists(*client);
            playlists = result.playlists;
        } catch (const Rpc::RpcCallException& e) {
            const int code = e.error().code;
            notSignedIn = code >= 1000 && code <= 1099;
            failed = !notSignedIn;
            offline = e.isOffline();
            if (!notSignedIn)
                fetchError = code == -1 ? tr("timed out loading playlists") : QString::fromUtf8(e.what());
            qCWarning(lcSources) << "catalog.listPlaylists failed for" << sourceId << ":" << e.what();
        } catch (const std::exception& e) {
            // std::exception, not Rpc::RpcCallException — critically also
            // catches Rpc::ProtocolParseError (a well-formed response whose
            // *content* violates the protocol schema, e.g. a field of the
            // wrong JSON type). That distinction is exactly what caused a
            // real bug: a backend returning Playlist.trackCount as a JSON
            // string for some entries threw ProtocolParseError, which this
            // catch didn't match, so the exception propagated straight out
            // of this .detach()'d coroutine (silently discarded — see
            // Coro.h's promise_type::unhandled_exception) and skipped the
            // model_.setSource() call below entirely — the source never
            // appeared as a sidebar row at all, not just missing its
            // playlists.
            //
            // Reported to the user below, like an RpcCallException — a
            // silently empty source looks the same as one with no playlists.
            fetchError = QString::fromUtf8(e.what());
            failed = true;
            qCWarning(lcSources) << "catalog.listPlaylists failed for" << sourceId << ":" << e.what();
        }
    }
    // Listed again as it was: nothing to redo or tell.
    if (quiet && !failed && !notSignedIn && !failing_.contains(sourceId)
        && samePlaylists(playlists, model_.playlistsFor(sourceId)))
        co_return;
    // Once a failure: what's retried with no network shouldn't say so each time.
    const bool newFailure = failed && !failing_.contains(sourceId);
    if (failed) {
        failing_.insert(sourceId);
        // What it has is still what there is. Signed out, it isn't the user's.
        playlists = model_.playlistsFor(sourceId);
    } else {
        failing_.remove(sourceId);
        if (notSignedIn)
            QFile::remove(listFile(sourceId));
        else if (shouldFetch)
            saveList(sourceId, playlists);
    }
    for (const Playlist& playlist : playlists)
        coverArtCache_.assignSource(sourceId, playlist.coverUrl.value_or(QString()));
    model_.setSource(sourceId, client->sourceName(), playlists);
    playlistEditing_.setPlaylists(sourceId, playlists);
    // setSource() just recreated this source's header row from scratch,
    // dropping any warning/loading/error icon it had — reapply from the
    // cached state. Needed because this coroutine and the sign-in kicked
    // off alongside it in App::SourceSession race: an auth/prompt can
    // arrive and set the icon before this RPC round-trip finishes, in which
    // case this call would otherwise silently wipe it back off.
    showAuthState(sourceId);
    model_.setSourceLoading(sourceId, client->sourceName(), false);
    model_.setSourceFetchError(sourceId, client->sourceName(), !fetchError.isEmpty() && !offline);
    if (newFailure) {
        messages_.failure(client->sourceName(), fetchError, offline, /*quietOffline=*/true);
    }
    emit sourceChanged(sourceId);
    if (failed)
        emit listingFailedWith(sourceId, offline);
    else if (shouldFetch && !notSignedIn)
        emit listingSucceeded(sourceId);
    emit playlistsLoaded(sourceId, playlists);
}

QList<Playlist> Sources::favoritePlaylists(const QString& sourceId) const
{
    const QList<Playlist> all = playlists(sourceId);
    QList<Playlist> favorites;
    for (const QString& id : model_.favoritesFor(sourceId)) {
        const auto it = std::find_if(all.cbegin(), all.cend(), [&](const Playlist& p) { return p.id == id; });
        if (it != all.cend())
            favorites.append(*it);
    }
    return favorites;
}

QList<Playlist> Sources::otherPlaylists(const QString& sourceId) const
{
    const QList<Playlist> all = playlists(sourceId);
    QList<Playlist> others;
    for (const Playlist& playlist : all) {
        const bool inside = playlist.parentId
            && std::any_of(all.cbegin(), all.cend(), [&](const Playlist& p) { return p.id == *playlist.parentId; });
        if (!inside && !isFavorite(sourceId, playlist.id))
            others.append(playlist);
    }
    return others;
}

bool Sources::toggleFavorite(const QString& sourceId, const QString& playlistId)
{
    const QList<Playlist> all = playlists(sourceId);
    const auto it = std::find_if(all.cbegin(), all.cend(), [&](const Playlist& p) { return p.id == playlistId; });
    if (it == all.cend() || !playlistIsListed(*it))
        return false;
    QStringList favorites = model_.favoritesFor(sourceId);
    const bool removed = favorites.removeOne(playlistId);
    if (!removed)
        favorites.append(playlistId);
    settings_.setFavorites(sourceId, favorites);
    model_.setFavorites(sourceId, favorites);
    emit sourceChanged(sourceId);
    if (!removed)
        return false;
    return it->kind != QStringLiteral("playlist");
}

void Sources::setCollapsed(const QString& nodeKey, bool collapsed)
{
    if (nodeKey.isEmpty() || collapsed_.contains(nodeKey) == collapsed)
        return;
    if (collapsed)
        collapsed_.insert(nodeKey);
    else
        collapsed_.remove(nodeKey);
    settings_.setSidebarCollapsed(QStringList(collapsed_.cbegin(), collapsed_.cend()));
}

void Sources::removeSource(const QString& sourceId)
{
    model_.removeSource(sourceId);
    logoPaths_.remove(sourceId);
    playlistEditing_.setPlaylists(sourceId, { });
    emit sourceRemoved(sourceId);
}

QString Sources::listFile(const QString& sourceId) const
{
    return QFileInfo(settings_.filePath()).absolutePath() + QStringLiteral("/playlists/")
        + QString::fromLatin1(QUrl::toPercentEncoding(sourceId)) + QStringLiteral(".json");
}

QList<Playlist> Sources::savedList(const QString& sourceId) const
{
    QFile file(listFile(sourceId));
    if (!file.open(QIODevice::ReadOnly))
        return { };
    QList<Playlist> playlists;
    const QJsonArray rows = QJsonDocument::fromJson(file.readAll()).array();
    for (const QJsonValue& row : rows) {
        try {
            playlists.append(Playlist::fromJson(row.toObject()));
        } catch (const Rpc::ProtocolParseError&) {
            continue; // from a version that saved it differently
        }
    }
    return playlists;
}

void Sources::saveList(const QString& sourceId, const QList<Playlist>& playlists) const
{
    QJsonArray rows;
    for (const Playlist& playlist : playlists)
        rows.append(playlist.toJson());
    const QString path = listFile(sourceId);
    QDir().mkpath(QFileInfo(path).absolutePath());
    QSaveFile file(path);
    if (file.open(QIODevice::WriteOnly)) {
        file.write(QJsonDocument(rows).toJson(QJsonDocument::Compact));
        file.commit();
    }
}

void Sources::retranslate()
{
    model_.retranslate();
    for (const Rpc::BackendManifest& manifest : sourceManager_.manifests())
        model_.renameSource(manifest.id, sourceManager_.displayName(manifest));
}

void Sources::showAuthState(const QString& sourceId)
{
    const Rpc::RpcClient* client = sourceManager_.client(sourceId);
    // A source that isn't running (yet) has its name from its manifest.
    const QString known = model_.sourceName(sourceId);
    const QString sourceName = client != nullptr ? client->sourceName() : known.isEmpty() ? sourceId : known;
    model_.setSourceAuthProblem(sourceId, sourceName, authStates_.state(sourceId).hasProblem);
}

} // namespace ViewModel
