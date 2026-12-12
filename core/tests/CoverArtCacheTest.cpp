#include <QBuffer>
#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QNetworkDiskCache>
#include <QRandomGenerator>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>

#include <limits>

#include "CoverArtCache.h"
#include "CoverPicture.h"
#include "DiskSpace.h"
#include "FakeUpstream.h"

namespace Tests {

namespace {

QImage plain(int width, int height)
{
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(Qt::darkCyan);
    return image;
}

// A cover as a data: URL: fetched over the "network" without one.
QString dataUrl(const QImage& image)
{
    QBuffer png;
    png.open(QIODevice::WriteOnly);
    image.save(&png, "PNG");
    return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.data().toBase64());
}

// Pixels that don't compress: a PNG about as big as its own pixels, so a
// few known covers fill a cache limited by bytes.
QImage noisy(int side, quint32 seed)
{
    QImage image(side, side, QImage::Format_RGB32);
    QRandomGenerator random(seed);
    for (int y = 0; y < side; ++y)
        for (int x = 0; x < side; ++x)
            image.setPixel(x, y, random.generate() | 0xff000000);
    return image;
}

// Where localFile() writes the covers it fetches.
QString filesDir()
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/cloudmus/cover-files");
}

} // namespace

class CoverArtCacheTest : public QObject {
    Q_OBJECT

private:
    // The key the cover of `size` is cached under, fitted over its blur.
    QString blurredKey(Covers::CoverArtCache& covers, const QString& url, QSize size)
    {
        return covers.cacheKey(url, { size, Covers::CoverArtCache::Fit::Blurred });
    }

private slots:
    // A wide cover in a square: all of it, centered, over its own dimmed blur.
    void aCoverOfAnotherShapeIsFittedWhole()
    {
        QImage wide = plain(200, 100);
        for (int y = 0; y < wide.height(); ++y) {
            for (int x = 0; x < 20; ++x)
                wide.setPixelColor(x, y, Qt::red);
        }
        for (const qreal renderScale : { 1.0, 0.5 }) {
            const QImage fitted = Covers::fitCover(wide, QSize(100, 100), &Covers::gaussianBlur, renderScale);
            QCOMPARE(fitted.size(), QSize(100, 100));
            // The side a crop would have lost.
            QCOMPARE(fitted.pixelColor(2, 50), QColor(Qt::red));
            QCOMPARE(fitted.pixelColor(50, 50), QColor(Qt::darkCyan));
            // Above it, the blur: opaque and darker.
            const QColor above = fitted.pixelColor(50, 5);
            QCOMPARE(above.alpha(), 255);
            QVERIFY(above.green() > 0 && above.green() < QColor(Qt::darkCyan).green());
        }
    }

    void aCropFillsTheSquareWithTheCenterPixels()
    {
        QImage wide = plain(8, 4);
        for (int y = 0; y < 4; ++y) {
            for (int x = 0; x < 8; ++x)
                wide.setPixelColor(x, y, x < 2 ? Qt::red : x < 6 ? Qt::darkCyan : Qt::yellow);
        }
        wide.setPixelColor(2, 0, Qt::green);
        wide.setPixelColor(5, 3, Qt::blue);
        const QImage crop = Covers::cropCover(wide, QSize(4, 4));
        QCOMPARE(crop.size(), QSize(4, 4));
        QCOMPARE(crop.pixelColor(0, 0), QColor(Qt::green));
        QCOMPARE(crop.pixelColor(3, 3), QColor(Qt::blue));
        QCOMPARE(crop.pixelColor(0, 3), QColor(Qt::darkCyan));
        QCOMPARE(crop.pixelColor(3, 0), QColor(Qt::darkCyan));
    }

