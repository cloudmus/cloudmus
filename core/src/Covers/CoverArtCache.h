#pragma once

#include <QByteArray>
#include <QCache>
#include <QHash>
#include <QImage>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QObject>
#include <QPixmap>
#include <QSet>
#include <QSize>
#include <QString>
#include <QUrl>

#include <functional>

#include "Models.h"

class QNetworkDiskCache;

namespace Tests {
class CoverArtCacheTest;
}

namespace Covers {

// Async cover-art fetch + cache, backed by a QNetworkDiskCache so repeat
// plays don't re-download art. A cover is fetched once however many sizes
// of it are asked for, and the bytes it arrived as stay around for a
// while, so a cover a track row has already loaded is decoded again for
// the hero, a notification, MPRIS — without fetching it again. Decoding,
// scaling and blurring run off the thread that paints: a page full of
// covers doing that as they're painted is the lag and flicker this class
// exists to keep off it. Callers (the track-row delegate, the now-playing
// bar) call pixmap() for an immediate (possibly null) result and connect
// to pixmapReady() to repaint once a background fetch completes — this is
// what makes track-list thumbnails "fetch lazily for visible rows only":
// a delegate only calls pixmap() for rows Qt actually asks it to paint.
//
// The memory caches are for covers from the internet. A local one (a
// file:// URL of a file that's there: Local Folder's, the phone's media
// library's) is read from its file each time it's wanted, already scaled
// down as it's decoded — only the painted pixmap of the asked size is
// kept, as for any cover.
class CoverArtCache : public QObject {
    Q_OBJECT

public:
    explicit CoverArtCache(QObject* parent = nullptr);

    // Null until it is at hand: this fetches it, or reads a local one off
    // the disk, and pixmapReady() names it when it has come.
    enum class Fit { Blurred, Crop };
    QPixmap pixmap(const QString& url, QSize targetSize, Fit fit = Fit::Blurred);

    // The cover as it was fetched, full size — for what isn't painted (a
    // saved track's picture). Null unless it is at hand already: nothing
    // is fetched for this; request() does that. A local one is read from
    // its file.
    QImage source(const QString& url) const;
    // Fetches a cover that isn't at hand, to be had from source() once
    // pixmapReady() names it. Nothing happens for one that is, or on its way,
    // or a local one.
    void request(const QString& url);
    // The cover as a file on disk, for what reads files rather than images
    // (QML in another process): a local one's own file, at once. Another is
    // empty until it is at hand: this asks for it, and pixmapReady() names it
    // when it has come.
    enum class FileSize { Normal, Large };
    QString localFile(const QString& url, FileSize size = FileSize::Normal);

    // The whole budget the covers' memory caches may take, split between
    // the painted pixmaps (3/4 — a pixmap is several times the size of the
    // bytes it's made from, and they're what a page full of covers holds
    // at once) and the fetched bytes (1/4). More than that, the least
    // recently used give way. This is its default — and the settings'
    // (ViewModel::Caching), so the two can't drift apart.
    static constexpr qint64 kDefaultMemoryBytes = qint64(64) * 1024 * 1024;
    void setMemoryLimit(qint64 bytes);
    qint64 memoryLimit() const;
    // The disk the covers' caches may take, the QNetworkDiskCache's and
    // the files localFile() writes alike: the one limit holds for both
    // together (the network cache alone at Qt's 50 MiB is thin — art
    // thrown away is art re-fetched). This is its default — and the
    // settings' (ViewModel::Caching), so the two can't drift apart.
    static constexpr qint64 kDefaultDiskBytes = qint64(200) * 1024 * 1024;
    // Sets the limit, the whole of it to the network cache at once; the
    // files' share is carved out by trimDisk(), not here — this is
    // called in ViewModel::Caching's constructor, at a start where a
    // walk of the files directory would be too slow.
    void setDiskLimit(qint64 bytes);
    // Cuts the files down to half the limit, never below the floor
    // without which the mobile front has no covers at all, and gives
    // what's left of it to the network cache: with no files (the
    // desktop), all of it.
    void trimDisk();
    qint64 diskUsedBytes() const;
    void clearDisk();

