#include "CoverArtCache.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QImage>
#include <QImageReader>
#include <QLoggingCategory>
#include <QNetworkDiskCache>
#include <QNetworkProxyFactory>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QPointer>
#include <QStandardPaths>
#include <QThreadPool>
#include <QTimer>
#include <QUrl>

#include "CoverPicture.h"
#include "DiskSpace.h"
#include "ProxyRouting.h"

namespace Covers {

namespace {

Q_LOGGING_CATEGORY(lcCovers, "cloudmus.covers")
constexpr int kMaxRedirects = 5;
// Tries after the first, for a cover nothing answered for.
constexpr int kMaxRetries = 2;
// The files localFile() writes: each is a picture of a track or playlist,
// kept for the other process and for browsers to read; only the mobile
// front asks for any. What they're cut down to with the disk under its
// reserve, and never below in trimDisk(): still a screenful and then
// some, for they're a cache like any other — they give way, they don't
// stop (without them the mobile front shows no covers at all).
constexpr qint64 kFilesLowBytes = qint64(16) * 1024 * 1024;
constexpr int kFilesTrimDelayMs = 30000;
// The largest side of a cover's file.
constexpr int kFileSide = 1024;
constexpr int kLargeFileShortSide = 1200;
// What a local cover is decoded down to at the least: the other sizes asked
// for while it's read are made from it.
constexpr int kLocalReadSide = 1024;

// The bytes a cover was fetched as, decoded no larger than `side` (its
// shorter side still that long, if it was) — readScaled() over a network
// reply's bytes rather than a file. Null, with a warning in the log, if
// they can't be decoded.
QImage decodeScaled(const QString& url, QByteArray bytes, int side)
{
    QBuffer buffer(&bytes);
    buffer.open(QIODevice::ReadOnly);
    QImageReader reader(&buffer);
    reader.setAutoTransform(true);
    const QSize original = reader.size();
    if (side > 0 && original.isValid() && (original.width() > side && original.height() > side))
        reader.setScaledSize(original.scaled(side, side, Qt::KeepAspectRatioByExpanding));
    QImage image = reader.read();
    if (image.isNull())
        qCWarning(lcCovers) << "can't decode the cover" << url;
    return image;
}

// The bytes the pixels of a pixmap take, and at least 1: what memoryCache_
// is costed by, so it's a budget of memory, whatever the depths and sizes
// of the covers painted.
qsizetype pixmapCost(const QPixmap& pixmap)
{
    return qMax<qsizetype>(qsizetype(pixmap.width()) * pixmap.height() * pixmap.depth() / 8, 1);
}

} // namespace

// Asks the cache, per request, which proxy that URL's source uses —
// QNetworkAccessManager otherwise has a single proxy for everything, and
// one manager has to stay: it owns the shared disk cache.
class RoutingProxyFactory : public QNetworkProxyFactory {
public:
    explicit RoutingProxyFactory(const CoverArtCache& cache)
        : cache_(cache)
    {
    }