    // The placeholder is generated once per seed and size and then served
    // from the shared cache: the same image again (its cacheKey says so,
    // not a lookalike), another seed its own picture.
    void coverPlaceholderIsCachedPerSeed()
    {
        const QSize size(64, 48);
        const QImage first = Covers::coverPlaceholder(QStringLiteral("placeholder seed one"), size);
        QCOMPARE(first.size(), size);
        const QImage again = Covers::coverPlaceholder(QStringLiteral("placeholder seed one"), size);
        QCOMPARE(again.cacheKey(), first.cacheKey());
        const QImage other = Covers::coverPlaceholder(QStringLiteral("placeholder seed two"), size);
        QVERIFY(other.cacheKey() != first.cacheKey());
    }

    // Drawn small and scaled up, a placeholder still looks like the full
    // render of its art: the two differ by less than the grain on top.
    void coverPlaceholderLooksLikeTheFullRender()
    {
        const QString seed = QStringLiteral("placeholder looks");
        const QSize size(224, 224);
        const QImage placeholder = Covers::coverPlaceholder(seed, size);
        const QImage full = Covers::meshAuraImage(seed, size, &Covers::gaussianBlur);
        QCOMPARE(placeholder.size(), size);
        int worst = 0;
        for (int y = 0; y < size.height(); ++y) {
            for (int x = 0; x < size.width(); ++x) {
                const QRgb a = placeholder.pixel(x, y);
                const QRgb b = full.pixel(x, y);
                QCOMPARE(qAlpha(a), 255);
                worst = qMax(
                    worst, qMax(qAbs(qRed(a) - qRed(b)), qMax(qAbs(qGreen(a) - qGreen(b)), qAbs(qBlue(a) - qBlue(b)))));
            }
        }
        // The grain is ±7.
        QVERIFY2(worst <= 12, qPrintable(QString::number(worst)));
    }

    // A screen-sized aura is drawn small and scaled up, edge fade included:
    // still the size asked for, and close to the full render's edges.
    void largeAuraKeepsItsSizeAndLooks()
    {
        QCOMPARE(Covers::meshAuraRenderScale(QSize(300, 200)), 1.0);
        const QSize size(1600, 900);
        const qreal scale = Covers::meshAuraRenderScale(size);
        QVERIFY(scale < 1.0);
        const QImage fast = Covers::meshAuraImage(QStringLiteral("large aura"), size, &Covers::gaussianBlur, scale);
        QCOMPARE(fast.size(), size);

        const QColor color(20, 30, 40);
        const QImage full = Covers::meshAuraEdgeFade(size, color, &Covers::gaussianBlur);
        const QImage small
            = Covers::meshAuraEdgeFade(size, color, &Covers::gaussianBlur, Covers::meshAuraBlurRadius(), scale);
        QCOMPARE(small.size(), size);
        for (const QPoint p : { QPoint(0, 0), QPoint(800, 2), QPoint(5, 450), QPoint(800, 450) })
            QVERIFY(qAbs(qAlpha(small.pixel(p)) - qAlpha(full.pixel(p))) <= 12);
    }

    // A local cover is the file it's in: nothing is fetched, copied or kept.
    void aLocalCoverIsItsOwnFile()
    {
        QTemporaryDir dir;
        const QString picture = dir.filePath(QStringLiteral("cover.png"));
        QVERIFY(plain(800, 600).save(picture));
        const QString url = QUrl::fromLocalFile(picture).toString();
        QDir(filesDir()).removeRecursively();

        Covers::CoverArtCache covers;
        QSignalSpy ready(&covers, &Covers::CoverArtCache::pixmapReady);
        QCOMPARE(covers.localFile(url), picture);
        covers.request(url);
        QCOMPARE(covers.source(url).size(), QSize(800, 600));
        QVERIFY(!ready.wait(300));
        QVERIFY(!QDir(filesDir()).exists() || QDir(filesDir()).isEmpty());

        // Painted: read off the disk, on a worker. (The pixmap itself needs
        // a QGuiApplication, which these tests don't have.)
        QVERIFY(covers.pixmap(url, QSize(64, 64)).isNull());
        QVERIFY(ready.wait(5000));
        QCOMPARE(ready.last().constFirst().toString(), url);
    }

