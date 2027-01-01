#pragma once

#include <QAbstractListModel>
#include <QCoreApplication>
#include <QDateTime>
#include <QHash>
#include <QLocale>
#include <QString>
#include <QStringList>
#include <QVector>

#include "PlaylistContext.h"

namespace Covers {
class CoverArtCache;
}
namespace Library {
class TrackStates;
}

namespace ViewModel {

class Caching;
class Preload;
class Sources;

// "1 track" / "12 tracks". Not "%n track(s)": English, which has no catalog,
// would show it raw.
inline QString trackCountText(int count)
{
    return count == 1 ? QCoreApplication::translate("ViewModel", "1 track")
                      : QCoreApplication::translate("ViewModel", "%1 tracks").arg(count);
}

// How much a playlist's files take, "340 MB" / "1.2 GB"; empty when the
// source doesn't say (Playlist.sizeBytes). A decimal only below 10, where it
// still tells sizes apart.
inline QString playlistSizeText(const Playlist& playlist)
{
    const qint64 bytes = playlist.sizeBytes.value_or(0);
    if (bytes <= 0)
        return { };
    double value = double(bytes);
    while (value >= 1024)
        value /= 1024;
    return QLocale().formattedDataSize(bytes, value < 10 ? 1 : 0, QLocale::DataSizeTraditionalFormat);
}

// "12 tracks · 340 MB", or just the count.
inline QString playlistCountText(const Playlist& playlist)
{
    const QString size = playlistSizeText(playlist);
    const QString count = trackCountText(playlist.trackCount);
    return size.isEmpty() ? count : count + QStringLiteral(" · ") + size;
}

inline QString albumSubtitle(const Playlist& playlist)
{
    QStringList names;
    if (playlist.artists) {
        for (const PlaylistArtist& artist : *playlist.artists) {
            if (!artist.name.isEmpty())
                names.append(artist.name);
        }
    }
    QStringList parts;
    if (!names.isEmpty())
        parts.append(names.join(QStringLiteral(", ")));
    if (playlist.year)
        parts.append(QString::number(*playlist.year));
    return parts.join(QStringLiteral(" · "));
}

// The glyph over a playlist's generated cover: the one its source names
// (Playlist.coverIcon), else one for its kind — a plain aura alone looked like
// a cover that hadn't loaded. Names beyond the protocol's (`playlist`,
// `liked`, `history`) are the fronts' own; `wave` is reused for a station.
inline QString playlistCoverIcon(const Playlist& playlist)
{
    if (playlist.coverIcon && !playlist.coverIcon->isEmpty())
        return *playlist.coverIcon;
    if (playlist.kind == QLatin1String("liked"))
        return QStringLiteral("liked");
    if (playlist.kind == QLatin1String("radioStation"))
        return QStringLiteral("wave");
    if (playlist.kind == QLatin1String("album"))
        return QStringLiteral("album");
    if (playlist.kind == QLatin1String("search"))
        return QStringLiteral("search");
    if (playlist.kind == QLatin1String("artistTracks"))
        return QStringLiteral("person");
    return QStringLiteral("playlist");
}

// The icon symbol (core/resources/icons/symbols/<name>.svg) that draws a
// playlistCoverIcon() name; empty for a name this front doesn't know, which
// the protocol says to ignore. The mobile front's Cover.qml has the same table.
inline QString coverIconSymbol(const QString& coverIcon)
{
    static const QHash<QString, QString> symbols {
        { QStringLiteral("wave"), QStringLiteral("radio") },
        { QStringLiteral("saved"), QStringLiteral("file_download") },
        { QStringLiteral("device"), QStringLiteral("smartphone") },
        { QStringLiteral("removable"), QStringLiteral("usb_drive") },
        { QStringLiteral("folder"), QStringLiteral("folder") },
        { QStringLiteral("album"), QStringLiteral("album") },
        { QStringLiteral("person"), QStringLiteral("person") },
        { QStringLiteral("playlist"), QStringLiteral("playlist_play") },
        { QStringLiteral("liked"), QStringLiteral("favorite") },
        { QStringLiteral("history"), QStringLiteral("history") },
        { QStringLiteral("search"), QStringLiteral("search") },
    };
    return symbols.value(coverIcon);
}

// Tracks as rows, for any view of them: a QTableView-free list on the desktop
// (one instance per MainWindow, repointed at a new source/track set whenever
// the sidebar selection changes), QML on mobile. roleNames() lists the roles
// of plain types, the ones that can cross a process (see fronts/mobile).
class TrackListModel : public QAbstractListModel {
    Q_OBJECT

public:
    enum Role {
        TrackRole = Qt::UserRole + 1,
        SourceIdRole,
        // Invalid QDateTime (the default) unless set via
        // setMixedSourceTracks() with a valid MixedSourceEntry::playedAt —
        // currently only History populates this. TrackRowDelegate checks
        // QDateTime::isValid() to decide whether to draw it at all.
        PlayedAtRole,
        // From Library::TrackStates (see setTrackStates()), not the Track
        // copy: bool, or invalid while unknown.
        LikedRole,
        DislikedRole,
        // When the track was last played at all (any list), UTC; invalid if never.
        LastPlayedRole,
        // From Library::TrackStates, only once the track's stream has been
        // resolved in this run: a Library::StreamQuality, else invalid.
        StreamQualityRole,
        // From Library::TrackStates: bool, true once the source said the
        // track can't be played.
        UnavailableRole,
        // From ViewModel::Preload (see setPreload()): whether the track is
        // downloaded (bool), and how far a download under way has got
        // (0..1; invalid when none is). What's cached turns over as a
        // whole — told by setCaching() — so a row repaints on that too.
        CachedRole,
        DownloadProgressRole,
        // The track's fields in plain types, for QML.
        TrackIdRole,
        TitleRole,
        ArtistRole,
        AlbumRole,
        DurationMsRole,
        ExplicitRole,
        WebUrlRole,
        // A local file to show the cover from, once at hand (see
        // setCovers()): empty until then.
        CoverFileRole,
        // The row of the track that plays (see setCurrentTrack()).
        IsCurrentRole,
        SourceIconPathRole,
        // A video, not a release of the service (Track::video).
        IsVideoRole,
    };

