#include "SavedItems.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QPointer>
#include <QSaveFile>

#include <algorithm>
#include <exception>

#include "CoverArtCache.h"
#include "Messages.h"
#include "RpcClient.h"
#include "RpcMethods.h"
#include "SourceManager.h"

namespace Library {

namespace {
const auto kMethod = QStringLiteral("catalog.setSaved");

template <typename T>
void apply(QList<T>& rows, const T& item, bool saved)
{
    rows.removeIf([&](const T& row) { return row.id == item.id; });
    if (saved)
        rows.prepend(item);
}

template <typename T>
QJsonArray encode(const QList<T>& rows)
{
    QJsonArray array;
    for (const auto& row : rows)
        array.append(row.toJson());
    return array;
}

template <typename T>
QList<T> decode(const QJsonValue& value)
{
    QList<T> rows;
    for (const auto& row : value.toArray()) {
        // One that can't be read mustn't take the user's others with it.
        try {
            rows.append(T::fromJson(row.toObject()));
        } catch (const std::exception&) {
        }
    }
    return rows;
}

QString itemId(const auto& item)
{
    return std::visit([](const auto& value) { return value.id; }, item);
}

template <typename T>
void applyItem(QList<T>& rows, const auto& item, bool saved)
{
    if (const auto* value = std::get_if<T>(&item))
        apply(rows, *value, saved);
}

template <typename T>
QList<T> visible(QList<T> rows, const auto& state, const App::Outbox& outbox, const QString& sourceId)
{
    for (const auto& entry : outbox.items()) {
        if (entry.sourceId == sourceId && entry.method == kMethod && state.queued.contains(entry.key))
            applyItem(rows, state.queued.value(entry.key), entry.params.value(QStringLiteral("saved")).toBool());
    }
    auto pending = state.pending.values();
    std::sort(pending.begin(), pending.end(), [](const auto& a, const auto& b) { return a.version < b.version; });
    for (const auto& change : pending)
        applyItem(rows, change.item, change.saved);
    return rows;
}
}

SavedItems::SavedItems(Rpc::SourceManager& sources, Covers::CoverArtCache& covers, App::Outbox& outbox,
    ViewModel::Messages& messages, QString filePath, QObject* parent)
    : QObject(parent)
    , sources_(sources)
    , covers_(covers)
    , outbox_(outbox)
    , messages_(messages)
    , filePath_(std::move(filePath))
{
    load();
    connect(
        &outbox_, &App::Outbox::delivered, this, [this](const App::Outbox::Item& item) { settle(item, true, { }); });
    connect(&outbox_, &App::Outbox::dropped, this,
        [this](const App::Outbox::Item& item, const QString& error) { settle(item, false, error); });
}

QString SavedItems::key(Kind kind, const QString& id)
{
    return (kind == Kind::Artist ? QStringLiteral("saved:artist:") : QStringLiteral("saved:album:")) + id;
}

SavedItems::Kind SavedItems::kindOf(const Item& item)
{
    return std::holds_alternative<SavedArtist>(item) ? Kind::Artist : Kind::Album;
}

QList<SavedArtist> SavedItems::artists(const QString& sourceId) const
{
    const auto source = state_.constFind(sourceId);
    if (source == state_.cend())
        return { };
    return source->remoteArtists ? visible(source->artists, *source, outbox_, sourceId) : source->localArtists;
}

QList<Playlist> SavedItems::albums(const QString& sourceId) const
{
    const auto source = state_.constFind(sourceId);
    if (source == state_.cend())
        return { };
    return source->remoteAlbums ? visible(source->albums, *source, outbox_, sourceId) : source->localAlbums;
}

bool SavedItems::isSaved(const QString& sourceId, Kind kind, const QString& id) const
{
    // Not std::ranges: the AppImage's libstdc++ doesn't take Qt's lists there.
    const auto contains = [&id](const auto& rows) {
        return std::any_of(rows.cbegin(), rows.cend(), [&id](const auto& row) { return row.id == id; });
    };
    return kind == Kind::Artist ? contains(artists(sourceId)) : contains(albums(sourceId));
}

bool SavedItems::canSave(const QString& sourceId, Kind kind) const
{
    const auto* client = sources_.client(sourceId);
    const auto browse = client ? client->capabilities().value(QStringLiteral("browse")).toObject() : QJsonObject();
    return browse.value(kind == Kind::Artist ? QStringLiteral("artists") : QStringLiteral("albums")).toBool();
}

bool SavedItems::remote(const QString& sourceId, Kind kind) const
{
    const auto* client = sources_.client(sourceId);
    const auto browse = client ? client->capabilities().value(QStringLiteral("browse")).toObject() : QJsonObject();
    return browse.value(kind == Kind::Artist ? QStringLiteral("savedArtists") : QStringLiteral("savedAlbums")).toBool();
}

void SavedItems::setSaved(const QString& sourceId, const SavedArtist& artist, bool saved)
{
    set(sourceId, artist, saved);
}

void SavedItems::setSaved(const QString& sourceId, const Playlist& album, bool saved)
{
    if (album.kind == QStringLiteral("album"))
        set(sourceId, album, saved);
}

void SavedItems::set(QString sourceId, Item item, bool saved)
{
    const Kind kind = kindOf(item);
    const QString id = itemId(item);
    if (id.isEmpty() || !canSave(sourceId, kind))
        return;
    auto& state = state_[sourceId];
    const bool server = remote(sourceId, kind);
    (kind == Kind::Artist ? state.remoteArtists : state.remoteAlbums) = server;
    if (isSaved(sourceId, kind, id) == saved)
        return;
    assignCover(sourceId, item);
    const quint64 version = ++state.version;
    if (!server) {
        applyItem(state.localArtists, item, saved);
        applyItem(state.localAlbums, item, saved);
        save();
        emit changed(sourceId);
        return;
    }

    const auto itemKey = key(kind, id);
    sequences_.removeIf([](decltype(sequences_)::iterator entry) { return entry.value().expired(); });
    auto& slot = sequences_[{ sourceId, itemKey }];
    auto sequence = slot.lock();
    if (!sequence) {
        sequence = std::make_shared<Rpc::Sequence>();
        slot = sequence;
    }
    const Change change { std::move(item), saved, version };
    state.pending.insert(itemKey, change);
    // Take the turn before notifying a view that may immediately toggle it again.
    send(sourceId, change, state.session, std::move(sequence)).detach();
    emit changed(sourceId);
}

Rpc::Task<void> SavedItems::send(
    QString sourceId, Change change, quint64 session, std::shared_ptr<Rpc::Sequence> sequence)
{
    const QPointer<SavedItems> self(this);
    const auto turn = co_await sequence->turn();
    if (!self || state_.value(sourceId).session != session)
        co_return;

    const Kind kind = kindOf(change.item);
    const QString id = itemId(change.item);
    const auto itemKey = key(kind, id);
    const SetSavedParams params { kind == Kind::Artist ? QStringLiteral("artist") : QStringLiteral("album"), id,
        change.saved };
    bool queue = outbox_.holds(sourceId);
    bool accepted = false;
    QString error;
    QString sourceName;
    if (!queue) {
        // It may have stopped while this waited its turn.
        auto* client = sources_.client(sourceId);
        sourceName = client != nullptr ? client->sourceName() : QString();
        try {
            if (client != nullptr && client->available()) {
                co_await Rpc::catalogSetSaved(*client, params);
                accepted = true;
            } else {
                queue = true;
            }
        } catch (const Rpc::RpcCallException& e) {
            queue = e.isOffline();
            error = QString::fromUtf8(e.what());
        } catch (const std::exception& e) {
            error = QString::fromUtf8(e.what());
        }
    }
    if (!self || state_.value(sourceId).session != session)
        co_return;

    auto& state = state_[sourceId];
    ++state.version;
    const auto pending = state.pending.find(itemKey);
    if (pending != state.pending.end() && pending->version == change.version)
        state.pending.erase(pending);
    if (queue) {
        state.queued.insert(itemKey, change.item);
        save();
        outbox_.enqueue(sourceId, kMethod, params.toJson(), itemKey);
    } else if (accepted) {
        applyItem(state.artists, change.item, change.saved);
        applyItem(state.albums, change.item, change.saved);
        save();
    } else {
        messages_.failure(sourceName, error, false);
    }
    emit changed(sourceId);
}

void SavedItems::refresh(const QString& sourceId)
{
    const bool artist = remote(sourceId, Kind::Artist);
    const bool album = remote(sourceId, Kind::Album);
    auto& state = state_[sourceId];
    const bool capabilitiesChanged = state.remoteArtists != artist || state.remoteAlbums != album;
    state.remoteArtists = artist;
    state.remoteAlbums = album;
    const quint64 version = ++state.version;
    if (artist || album)
        fetch(sourceId, artist, album, version).detach();
    if (capabilitiesChanged) {
        save();
        emit changed(sourceId);
    }
}

Rpc::Task<void> SavedItems::fetch(QString sourceId, bool artists, bool albums, quint64 version)
{
    const QPointer<SavedItems> self(this);
    auto* client = sources_.client(sourceId);
    if (!client || !client->available())
        co_return;
    ListSavedResult listed;
    try {
        listed = co_await Rpc::catalogListSaved(*client);
    } catch (const std::exception&) {
        co_return;
    }
    if (!self || state_.value(sourceId).version != version)
        co_return;
    auto& state = state_[sourceId];
    if (artists) {
        state.artists = std::move(listed.artists);
        for (const auto& artist : state.artists)
            assignCover(sourceId, artist);
    }
    if (albums) {
        state.albums = std::move(listed.albums);
        for (const auto& album : state.albums)
            assignCover(sourceId, album);
    }
    save();
    emit changed(sourceId);
}

void SavedItems::settle(const App::Outbox::Item& entry, bool delivered, const QString& error)
{
    if (entry.method != kMethod)
        return;
    const auto found = state_.find(entry.sourceId);
    if (found == state_.end() || !found->queued.contains(entry.key))
        return;
    const bool newer = outbox_.contains(entry.sourceId, entry.key);
    const auto item = found->queued.value(entry.key);
    if (delivered) {
        const bool saved = entry.params.value(QStringLiteral("saved")).toBool();
        applyItem(found->artists, item, saved);
        applyItem(found->albums, item, saved);
    }
    if (!newer)
        found->queued.remove(entry.key);
    ++found->version;
    save();
    if (!delivered && !newer)
        messages_.error(error);
    emit changed(entry.sourceId);
}

void SavedItems::removeRemote(const QString& sourceId)
{
    auto& state = state_[sourceId];
    ++state.session;
    ++state.version;
    state.artists.clear();
    state.albums.clear();
    state.queued.clear();
    state.pending.clear();
    save();
    emit changed(sourceId);
}

void SavedItems::assignCover(const QString& sourceId, const Item& item)
{
    std::visit([&](const auto& value) { covers_.assignSource(sourceId, value.coverUrl.value_or(QString())); }, item);
}

void SavedItems::load()
{
    QFile file(filePath_);
    if (!file.open(QIODevice::ReadOnly))
        return;
    const auto data = QJsonDocument::fromJson(file.readAll()).object();
    for (auto entry = data.begin(); entry != data.end(); ++entry) {
        const QString sourceId = entry.key();
        const auto object = entry.value().toObject();
        Source state;
        state.artists = decode<SavedArtist>(object.value(QStringLiteral("artists")));
        state.albums = decode<Playlist>(object.value(QStringLiteral("albums")));
        state.localArtists = decode<SavedArtist>(object.value(QStringLiteral("localArtists")));
        state.localAlbums = decode<Playlist>(object.value(QStringLiteral("localAlbums")));
        state.remoteArtists = object.value(QStringLiteral("remoteArtists")).toBool();
        state.remoteAlbums = object.value(QStringLiteral("remoteAlbums")).toBool();
        const auto queued = object.value(QStringLiteral("queued")).toObject();
        for (auto row = queued.begin(); row != queued.end(); ++row) {
            if (!outbox_.contains(sourceId, row.key()))
                continue;
            const auto item = row.value().toObject();
            try {
                if (row.key().startsWith(QStringLiteral("saved:artist:")))
                    state.queued.insert(row.key(), SavedArtist::fromJson(item));
                else
                    state.queued.insert(row.key(), Playlist::fromJson(item));
            } catch (const std::exception&) {
            }
        }
        for (const auto& artist : state.artists)
            assignCover(sourceId, artist);
        for (const auto& album : state.albums)
            assignCover(sourceId, album);
        for (const auto& artist : state.localArtists)
            assignCover(sourceId, artist);
        for (const auto& album : state.localAlbums)
            assignCover(sourceId, album);
        for (const auto& item : state.queued)
            assignCover(sourceId, item);
        state_.insert(sourceId, std::move(state));
    }
}

void SavedItems::save() const
{
    QJsonObject data;
    for (auto source = state_.cbegin(); source != state_.cend(); ++source) {
        QJsonObject queued;
        for (auto row = source->queued.cbegin(); row != source->queued.cend(); ++row)
            queued.insert(row.key(), std::visit([](const auto& item) { return item.toJson(); }, row.value()));
        data.insert(source.key(),
            QJsonObject {
                { QStringLiteral("artists"), encode(source->artists) },
                { QStringLiteral("albums"), encode(source->albums) },
                { QStringLiteral("localArtists"), encode(source->localArtists) },
                { QStringLiteral("localAlbums"), encode(source->localAlbums) },
                { QStringLiteral("remoteArtists"), source->remoteArtists },
                { QStringLiteral("remoteAlbums"), source->remoteAlbums },
                { QStringLiteral("queued"), queued },
            });
    }
    QDir().mkpath(QFileInfo(filePath_).absolutePath());
    QSaveFile file(filePath_);
    if (!file.open(QIODevice::WriteOnly))
        return;
    const auto bytes = QJsonDocument(data).toJson(QJsonDocument::Compact);
    if (file.write(bytes) == bytes.size())
        file.commit();
}

} // namespace Library