    // One from the internet too large to keep in memory (a service's own
    // full-size art) still gets its file once it's come, and smaller.
    void aHugeFetchedCoverStillGetsItsFile()
    {
        QBuffer png;
        png.open(QIODevice::WriteOnly);
        QVERIFY(plain(3200, 3000).save(&png, "PNG"));
        const QString url = QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.data().toBase64());

        Covers::CoverArtCache covers;
        QSignalSpy ready(&covers, &Covers::CoverArtCache::pixmapReady);
        QVERIFY(covers.localFile(url).isEmpty());
        QVERIFY(ready.wait(5000));
        const QString file = covers.localFile(url);
        QVERIFY(!file.isEmpty());
        const QImage written(file);
        QCOMPARE(written.width(), 1024);
        QCOMPARE(written.height(), 960);
        QVERIFY(covers.localFile(url, Covers::CoverArtCache::FileSize::Large).isEmpty());
        QVERIFY(ready.wait(5000));
        const auto large = covers.localFile(url, Covers::CoverArtCache::FileSize::Large);
        QVERIFY(!large.isEmpty());
        QCOMPARE(QImage(large).size(), QSize(1280, 1200));
        QFile::remove(file);
        QFile::remove(large);
    }

    // A second size of a cover already at hand is decoded from its bytes
    // again, not fetched again — and it comes by the same signal, not at
    // once.
    void aSecondSizeComesWithoutASecondLoad()
    {
        const QString url = dataUrl(plain(200, 200));

        Covers::CoverArtCache covers;
        QSignalSpy ready(&covers, &Covers::CoverArtCache::pixmapReady);
        QVERIFY(covers.pixmap(url, QSize(64, 64)).isNull());
        QVERIFY(ready.wait(5000));
        QVERIFY(covers.pixmap(url, QSize(320, 320)).isNull());
        QVERIFY(ready.wait(5000));
        QCOMPARE(covers.fetches_, 1);
        QVERIFY(covers.memoryCache_.contains(blurredKey(covers, url, QSize(64, 64))));
        QVERIFY(covers.memoryCache_.contains(blurredKey(covers, url, QSize(320, 320))));
    }

    // The fetched bytes are a cache like the rest: with the memory short
    // the oldest of them give way, and with room to spare they don't.
    void aSmallMemoryLimitEvictsTheOldestBytes()
    {
        const QString solid = dataUrl(plain(64, 64));
        QStringList urls;
        for (int i = 0; i < 6; ++i)
            urls.append(dataUrl(noisy(96, 1000 + i)));

        Covers::CoverArtCache small;
        small.setMemoryLimit(256 * 1024);
        QSignalSpy ready(&small, &Covers::CoverArtCache::pixmapReady);
        small.request(solid);
        QVERIFY(ready.wait(5000));
        QVERIFY(!small.source(solid).isNull());
        for (const QString& url : urls) {
            small.request(url);
            QVERIFY(ready.wait(5000));
        }
        QVERIFY(small.source(solid).isNull());

        Covers::CoverArtCache roomy;
        QSignalSpy readyToo(&roomy, &Covers::CoverArtCache::pixmapReady);
        roomy.request(solid);
        QVERIFY(readyToo.wait(5000));
        for (const QString& url : urls) {
            roomy.request(url);
            QVERIFY(readyToo.wait(5000));
        }
        QVERIFY(!roomy.source(solid).isNull());
    }

    // A size asked while its cover is being fetched waits with the sizes
    // already waiting: one load, and pixmapReady() names them both.
    void aSizeAskedWhileItsLoadingComesToo()
    {
        const QString url = dataUrl(plain(200, 200));

        Covers::CoverArtCache covers;
        QSignalSpy ready(&covers, &Covers::CoverArtCache::pixmapReady);
        QVERIFY(covers.pixmap(url, QSize(64, 64)).isNull());
        // The reply is still on its way: this joins the first size.
        QVERIFY(covers.pixmap(url, QSize(320, 320)).isNull());
        QVERIFY(ready.wait(5000));
        QCOMPARE(covers.fetches_, 1);
        QTRY_VERIFY(covers.memoryCache_.contains(blurredKey(covers, url, QSize(64, 64))));
        QTRY_VERIFY(covers.memoryCache_.contains(blurredKey(covers, url, QSize(320, 320))));
    }

    // A size asked while its cover is being decoded — a local one, big
    // enough that decoding it takes a while — is made in the round after
    // it, read off the file again; a local cover is never fetched at all.
    void aSizeAskedWhileItsDecodingComesToo()
    {
        QTemporaryDir dir;
        const QString picture = dir.filePath(QStringLiteral("cover.png"));
        QVERIFY(noisy(2000, 7).save(picture, "PNG"));
        const QString url = QUrl::fromLocalFile(picture).toString();

        Covers::CoverArtCache covers;
        QSignalSpy ready(&covers, &Covers::CoverArtCache::pixmapReady);
        QVERIFY(covers.pixmap(url, QSize(64, 64)).isNull());
        // Its read is under way on the pool by now, and still going.
        QTest::qWait(50);
        QVERIFY(covers.pixmap(url, QSize(320, 320)).isNull());
        QVERIFY(ready.wait(5000)); // the first size's round
        QTRY_VERIFY(covers.memoryCache_.contains(blurredKey(covers, url, QSize(64, 64))));
        QTRY_VERIFY(covers.memoryCache_.contains(blurredKey(covers, url, QSize(320, 320))));
        QCOMPARE(covers.fetches_, 0);
    }

    // Under the disk's reserve covers are a cache like any other: older ones
    // make way, a new one is still written — without files the mobile front
    // has no covers at all.
    void aShortDiskStillGetsCovers()
    {
        namespace Disk = Playback::DiskSpace;
        const auto restore = qScopeGuard([reserve = Disk::reserveBytes()]() { Disk::setReserveBytes(reserve); });
        QDir(filesDir()).removeRecursively();
        QVERIFY(QDir().mkpath(filesDir()));
        // Old covers, more than what's kept with the disk short.
        const QByteArray filler(1024 * 1024, 'x');
        for (int i = 0; i < 20; ++i) {
            QFile old(filesDir() + QStringLiteral("/old%1.jpg").arg(i));
            QVERIFY(old.open(QIODevice::WriteOnly));
            old.write(filler);
        }
        Disk::setReserveBytes(std::numeric_limits<qint64>::max() / 2);

        QBuffer png;
        png.open(QIODevice::WriteOnly);
        QVERIFY(plain(300, 300).save(&png, "PNG"));
        const QString url = QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.data().toBase64());
        Covers::CoverArtCache covers;
        QSignalSpy ready(&covers, &Covers::CoverArtCache::pixmapReady);
        QVERIFY(covers.localFile(url).isEmpty());
        QVERIFY(ready.wait(5000));
        const QString file = covers.localFile(url);
        QVERIFY(!file.isEmpty());
        QVERIFY(QFile::exists(file));
        QVERIFY(QDir(filesDir()).entryList(QDir::Files).size() < 20);
        QDir(filesDir()).removeRecursively();
    }

    // A connection that hangs is given up and the cover asked for again, by
    // its source's proxy if that has become known meanwhile.
    void aHungCoverIsFetchedAgain()
    {
        FakeUpstream upstream;
        const QString path = QStringLiteral("/%1.png").arg(QRandomGenerator::global()->generate());
        QBuffer png(&upstream.bodies[path]);
        QVERIFY(plain(64, 64).save(&png, "PNG"));
        upstream.wholeOnly.insert(path);
        upstream.held.insert(path);
        const QString url = upstream.url(path);

        Covers::CoverArtCache covers;
        covers.timeoutMs_ = 200;
        covers.retryDelayMs_ = 10;
        QStringList askedFor;
        covers.setProxyProvider([&askedFor](const QString& sourceId, const QUrl&) {
            askedFor.append(sourceId);
            return QNetworkProxy(QNetworkProxy::NoProxy);
        });
        QSignalSpy ready(&covers, &Covers::CoverArtCache::pixmapReady);
        QVERIFY(covers.pixmap(url, QSize(64, 64)).isNull());
        QTRY_COMPARE(upstream.requests.size(), 1);
        QVERIFY(askedFor.isEmpty());
        covers.assignSource(QStringLiteral("fake"), url);
        upstream.held.clear();
        QVERIFY(ready.wait(5000));
        QVERIFY(!covers.source(url).isNull());
        QCOMPARE(upstream.requests.size(), 2);
        QCOMPARE(askedFor, QStringList { QStringLiteral("fake") });
    }

    // It's tried a few times, then left until it's wanted again; one the
    // server doesn't have isn't tried again at all.
    void aCoverThatDoesntComeIsGivenUp()
    {
        FakeUpstream upstream;
        const QString hung = QStringLiteral("/hung-%1.png").arg(QRandomGenerator::global()->generate());
        const QString missing = QStringLiteral("/missing-%1.png").arg(QRandomGenerator::global()->generate());
        upstream.held.insert(hung);

        Covers::CoverArtCache covers;
        covers.timeoutMs_ = 100;
        covers.retryDelayMs_ = 10;
        covers.request(upstream.url(missing));
        QTRY_VERIFY(covers.inFlight_.isEmpty());
        QCOMPARE(covers.fetches_, 1);
        covers.request(upstream.url(hung));
        QTRY_VERIFY(covers.inFlight_.isEmpty());
        QCOMPARE(covers.fetches_, 4);
        covers.request(upstream.url(hung));
        QCOMPARE(covers.fetches_, 5);
    }

    // The one disk limit holds for the network cache's store and the
    // files' together: setDiskLimit() alone deletes nothing (it must not
    // walk the directory — it runs at a start), trimDisk() cuts the files
    // down to half of it, the newest kept, and leaves the rest of it to
    // the network cache.
    void theDiskLimitHoldsForBothStores()
    {
        QDir(filesDir()).removeRecursively(); // whatever another test or run left
        QVERIFY(QDir().mkpath(filesDir()));
        const qint64 limit = qint64(64) * 1024 * 1024;

        // Six sparse 16 MB files, one and a half of the limit together,
        // times set by hand — f0 the oldest, f5 the newest — so which are
        // kept isn't up to the clock.
        const QDateTime time(QDate(2026, 1, 1), QTime(0, 0));
        for (int i = 0; i < 6; ++i) {
            QFile file(filesDir() + QStringLiteral("/f%1.jpg").arg(i));
            QVERIFY(file.open(QIODevice::WriteOnly));
            QVERIFY(file.resize(qint64(16) * 1024 * 1024));
            QVERIFY(file.setFileTime(time.addDays(i), QFileDevice::FileModificationTime));
            file.close();
        }

        Covers::CoverArtCache covers;
        covers.setDiskLimit(limit);
        // Set alone deletes nothing.
        QCOMPARE(covers.filesBytes(), qint64(96) * 1024 * 1024);

        covers.trimDisk();
        // The files are cut down to half the limit, the newest kept.
        QCOMPARE(covers.filesBytes(), qint64(32) * 1024 * 1024);
        QVERIFY(QFile::exists(filesDir() + QStringLiteral("/f5.jpg")));
        QVERIFY(QFile::exists(filesDir() + QStringLiteral("/f4.jpg")));
        QVERIFY(!QFile::exists(filesDir() + QStringLiteral("/f3.jpg")));
        QVERIFY(!QFile::exists(filesDir() + QStringLiteral("/f0.jpg")));
        // The network cache's maximum and the files fit in the limit.
        QCOMPARE(covers.diskCache_->maximumCacheSize(), qint64(32) * 1024 * 1024);
        QVERIFY(covers.diskCache_->maximumCacheSize() + covers.filesBytes() <= limit);

        // No files (the desktop): the network cache has the whole limit.
        QDir(filesDir()).removeRecursively();
        covers.trimDisk();
        QCOMPARE(covers.diskCache_->maximumCacheSize(), limit);
    }
};

QObject* makeCoverArtCacheTest() { return new CoverArtCacheTest; }

} // namespace Tests

#include "CoverArtCacheTest.moc"