    // One row for setMixedSourceTracks() — see that method's doc comment
    // for why a mixed-source list needs a per-row sourceId. playedAt is
    // separate from Track itself (a protocol type, not a
    // when-the-user-played-it fact) so History::PlaybackHistory stays the
    // one place that knows about play history at all.
    struct MixedSourceEntry {
        QString sourceId;
        Track track;
        QDateTime playedAt;
        quint64 uid = 0;
    };

    explicit TrackListModel(QObject* parent = nullptr);

    void setTracks(const QString& sourceId, const QList<Track>& tracks);
    // For a list spanning more than one backend (currently only History,
    // see MainWindow::showHistory()) — PlaybackController::loadQueue takes
    // one sourceId for the whole queue, so double-clicking a row here plays
    // just that track instead of queuing the rest of the list (see
    // MainWindow::onTrackDoubleClicked / isMixedSource()).
    void setMixedSourceTracks(const QList<MixedSourceEntry>& entries);
    // The same for a list that changed rather than a new one: what's still there
    // stays as it is, row for row, for a view to keep its scroll position and
    // everything drawn. What's gone from the start or the end, or was replaced in
    // between, goes alone; a list with nothing in common is a reset after all.
    void updateMixedSourceTracks(const QList<MixedSourceEntry>& entries);
    void appendTracks(const QList<Track>& tracks);
    // One row in/out of a mixed-source list (setMixedSourceTracks) —
    // e.g. after adding a track to / removing it from the playlist shown.
    void appendEntry(const QString& sourceId, const Track& track);
    // Removes the first row with this (sourceId, trackId); no-op if none.
    void removeFirst(const QString& sourceId, const QString& trackId);
    void clear();
    // Where LikedRole/DislikedRole/LastPlayedRole come from — rows
    // repaint whenever it reports a change. Without one those roles are
    // empty. See Library::TrackStates.
    void setTrackStates(Library::TrackStates* states);
    // Where CachedRole/DownloadProgressRole come from; without one they're
    // empty.
    void setPreload(Preload* preload);
    // The cache the preloaded tracks go to: whenever it drops or gains
    // something (ViewModel::Caching::tracksUsedChanged), a row shown other
    // than the track now is repaints. Without one, what's cached turning
    // over leaves the rows as they were.
    void setCaching(Caching* caching);
    // Where CoverFileRole comes from; without one it's empty.
    void setCovers(Covers::CoverArtCache* covers);
    // Opt in to source icons for the rows of this list.
    void setShowSources(const Sources* sources);
    // Which track IsCurrentRole marks: none if empty.
    void setCurrentTrack(const QString& sourceId, const QString& trackId);

    const QString& sourceId() const { return sourceId_; }
    bool isMixedSource() const { return mixedSource_; }
    QString sourceIdAt(int row) const;
    const Track& trackAt(int row) const { return tracks_[row]; }
    QList<Track> allTracks() const { return QList<Track>(tracks_.begin(), tracks_.end()); }

    int rowCount(const QModelIndex& parent = QModelIndex()) const override;
    QVariant data(const QModelIndex& index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

protected:
    void updateQueueTracks(const QList<MixedSourceEntry>& entries);
    quint64 uidAt(int row) const { return queueUids_.isEmpty() ? 0 : queueUids_[row]; }

private:
    void refreshMixedSourceTracks(const QList<MixedSourceEntry>& entries);
    // For updateQueueTracks(): the queue's uids on the rows listed without them.
    void adoptRows(const QList<MixedSourceEntry>& entries);
    void onStateChanged(const QString& sourceId, const QString& trackId);
    // The rows of a track, for a change to one track to touch only those.
    void emitForTrack(const QString& sourceId, const QString& trackId, const QList<int>& roles);

    Library::TrackStates* states_ = nullptr;
    Preload* preload_ = nullptr;
    Caching* caching_ = nullptr;
    Covers::CoverArtCache* covers_ = nullptr;
    const Sources* sources_ = nullptr;
    QString currentSourceId_;
    QString currentTrackId_;
    // CachedRole as a view last read it, by "<source>\n<track>": a cache
    // change (which doesn't say which tracks) tells only of the rows whose
    // value changed. A track never read needn't be told of.
    mutable QHash<QString, bool> cachedShown_;
    QString sourceId_;
    QVector<Track> tracks_;
    QVector<QString> mixedSourceIds_; // parallel to tracks_, only populated when mixedSource_
    QVector<QDateTime> playedAt_; // parallel to tracks_, only populated when mixedSource_
    QVector<quint64> queueUids_; // parallel to tracks_, only populated for a live queue
    bool mixedSource_ = false;
};

} // namespace ViewModel
