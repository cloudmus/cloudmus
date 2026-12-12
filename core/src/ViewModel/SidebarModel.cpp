#include "SidebarModel.h"

#include <QSet>
#include <QVariant>

#include <algorithm>
#include <functional>

namespace ViewModel {

SidebarModel::SidebarModel(QObject* parent)
    : QStandardItemModel(parent)
{
}

QStandardItem* SidebarModel::findOrCreateSourceRoot(const QString& sourceId, const QString& sourceName)
{
    sourceNames_.insert(sourceId, sourceName);
    for (int row = 0; row < invisibleRootItem()->rowCount(); ++row) {
        QStandardItem* item = invisibleRootItem()->child(row);
        if (item->data(SourceIdRole).toString() == sourceId)
            return item;
    }
    auto* item = new QStandardItem(sourceName.toUpper());
    item->setData(static_cast<int>(Kind::SourceHeader), KindRole);
    item->setData(sourceId, SourceIdRole);
    item->setData(sourceIconPaths_.value(sourceId), SourceIconPathRole);
    item->setData(offlineSources_.contains(sourceId), IsOfflineRole);
    // Selectable by default (unlike PlaylistsHeader below) — every source
    // opens a SourcePanel when clicked, not just ones with an auth problem.
    // Text weight/color is NavItemDelegate's job now (see MainWindow), not
    // a font baked into the item.
    //
    // Sources are kept sorted by name (History stays first): setSource()
    // rebuilds a source's row on every (re)load, and appending it would
    // shuffle the sidebar order each time a source refreshes.
    int insertRow = invisibleRootItem()->rowCount();
    for (int row = 0; row < invisibleRootItem()->rowCount(); ++row) {
        const QStandardItem* other = invisibleRootItem()->child(row);
        if (static_cast<Kind>(other->data(KindRole).toInt()) != Kind::SourceHeader)
            continue;
        if (QString::localeAwareCompare(item->text(), other->text()) < 0) {
            insertRow = row;
            break;
        }
    }
    invisibleRootItem()->insertRow(insertRow, item);
    return item;
}

void SidebarModel::setSource(const QString& sourceId, const QString& sourceName, const QList<Playlist>& playlists)
{
    removeSource(sourceId);
    playlists_.insert(sourceId, playlists);
    populate(findOrCreateSourceRoot(sourceId, sourceName), sourceId);
}

void SidebarModel::setFavorites(const QString& sourceId, const std::optional<QStringList>& favorites)
{
    if (favorites.has_value())
        favorites_.insert(sourceId, *favorites);
    else
        favorites_.remove(sourceId);
    QStandardItem* root = itemFromIndex(indexForSource(sourceId));
    if (root == nullptr)
        return;
    root->removeRows(0, root->rowCount());
    populate(root, sourceId);
}

QStringList SidebarModel::favoritesFor(const QString& sourceId) const
{
    const QList<Playlist> playlists = playlists_.value(sourceId);
    const auto userList = favorites_.constFind(sourceId);
    if (userList != favorites_.cend())
        return *userList;
    const bool anyFeatured = std::any_of(
        playlists.cbegin(), playlists.cend(), [](const Playlist& p) { return p.featured.value_or(false); });
    QStringList out;
    for (const Playlist& p : playlists) {
        const bool featured = anyFeatured
            ? p.featured.value_or(false)
            : p.kind == QStringLiteral("liked") || p.kind == QStringLiteral("radioStation");
        if (featured)
            out.append(p.id);
    }
    return out;
}

void SidebarModel::populate(QStandardItem* root, const QString& sourceId)
{
    const QList<Playlist> playlists = playlists_.value(sourceId);
    const QStringList favorites = favoritesFor(sourceId);

    // Each playlist's row, for the ones inside it (Playlist.parentId).
    QHash<QString, QStandardItem*> rows;
    const auto appendItem = [&](QStandardItem* parent, const Playlist& p) {
        Kind kind = Kind::Playlist;
        if (p.kind == QStringLiteral("radioStation"))
            kind = Kind::Wave;
        else if (p.kind == QStringLiteral("liked"))
            kind = Kind::Liked;
        auto* item = new QStandardItem(p.title);
        item->setData(static_cast<int>(kind), KindRole);
        item->setData(sourceId, SourceIdRole);
        item->setData(p.id, PlaylistIdRole);
        item->setData(QVariant::fromValue(p), PlaylistDataRole);
        item->setData(isActive(item), IsActiveRole);
        parent->appendRow(item);
        rows.insert(p.id, item);
    };

    // Favorites sit directly under the source root, in the user's order;
    // ids the source no longer lists are just skipped, not forgotten — a
    // mix can drop off YouTube's home feed for a day.
    for (const QString& id : favorites) {
        const auto it
            = std::find_if(playlists.cbegin(), playlists.cend(), [&](const Playlist& p) { return p.id == id; });
        if (it == playlists.cend())
            continue;
        appendItem(root, *it);
        // A folder from inside another: where it is.
        if (QStringList path = parentTitles(sourceId, id); !path.isEmpty()) {
            path.append(it->title);
            rows.value(id)->setData(path.join(QStringLiteral(" / ")), Qt::ToolTipRole);
        }
    }

    // The rest of the kind: playlist entries are grouped under a lazily
    // created "Playlists" sub-header. Other stations (and Liked, if it's
    // not a favorite) stay off the sidebar — they're on the source's page.
    QStandardItem* playlistsHeader = nullptr;
    for (const Playlist& p : playlists) {
        if (p.kind != QStringLiteral("playlist") || favorites.contains(p.id))
            continue;
        // Inside its parent, which the list has ahead of it: a folder's
        // subfolders. One whose parent isn't shown goes with the rest.
        if (QStandardItem* parent = p.parentId ? rows.value(*p.parentId) : nullptr) {
            appendItem(parent, p);
            continue;
        }
        if (playlistsHeader == nullptr) {
            // .toUpper() here, not a paint-time transform — see the
            // design system's label-upper convention (SourcePanel/
            // findOrCreateSourceRoot's sourceName.toUpper() above does
            // the same).
            playlistsHeader = new QStandardItem(tr("Playlists").toUpper());
            playlistsHeader->setData(static_cast<int>(Kind::PlaylistsHeader), KindRole);
            playlistsHeader->setData(sourceId, SourceIdRole);
            playlistsHeader->setSelectable(false);
            root->appendRow(playlistsHeader);
        }
        appendItem(playlistsHeader, p);
    }
    populateSaved(root, sourceId);
}

void SidebarModel::setSaved(const QString& sourceId, const QList<SavedArtist>& artists, const QList<Playlist>& albums)
{
    savedArtists_.insert(sourceId, artists);
    savedAlbums_.insert(sourceId, albums);
    if (auto* root = itemFromIndex(indexForSource(sourceId)))
        populateSaved(root, sourceId);
}

void SidebarModel::populateSaved(QStandardItem* root, const QString& sourceId)
{
    for (int row = root->rowCount(); row-- > 0;) {
        const auto kind = static_cast<Kind>(root->child(row)->data(KindRole).toInt());
        if (kind == Kind::ArtistsHeader || kind == Kind::AlbumsHeader)
            root->removeRow(row);
    }
    const auto append = [&](QStandardItem* parent, Kind kind, const QString& title) {
        auto* item = new QStandardItem(title);
        item->setData(static_cast<int>(kind), KindRole);
        item->setData(sourceId, SourceIdRole);
        parent->appendRow(item);
        return item;
    };
    const auto artists = savedArtists_.value(sourceId);
    if (!artists.isEmpty()) {
        auto* group = append(root, Kind::ArtistsHeader, tr("Artists").toUpper());
        group->setSelectable(false);
        for (const auto& artist : artists) {
            auto* item = append(group, Kind::SavedArtist, artist.name);
            item->setData(artist.id, ArtistIdRole);
            item->setData(artist.coverUrl.value_or(QString()), CoverUrlRole);
        }
    }
    const auto albums = savedAlbums_.value(sourceId);
    if (!albums.isEmpty()) {
        auto* group = append(root, Kind::AlbumsHeader, tr("Albums").toUpper());
        group->setSelectable(false);
        for (const auto& album : albums) {
            auto* item = append(group, Kind::SavedAlbum, album.title);
            item->setData(album.id, PlaylistIdRole);
            item->setData(album.coverUrl.value_or(QString()), CoverUrlRole);
            item->setData(QVariant::fromValue(album), PlaylistDataRole);
        }
    }
}

QModelIndex SidebarModel::indexForSaved(Kind kind, const QString& sourceId, const QString& id) const
{
    const auto root = indexForSource(sourceId);
    if (!root.isValid())
        return {};
    const int keyRole = kind == Kind::SavedArtist ? ArtistIdRole : PlaylistIdRole;
    for (int group = 0; group < rowCount(root); ++group) {
        const auto header = index(group, 0, root);
        for (int row = 0; row < rowCount(header); ++row) {
            const auto item = index(row, 0, header);
            if (item.data(KindRole).toInt() == static_cast<int>(kind) && item.data(keyRole).toString() == id)
                return item;
        }
    }
    return {};
}

QStringList SidebarModel::parentTitles(const QString& sourceId, const QString& playlistId) const
{
    const QList<Playlist> playlists = playlists_.value(sourceId);
    const auto find = [&playlists](const QString& id) {
        return std::find_if(playlists.cbegin(), playlists.cend(), [&id](const Playlist& p) { return p.id == id; });
    };
    QStringList titles;
    QSet<QString> seen { playlistId };
    auto it = find(playlistId);
    // Up the parents the list has; one listed twice ends it, a loop.
    while (it != playlists.cend() && it->parentId && !seen.contains(*it->parentId)) {
        seen.insert(*it->parentId);
        it = find(*it->parentId);
        if (it != playlists.cend())
            titles.prepend(it->title);
    }
    return titles;
}

QString SidebarModel::nodeKey(const QModelIndex& index)
{
    const QString sourceId = index.data(SourceIdRole).toString();
    switch (static_cast<Kind>(index.data(KindRole).toInt())) {
        case Kind::SourceHeader:
            return QStringLiteral("source:") + sourceId;
        case Kind::PlaylistsHeader:
            return QStringLiteral("playlists:") + sourceId;
        case Kind::ArtistsHeader:
            return QStringLiteral("artists:") + sourceId;
        case Kind::AlbumsHeader:
            return QStringLiteral("albums:") + sourceId;
        case Kind::Playlist:
            return QStringLiteral("folder:") + sourceId + u':' + index.data(PlaylistIdRole).toString();
        default:
            return QString();
    }
}

bool SidebarModel::expandedByDefault(const QString& nodeKey)
{
    return !nodeKey.startsWith(QLatin1String("folder:"));
}

void SidebarModel::ensureHistoryItem()
{
    for (int row = 0; row < invisibleRootItem()->rowCount(); ++row) {
        if (static_cast<Kind>(invisibleRootItem()->child(row)->data(KindRole).toInt()) == Kind::History)
            return;
    }
    auto* item = new QStandardItem(tr("History"));
    item->setData(static_cast<int>(Kind::History), KindRole);
    item->setData(isActive(item), IsActiveRole);
    const bool hasSearch = rowCount() > 0 && index(0, 0).data(KindRole).toInt() == int(Kind::Search);
    invisibleRootItem()->insertRow(hasSearch ? 1 : 0, item);
}

void SidebarModel::ensureSearchItem()
{
    if (rowCount() > 0 && index(0, 0).data(KindRole).toInt() == int(Kind::Search))
        return;
    auto* item = new QStandardItem(tr("Search"));
    item->setData(static_cast<int>(Kind::Search), KindRole);
    item->setData(QStringLiteral("search"), ThemeIconRole);
    invisibleRootItem()->insertRow(0, item);
}

void SidebarModel::retranslate()
{
    for (int row = 0; row < invisibleRootItem()->rowCount(); ++row) {
        QStandardItem* item = invisibleRootItem()->child(row);
        switch (static_cast<Kind>(item->data(KindRole).toInt())) {
        case Kind::Search:
            item->setText(tr("Search"));
            break;
        case Kind::History:
            item->setText(tr("History"));
            break;
        default:
            break;
        }
    }
}

void SidebarModel::renameSource(const QString& sourceId, const QString& sourceName)
{
    if (!sourceNames_.contains(sourceId))
        return;
    sourceNames_.insert(sourceId, sourceName);
    for (int row = 0; row < invisibleRootItem()->rowCount(); ++row) {
        QStandardItem* item = invisibleRootItem()->child(row);
        if (static_cast<Kind>(item->data(KindRole).toInt()) == Kind::SourceHeader
            && item->data(SourceIdRole).toString() == sourceId)
            item->setText(sourceName.toUpper());
    }
}

void SidebarModel::removeSource(const QString& sourceId)
{
    playlists_.remove(sourceId);
    for (int row = invisibleRootItem()->rowCount() - 1; row >= 0; --row) {
        QStandardItem* item = invisibleRootItem()->child(row);
        if (item->data(SourceIdRole).toString() == sourceId) {
            invisibleRootItem()->removeRow(row);
        }
    }
}

void SidebarModel::setSourceAuthProblem(const QString& sourceId, const QString& sourceName, bool hasProblem)
{
    QStandardItem* root = findOrCreateSourceRoot(sourceId, sourceName);
    root->setData(hasProblem, HasAuthProblemRole);
}

void SidebarModel::setSourceLoading(const QString& sourceId, const QString& sourceName, bool loading)
{
    QStandardItem* root = findOrCreateSourceRoot(sourceId, sourceName);
    root->setData(loading, IsLoadingRole);
}

void SidebarModel::setSourceFetchError(const QString& sourceId, const QString& sourceName, bool hasError)
{
    QStandardItem* root = findOrCreateSourceRoot(sourceId, sourceName);
    root->setData(hasError, HasFetchErrorRole);
}

void SidebarModel::setSourceIconPath(const QString& sourceId, const QString& iconPath)
{
    sourceIconPaths_.insert(sourceId, iconPath);
    for (int row = 0; row < invisibleRootItem()->rowCount(); ++row) {
        QStandardItem* item = invisibleRootItem()->child(row);
        if (item->data(SourceIdRole).toString() == sourceId)
            item->setData(iconPath, SourceIconPathRole);
    }
}

void SidebarModel::setSourceOffline(const QString& sourceId, bool offline)
{
    if (offline)
        offlineSources_.insert(sourceId);
    else
        offlineSources_.remove(sourceId);
    const QModelIndex index = indexForSource(sourceId);
    if (index.isValid())
        itemFromIndex(index)->setData(offline, IsOfflineRole);
}

QList<Playlist> SidebarModel::playlistsFor(const QString& sourceId) const { return playlists_.value(sourceId); }

QModelIndex SidebarModel::indexForSource(const QString& sourceId) const
{
    for (int row = 0; row < invisibleRootItem()->rowCount(); ++row) {
        const QStandardItem* root = invisibleRootItem()->child(row);
        if (static_cast<Kind>(root->data(KindRole).toInt()) == Kind::SourceHeader
            && root->data(SourceIdRole).toString() == sourceId)
            return root->index();
    }
    return QModelIndex();
}

void SidebarModel::setPlaylistTrackCount(const QString& sourceId, const QString& playlistId, int trackCount)
{
    const auto cached = playlists_.find(sourceId);
    if (cached != playlists_.end()) {
        for (Playlist& playlist : *cached) {
            if (playlist.id == playlistId)
                playlist.trackCount = trackCount;
        }
    }
    QStandardItem* item = itemFromIndex(indexForPlaylist(sourceId, playlistId));
    if (item == nullptr)
        return;
    Playlist playlist = item->data(PlaylistDataRole).value<Playlist>();
    playlist.trackCount = trackCount;
    item->setData(QVariant::fromValue(playlist), PlaylistDataRole);
}

bool SidebarModel::isSourceLoading(const QString& sourceId) const
{
    for (int row = 0; row < invisibleRootItem()->rowCount(); ++row) {
        const QStandardItem* root = invisibleRootItem()->child(row);
        if (root->data(SourceIdRole).toString() == sourceId)
            return root->data(IsLoadingRole).toBool();
    }
    return false;
}

bool SidebarModel::isActive(const QStandardItem* item) const
{
    if (activePlaylistId_.isEmpty())
        return false;
    const auto kind = static_cast<Kind>(item->data(KindRole).toInt());
    if (kind == Kind::History)
        return activeSourceId_.isEmpty() && activePlaylistId_ == QStringLiteral("history");
    if (kind != Kind::Wave && kind != Kind::Liked && kind != Kind::Playlist)
        return false;
    return item->data(SourceIdRole).toString() == activeSourceId_
        && item->data(PlaylistIdRole).toString() == activePlaylistId_;
}

void SidebarModel::refreshActiveMarks(QStandardItem* parent)
{
    for (int row = 0; row < parent->rowCount(); ++row) {
        QStandardItem* item = parent->child(row);
        const bool active = isActive(item);
        if (item->data(IsActiveRole).toBool() != active)
            item->setData(active, IsActiveRole);
        refreshActiveMarks(item);
    }
}

void SidebarModel::setActivePlaylist(const QString& sourceId, const QString& playlistId)
{
    activeSourceId_ = sourceId;
    activePlaylistId_ = playlistId;
    refreshActiveMarks(invisibleRootItem());
}

QModelIndex SidebarModel::indexForPlaylist(const QString& sourceId, const QString& playlistId) const
{
    const std::function<QModelIndex(const QStandardItem*)> find = [&](const QStandardItem* parent) -> QModelIndex {
        for (int row = 0; row < parent->rowCount(); ++row) {
            const QStandardItem* item = parent->child(row);
            const auto kind = static_cast<Kind>(item->data(KindRole).toInt());
            if (kind == Kind::History && sourceId.isEmpty() && playlistId == QStringLiteral("history"))
                return item->index();
            if ((kind == Kind::Wave || kind == Kind::Liked || kind == Kind::Playlist)
                && item->data(SourceIdRole).toString() == sourceId
                && item->data(PlaylistIdRole).toString() == playlistId)
                return item->index();
            const QModelIndex nested = find(item);
            if (nested.isValid())
                return nested;
        }
        return QModelIndex();
    };
    return find(invisibleRootItem());
}

} // namespace ViewModel