    QList<QNetworkProxy> queryProxy(const QNetworkProxyQuery& query) override
    {
        return { cache_.proxyFor(query.url()) };
    }

private:
    const CoverArtCache& cache_;
};

CoverArtCache::CoverArtCache(QObject* parent)
    : QObject(parent)
{
    network_.setProxyFactory(new RoutingProxyFactory(*this)); // owned by network_
    diskCache_ = new QNetworkDiskCache(this);
    diskCache_->setCacheDirectory(
        QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/cloudmus/covers"));
    diskCache_->setMaximumCacheSize(kDefaultDiskBytes);
    network_.setCache(diskCache_);
    filesDir_
        = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/cloudmus/cover-files");
    setMemoryLimit(kDefaultMemoryBytes);
    // Later: a long listing, at a start that has more pressing things to do.
    QTimer::singleShot(kFilesTrimDelayMs, this, [this]() { trimDisk(); });
}

void CoverArtCache::setMemoryLimit(qint64 bytes)
{
    memoryLimit_ = bytes;
    // The pixmaps painted get the bigger share: each is several times the
    // size of the bytes it's made from, and they are what a page full of
    // covers holds at once.
    memoryCache_.setMaxCost(bytes - bytes / 4);
    sourceCache_.setMaxCost(bytes / 4);
}

qint64 CoverArtCache::memoryLimit() const
{
    return memoryLimit_;
}

void CoverArtCache::setDiskLimit(qint64 bytes)
{
    // The files' share of the limit is trimDisk()'s to carve out, not this
    // one's: this runs in ViewModel::Caching's constructor, at a start —
    // the wrong moment for a walk of the files directory.
    diskLimit_ = bytes;
    diskCache_->setMaximumCacheSize(bytes);
}

void CoverArtCache::trimDisk()
{
    // The files give way to half the limit, never below their floor:
    // without them the mobile front shows no covers at all.
    trimFiles(filesDir_, qMax(kFilesLowBytes, diskLimit_ / 2));
    // What's left of the limit is the network cache's: with no files
    // (the desktop), all of it.
    diskCache_->setMaximumCacheSize(qMax<qint64>(0, diskLimit_ - filesBytes()));
}

qint64 CoverArtCache::diskUsedBytes() const { return diskCache_->cacheSize() + filesBytes(); }

void CoverArtCache::clearDisk()
{
    diskCache_->clear();
    QDir(filesDir_).removeRecursively();
}

void CoverArtCache::trimFiles(const QString& filesDir, qint64 maxBytes)
{
    // They come back by themselves when wanted, and nothing else bounds them.
    QFileInfoList files = QDir(filesDir).entryInfoList(QDir::Files, QDir::Time);
    qint64 total = 0;
    for (const QFileInfo& file : files) {
        total += file.size();
        if (total > maxBytes)
            QFile::remove(file.filePath());
    }
}

qint64 CoverArtCache::filesBytes() const
{
    qint64 total = 0;
    for (const QFileInfo& file : QDir(filesDir_).entryInfoList(QDir::Files))
        total += file.size();
    return total;
}

QString CoverArtCache::filePath(const QString& filesDir, const QString& url, FileSize size)
{
    const QString name = QString::fromLatin1(QCryptographicHash::hash(url.toUtf8(), QCryptographicHash::Sha1).toHex());
    return filesDir + QLatin1Char('/') + name
        + (size == FileSize::Large ? QStringLiteral("-large.jpg") : QStringLiteral(".jpg"));
}

QString CoverArtCache::localPath(const QString& url)
{
    if (!url.startsWith(QLatin1String("file:"), Qt::CaseInsensitive))
        return { };
    const QString path = QUrl(url).toLocalFile();
    return !path.isEmpty() && QFileInfo(path).isFile() ? path : QString();
}

QString CoverArtCache::localFile(const QString& url, FileSize size)
{
    if (url.isEmpty())
        return { };
    if (QString path = localPath(url); !path.isEmpty())
        return path;
    const QString file = filePath(filesDir_, url, size);
    if (QFile::exists(file))
        return file;
    (size == FileSize::Large ? largeFilesWanted_ : filesWanted_).insert(url);
    // On its way already: the task running gets the file written by the
    // round this mark makes after it, without a task of its own.
    if (inFlight_.contains(url))
        return { };
    if (const QByteArray* bytes = sourceCache_.object(url)) {
        startDecode(url, { }, *bytes, QString());
        return { };
    }
    request(url);
    return { };
}

void CoverArtCache::writeFile(const QString& filesDir, const QString& url, const QImage& image, FileSize size)
{
    const QString file = filePath(filesDir, url, size);
    if (!Playback::DiskSpace::hasRoom(filesDir))
        trimFiles(filesDir, kFilesLowBytes);
    QDir().mkpath(filesDir);
    // A local file's own picture can be thousands of pixels wide: more than
    // any screen shows a cover at, and slow for the other process to load.
    QImage fitted = image;
    if (size == FileSize::Large) {
        if (qMin(image.width(), image.height()) > kLargeFileShortSide)
            fitted = image.scaled(kLargeFileShortSide, kLargeFileShortSide,
                Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    } else if (qMax(image.width(), image.height()) > kFileSide) {
        fitted = image.scaled(kFileSide, kFileSide, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    }
    // Written whole under another name: the other process may read it at once.
    const QString partial = file + QStringLiteral(".part");
    if (!fitted.save(partial, "JPG", 90) || !QFile::rename(partial, file)) {
        qCWarning(lcCovers) << "can't write the cover to" << file;
        QFile::remove(partial);
    }
}

QString CoverArtCache::cacheKey(const QString& url, const Render& render)
{
    const auto& [targetSize, fit] = render;
    return url + QStringLiteral("@") + QString::number(targetSize.width()) + QStringLiteral("x")
        + QString::number(targetSize.height()) + (fit == Fit::Crop ? QStringLiteral("c") : QString());
}

QPixmap CoverArtCache::pixmap(const QString& url, QSize targetSize, Fit fit)
{
    const Render render { targetSize, fit };
    if (url.isEmpty())
        return { };
    if (QPixmap* cached = memoryCache_.object(cacheKey(url, render)))
        return *cached;
    // Being fetched or decoded: its sizes wait for it, rather than a second
    // load of the same url.
    if (const auto flight = inFlight_.find(url); flight != inFlight_.end()) {
        if (!flight->contains(render))
            flight->append(render);
        return { };
    }
    if (const QString path = localPath(url); !path.isEmpty()) {
        startDecode(url, { render }, QByteArray(), path);
        return { };
    }
    if (const QByteArray* bytes = sourceCache_.object(url)) {
        startDecode(url, { render }, *bytes, QString());
        return { };
    }
    inFlight_.insert(url, { render });
    fetch(url, QUrl(url), kMaxRedirects, kMaxRetries);
    return { };
}

void CoverArtCache::startDecode(
    const QString& url, const QList<Render>& renders, const QByteArray& bytes, const QString& path)
{
    // A local file that didn't read once isn't read again at every paint.
    if (!path.isEmpty() && unreadable_.contains(url))
        return;
    inFlight_.insert(url, renders);
    // Deferred to the next pass of the event loop, so that a paint pass
    // that asks several sizes of one cover gets them all decoded in a
    // single task (they are asked before any event is processed).
    QMetaObject::invokeMethod(
        this, [this, url, bytes, path] { launchDecode(url, bytes, path); }, Qt::QueuedConnection);
}

void CoverArtCache::launchDecode(const QString& url, const QByteArray& bytes, const QString& path)
{
    // The sizes asked for by now; more asked while the task runs are the
    // round after it.
    const QList<Render> renders = inFlight_.value(url);
    const bool fileWanted = filesWanted_.contains(url);
    const bool largeWanted = largeFilesWanted_.contains(url);
    // Decoded no larger than the biggest side asked of it, and no smaller
    // than a wanted file is written from — or than a local cover is read,
    // for the sizes asked meanwhile.
    int side = path.isEmpty() ? 0 : kLocalReadSide;
    for (const Render& render : renders)
        side = qMax(side, qMax(render.first.width(), render.first.height()));
    if (fileWanted)
        side = qMax(side, kFileSide);
    if (largeWanted)
        side = qMax(side, kLargeFileShortSide);
    // Off the thread that paints: decoding, scaling and blurring a large
    // cover takes a while. Only the results come back to it.
    QThreadPool::globalInstance()->start(
        [self = QPointer<CoverArtCache>(this), url, renders, bytes, path, side, fileWanted, largeWanted,
            filesDir = filesDir_]() {
            const QImage source = path.isEmpty() ? decodeScaled(url, bytes, side) : readScaled(path, side);
            QList<QImage> fitted;
            for (const Render& render : renders) {
                const QSize target = render.first;
                fitted.append(render.second == Fit::Crop
                        ? cropCover(source, target)
                        : fitCover(source, target, &gaussianBlur, blurScale(qMax(target.width(), target.height()))));
            }
            // The wanted files are written here too: the same scaling and
            // compressing, off the thread that paints.
            if (!source.isNull()) {
                if (fileWanted)
                    writeFile(filesDir, url, source, FileSize::Normal);
                if (largeWanted)
                    writeFile(filesDir, url, source, FileSize::Large);
            }
            QMetaObject::invokeMethod(
                self.data(),
                [self, url, renders, images = fitted, ok = !source.isNull(), path, fileWanted, largeWanted] {
                    if (!self)
                        return;
                    self->decoded(url, renders, images, ok, path, fileWanted, largeWanted);
                },
                Qt::QueuedConnection);
        });
}

void CoverArtCache::decoded(const QString& url, const QList<Render>& renders, const QList<QImage>& images,
    bool ok, const QString& path, bool fileWanted, bool largeWanted)
{
    const QList<Render> waiting = inFlight_.take(url);
    if (!ok) {
        // Warned where it failed to decode. A local one isn't read again at
        // every paint; a fetched one is tried again when it's asked for.
        if (!path.isEmpty())
            unreadable_.insert(url);
        else {
            filesWanted_.remove(url);
            largeFilesWanted_.remove(url);
        }
        return;
    }
    for (int i = 0; i < renders.size(); ++i)
        store(url, renders.at(i), images.at(i));
    // The task wrote its files, or failed writing them: either way, what
    // was asked of them is answered.
    if (fileWanted)
        filesWanted_.remove(url);
    if (largeWanted)
        largeFilesWanted_.remove(url);
    // What was asked for while it ran: one more round for it, from the
    // bytes if they're still at hand, fetched again otherwise (a local
    // cover, read off its file again).
    QList<Render> leftover = waiting;
    for (const Render& render : renders)
        leftover.removeOne(render);
    if (leftover.isEmpty() && !filesWanted_.contains(url) && !largeFilesWanted_.contains(url)) {
        emit pixmapReady(url);
        return;
    }
    if (const QByteArray* bytes = sourceCache_.object(url))
        startDecode(url, leftover, *bytes, QString());
    else if (!path.isEmpty())
        startDecode(url, leftover, QByteArray(), path);
    else {
        inFlight_.insert(url, leftover);
        fetch(url, QUrl(url), kMaxRedirects, kMaxRetries);
    }
    // Last, so what's connected to it (the repaints) finds the pixmaps
    // there and the next round already on its way.
    emit pixmapReady(url);
}

QImage CoverArtCache::source(const QString& url) const
{
    if (const QString path = localPath(url); !path.isEmpty())
        return readScaled(path, 0);
    const QByteArray* bytes = sourceCache_.object(url);
    return bytes != nullptr ? QImage::fromData(*bytes) : QImage();
}

void CoverArtCache::request(const QString& url)
{
    if (url.isEmpty() || sourceCache_.contains(url) || inFlight_.contains(url) || !localPath(url).isEmpty())
        return;
    // No size asked for yet: only the fetched bytes are wanted.
    inFlight_.insert(url, { });
    fetch(url, QUrl(url), kMaxRedirects, kMaxRetries);
}

void CoverArtCache::store(const QString& url, const Render& render, const QImage& image)
{
    // The image was fitted to exactly this size off the UI thread; only
    // the pixmap of it, for painting, is made here.
    const QPixmap pixmap = QPixmap::fromImage(image);
    memoryCache_.insert(cacheKey(url, render), new QPixmap(pixmap), pixmapCost(pixmap));
}

void CoverArtCache::assignSource(const QString& sourceId, const QString& url)
{
    if (!url.isEmpty())
        sourceForUrl_.insert(url, sourceId);
}

void CoverArtCache::assignSource(const QString& sourceId, const QList<Track>& tracks)
{
    for (const Track& track : tracks) {
        assignSource(sourceId, track.coverUrl.value_or(QString()));
        if (track.album)
            assignSource(sourceId, track.album->coverUrl.value_or(QString()));
    }
}

QNetworkProxy CoverArtCache::proxyFor(const QUrl& url) const
{
    const QString sourceId = sourceForUrl_.value(url.toString());
    if (!sourceId.isEmpty() && proxyProvider_)
        return proxyProvider_(sourceId, url);
    return Net::systemProxy(url);
}

void CoverArtCache::fetch(const QString& url, const QUrl& requestUrl, int redirectsLeft, int retriesLeft)
{
    ++fetches_;
    QNetworkRequest request { requestUrl };
    request.setAttribute(QNetworkRequest::CacheLoadControlAttribute, QNetworkRequest::PreferCache);
    request.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::ManualRedirectPolicy);
    // A connection can hang with no error (a network that drops the packets):
    // the cover would be in flight, and not asked for again, until a restart.
    request.setTransferTimeout(timeoutMs_);
    QNetworkReply* reply = network_.get(request);
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, redirectsLeft, retriesLeft]() {
        reply->deleteLater();
        const QUrl redirect = reply->attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (redirect.isValid() && redirectsLeft > 0) {
            const QUrl next = reply->url().resolved(redirect);
            // The hop belongs to the same source, so it takes its route.
            const QString sourceId = sourceForUrl_.value(reply->url().toString());
            if (!sourceId.isEmpty())
                assignSource(sourceId, next.toString());
            fetch(url, next, redirectsLeft - 1, retriesLeft);
            return;
        }
        const bool failed = reply->error() != QNetworkReply::NoError;
        const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        // No answer, or the server's own trouble; a 404 would stay one.
        if (failed && retriesLeft > 0 && (status == 0 || status >= 500)) {
            // Still in flight: the sizes wait on. From the start, as its
            // source, and so its proxy, may have become known meanwhile.
            QTimer::singleShot(retryDelayMs_, this,
                [this, url, retriesLeft]() { fetch(url, QUrl(url), kMaxRedirects, retriesLeft - 1); });
            return;
        }
        const QList<Render> sizes = inFlight_.take(url);
        if (failed) {
            filesWanted_.remove(url);
            largeFilesWanted_.remove(url);
            qCWarning(lcCovers) << "fetching" << url << "failed:" << reply->errorString();
            return;
        }

        // Only the compressed bytes are kept, and they are decoded on the
        // pool: neither the memory they'd take decoded nor the decoding
        // belongs on the thread that paints.
        const QByteArray bytes = reply->readAll();
        sourceCache_.insert(url, new QByteArray(bytes), bytes.size());
        if (sizes.isEmpty() && !filesWanted_.contains(url) && !largeFilesWanted_.contains(url)) {
            // Nothing to make of it yet: request() only wanted it at hand.
            emit pixmapReady(url);
            return;
        }
        startDecode(url, sizes, bytes, QString());
    });
}

} // namespace Covers