    // Covers are fetched the way their source connects (its proxy, see
    // Net::ProxyRouting): the cache learns which source a cover URL came
    // from as the source's tracks and playlists arrive, and asks
    // `provider` for that source's proxy. URLs it hasn't been told about
    // go as the system has it.
    using ProxyProvider = std::function<QNetworkProxy(const QString& sourceId, const QUrl& url)>;
    void setProxyProvider(ProxyProvider provider) { proxyProvider_ = std::move(provider); }

    void assignSource(const QString& sourceId, const QString& url);
    // Every cover a track carries (its own, its album's).
    void assignSource(const QString& sourceId, const QList<Track>& tracks);

signals:
    // `url` can now be had from pixmap() (and source()).
    void pixmapReady(QString url);

private:
    // Down to `maxBytes`, the newest kept.
    static void trimFiles(const QString& filesDir, qint64 maxBytes);
    // What the files localFile() wrote take: the one sum, told to
    // diskUsedBytes() and trimDisk() alike.
    qint64 filesBytes() const;
    // The file a file:// URL names, if it's there; else empty.
    static QString localPath(const QString& url);
    // Decodes a cover on the thread pool — its fetched bytes, or a local
    // file — for the sizes asked for meanwhile. The url must not be in
    // flight already, and becomes so here, so a size asked while it runs
    // is waited for by the round after it.
    using Render = QPair<QSize, Fit>;
    void startDecode(const QString& url, const QList<Render>& renders, const QByteArray& bytes, const QString& path);
    // The task itself, deferred to the event loop's next pass: one paint
    // pass asks several sizes of a cover before any event is processed,
    // and they are decoded together, once — a second round is only for
    // sizes asked after the task has begun.
    void launchDecode(const QString& url, const QByteArray& bytes, const QString& path);
    // What a decode task came back with, on the UI thread: the fitted
    // images of its sizes, and whether the cover decoded at all.
    void decoded(const QString& url, const QList<Render>& renders, const QList<QImage>& images, bool ok,
        const QString& path, bool fileWanted, bool largeWanted);
    static QString filePath(const QString& filesDir, const QString& url, FileSize size);
    // Writes the cover as localFile()'s file, made smaller if it's huge.
    // Runs on the thread pool too — it scales and compresses — so it
    // touches nothing of the class but `filesDir`, by copy.
    static void writeFile(const QString& filesDir, const QString& url, const QImage& image, FileSize size);
    friend class RoutingProxyFactory;

    // `requestUrl`: where to fetch from — `url` itself, or where it
    // redirected to (followed by hand, so the hop keeps the source's proxy).
    void fetch(const QString& url, const QUrl& requestUrl, int redirectsLeft, int retriesLeft);
    QNetworkProxy proxyFor(const QUrl& url) const;
    static QString cacheKey(const QString& url, const Render& render);
    // Remembers the fitted image as the cached pixmap of exactly its size.
    void store(const QString& url, const Render& render, const QImage& image);
    friend class Tests::CoverArtCacheTest;

    QString filesDir_;
    QNetworkAccessManager network_;
    QNetworkDiskCache* diskCache_ = nullptr;
    // The pixmaps painted, by url and size, costed in pixel bytes: what
    // memoryLimit()'s bigger share goes to.
    QCache<QString, QPixmap> memoryCache_;
    // The compressed bytes a cover arrived as, by url, costed in bytes:
    // what its other sizes are decoded from, without fetching it again.
    QCache<QString, QByteArray> sourceCache_;
    // Url being fetched or decoded -> the sizes asked for meanwhile: none
    // of them is lost, and there's one load per url at a time.
    QHash<QString, QList<Render>> inFlight_;
    // Urls localFile() was asked for and is fetching: their files are
    // written as they come, as sourceCache_ may not keep the bytes (or
    // may have let them go again by the time it's asked for once more).
    QSet<QString> filesWanted_;
    QSet<QString> largeFilesWanted_;
    // Local covers whose files couldn't be read.
    QSet<QString> unreadable_;
    QHash<QString, QString> sourceForUrl_;
    ProxyProvider proxyProvider_;
    // Network loads started, for the tests' sake.
    int fetches_ = 0;
    // How long a fetch may go without a byte, and how soon it's tried again.
    int timeoutMs_ = 30000;
    int retryDelayMs_ = 5000;
    qint64 memoryLimit_ = 0;
    qint64 diskLimit_ = kDefaultDiskBytes;
};

} // namespace Covers
