#include <QBuffer>
#include <QDir>
#include <QFile>
#include <QImage>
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

namespace Tests {

namespace {

QImage plain(int width, int height)
{
    QImage image(width, height, QImage::Format_RGB32);
    image.fill(Qt::darkCyan);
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
};

QObject* makeCoverArtCacheTest() { return new CoverArtCacheTest; }

} // namespace Tests

#include "CoverArtCacheTest.moc"
