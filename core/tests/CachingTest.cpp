#include <QDateTime>
#include <QDir>
#include <QFile>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QStandardPaths>
#include <QTest>

#include <memory>

#include "AuthStates.h"
#include "Caching.h"
#include "CoverArtCache.h"
#include "DiskSpace.h"
#include "FakeBackend.h"
#include "FakeUpstream.h"
#include "Messages.h"
#include "PlaybackController.h"
#include "Preloader.h"
#include "ProxyRouting.h"
#include "RpcClient.h"
#include "Settings.h"
#include "SourceManager.h"
#include "SourceSession.h"
#include "TestSupport.h"
#include "TrackCache.h"
#include "TrackStates.h"

namespace Tests {

// ViewModel::Caching: the settings for the caches' room, what they take,
// and the disk space kept free. Tracks are FakeUpstream's streams, as in
// PreloadTest.
class CachingTest : public QObject {
    Q_OBJECT

private:
    using Caching = ViewModel::Caching;

    Track track(const QString& name) const
    {
        Track t;
        t.id = upstream_->url(QLatin1Char('/') + name);
        t.title = name;
        return t;
    }

    void play(const QStringList& names)
    {
        QList<Track> tracks;
        for (const QString& name : names)
            tracks.append(track(name));
        playback_->loadQueue(QStringLiteral("fake"), tracks, 0);
    }

    // Where CoverArtCache keeps the files localFile() writes.
    QString coversFilesDir() const
    {
        return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/cloudmus/cover-files");
    }

private slots:
    void initTestCase()
    {
        installFakeBackendManifest();
        Net::bypassProxyForLoopback();
    }

    void init()
    {
        // The defaults, whatever an earlier test or run left.
        settings_.setPreloadCacheMaxMb(1024);
        settings_.setCoversDiskMaxMb(int(Covers::CoverArtCache::kDefaultDiskBytes / (1024 * 1024)));
        settings_.setCoversMemoryMb(int(Covers::CoverArtCache::kDefaultMemoryBytes / (1024 * 1024)));
        upstream_ = std::make_unique<FakeUpstream>();
        upstream_->bodies.insert(QStringLiteral("/a"), FakeUpstream::silence(30));
        for (const char* name : { "b", "c", "d" })
            upstream_->bodies.insert(QLatin1Char('/') + QLatin1String(name), FakeUpstream::pattern(2 * 1024 * 1024));
        sourceManager_ = std::make_unique<Rpc::SourceManager>();
        playback_ = std::make_unique<Playback::PlaybackController>(*sourceManager_);
        playback_->setVolume(0);
        playback_->setStreamRouteProvider([](const QString&) { return QNetworkProxy(QNetworkProxy::NoProxy); });
        covers_ = std::make_unique<Covers::CoverArtCache>();
        caching_ = std::make_unique<Caching>(*playback_, *covers_, settings_);
        session_ = std::make_unique<App::SourceSession>(
            *sourceManager_, *playback_, authStates_, trackStates_, *covers_, messages_);
        QSignalSpy ready(session_.get(), &App::SourceSession::sourceReady);
        sourceManager_->startAll();
        QVERIFY(ready.wait(10000));
    }

    void cleanup()
    {
        for (Rpc::RpcClient* client : sourceManager_->clients())
            await(client->shutdown());
        caching_.reset();
        session_.reset();
        covers_.reset();
        playback_.reset();
        sourceManager_.reset();
        upstream_.reset();
    }

    // Applied at once, saved for the next run; the covers' memory is held
    // to its range, however it was set.
    void settingsApplyAndSurviveARestart()
    {
        QCOMPARE(caching_->tracksMaxMb(), 1024);
        QCOMPARE(caching_->coversDiskMaxMb(), int(Covers::CoverArtCache::kDefaultDiskBytes / (1024 * 1024)));
        QCOMPARE(caching_->coversMemoryMb(), int(Covers::CoverArtCache::kDefaultMemoryBytes / (1024 * 1024)));
        QCOMPARE(covers_->memoryLimit(), Covers::CoverArtCache::kDefaultMemoryBytes);

        QSignalSpy changed(caching_.get(), &Caching::settingsChanged);
        caching_->setTracksMaxMb(64);
        caching_->setTracksMaxMb(64); // nothing new
        caching_->setCoversDiskMaxMb(300);
        caching_->setCoversMemoryMb(128);
        QCOMPARE(changed.size(), 3);
        QCOMPARE(settings_.preloadCacheMaxMb(), 64);
        QCOMPARE(playback_->trackCache().maxBytes(), qint64(64) * 1024 * 1024);
        QCOMPARE(settings_.coversDiskMaxMb(), 300);
        QCOMPARE(settings_.coversMemoryMb(), 128);
        QCOMPARE(covers_->memoryLimit(), qint64(128) * 1024 * 1024);

        // Under the minimum: brought up to it, and saved as that.
        caching_->setCoversMemoryMb(1);
        QCOMPARE(caching_->coversMemoryMb(), Caching::kMinCoversMemoryMb);
        QCOMPARE(covers_->memoryLimit(), qint64(Caching::kMinCoversMemoryMb) * 1024 * 1024);
        QCOMPARE(settings_.coversMemoryMb(), Caching::kMinCoversMemoryMb);

        // What's saved is what the next run starts with; one saved under
        // the minimum (a hand-edited config) is brought up to it too.
        settings_.setCoversMemoryMb(8);
        Caching again(*playback_, *covers_, settings_);
        QCOMPARE(again.tracksMaxMb(), 64);
        QCOMPARE(again.coversDiskMaxMb(), 300);
        QCOMPARE(again.coversMemoryMb(), Caching::kMinCoversMemoryMb);
        QCOMPARE(covers_->memoryLimit(), qint64(Caching::kMinCoversMemoryMb) * 1024 * 1024);
    }

    // The disk space kept free: saved, applied to everything that writes at
    // once, and the warning names it.
    void reserveIsAppliedAndWarnedOf()
    {
        namespace Disk = Playback::DiskSpace;
        const auto restore
            = qScopeGuard([]() { Disk::setReserveBytes(qint64(Disk::kDefaultReserveMb) * 1024 * 1024); });
        QCOMPARE(caching_->reserveMb(), Disk::kDefaultReserveMb);
        qint64 free = qint64(2000) * 1024 * 1024;
        QSignalSpy freeChanged(caching_.get(), &Caching::diskFreeChanged);
        playback_->trackCache().setFreeSpaceProvider([&]() { return free; });
        QVERIFY(caching_->spaceWarning().isEmpty());
        // What's free is shown as last looked at, and told when it moves enough.
        QCOMPARE(caching_->diskFreeBytes(), free);
        QCOMPARE(freeChanged.size(), 1);
        free += 1024 * 1024;
        playback_->trackCache().checkSpace();
        QCOMPARE(freeChanged.size(), 1);
        free = qint64(1900) * 1024 * 1024;
        playback_->trackCache().checkSpace();
        QCOMPARE(freeChanged.size(), 2);
        QCOMPARE(caching_->diskFreeBytes(), free);

        QSignalSpy changed(caching_.get(), &Caching::settingsChanged);
        QSignalSpy warning(caching_.get(), &Caching::spaceWarningChanged);
        caching_->setReserveMb(4096);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(settings_.diskReserveMb(), 4096);
        QCOMPARE(Disk::reserveBytes(), qint64(4096) * 1024 * 1024);
        QCOMPARE(playback_->trackCache().space(), Playback::TrackCache::Space::Low);
        QCOMPARE(warning.size(), 1);
        QVERIFY(caching_->spaceWarning().contains(QStringLiteral("4096")));

        caching_->setReserveMb(512);
        QCOMPARE(playback_->trackCache().space(), Playback::TrackCache::Space::Fine);
        QVERIFY(caching_->spaceWarning().isEmpty());

        // What the next run starts with.
        Disk::setReserveBytes(0);
        Caching again(*playback_, *covers_, settings_);
        QCOMPARE(again.reserveMb(), 512);
        QCOMPARE(Disk::reserveBytes(), qint64(512) * 1024 * 1024);
    }

    // What the tracks' cache holds, told as it changes, and cleared.
    void tracksCacheIsToldAndCleared()
    {
        // The preloader's window is what Preload applies in the app.
        playback_->setPreloadDepth(1, 1);
        play({ QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d") });
        QTRY_VERIFY(playback_->preloader().isCached(QStringLiteral("fake"), track(QStringLiteral("b")).id));
        // On to another queue: b and c are no longer wanted, just cached.
        play({ QStringLiteral("a"), QStringLiteral("d") });
        QTRY_VERIFY(playback_->preloader().isCached(QStringLiteral("fake"), track(QStringLiteral("a")).id));
        QTRY_VERIFY(playback_->preloader().isCached(QStringLiteral("fake"), track(QStringLiteral("d")).id));
        const qint64 before = caching_->tracksUsedBytes();
        QVERIFY(before >= 6 * 1024 * 1024);
        QCOMPARE(caching_->tracksUsedFraction(), double(before) / (1024.0 * 1024 * 1024));

        QSignalSpy used(caching_.get(), &Caching::tracksUsedChanged);
        caching_->clearTracks();
        QVERIFY(used.size() >= 1);
        QVERIFY(caching_->tracksUsedBytes() < before);
        QVERIFY(caching_->tracksUsedBytes() >= 2 * 1024 * 1024);

        caching_->setTracksMaxMb(0);
        QCOMPARE(caching_->tracksUsedFraction(), 0.0); // nothing set aside: nothing to fill
    }

    // The covers' room on the disk: looked at when asked, emptied and
    // told so by clearCovers().
    void coversUsageIsRefreshedAndCleared()
    {
        caching_->clearCovers(); // whatever another test or run left on the disk
        caching_->refreshUsage();
        QCOMPARE(caching_->coversDiskUsedBytes(), 0);

        QDir().mkpath(coversFilesDir());
        QFile file(coversFilesDir() + QStringLiteral("/a.jpg"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(64 * 1024, 'x'));
        file.close();

        // The walk runs when it's asked to, not on its own.
        QSignalSpy used(caching_.get(), &Caching::coversDiskUsedChanged);
        caching_->refreshUsage();
        QCOMPARE(caching_->coversDiskUsedBytes(), 64 * 1024);
        QCOMPARE(used.size(), 1);

        caching_->clearCovers();
        QCOMPARE(caching_->coversDiskUsedBytes(), 0);
        QCOMPARE(used.size(), 2);
    }

    // The covers' share of the disk set aside for them — 0 with none set
    // aside — and a limit changed by the user cuts the files to it and
    // looks at what's left again by itself.
    void coversShareFollowsTheLimit()
    {
        caching_->clearCovers(); // whatever another test or run left on the disk
        caching_->refreshUsage();
        QCOMPARE(caching_->coversDiskUsedBytes(), 0);

        QDir().mkpath(coversFilesDir());
        // a.jpg, and after it 24 sparse 1 MB files over the floor (16 MB),
        // so a smaller limit is seen to cut them. Times set by hand, a.jpg
        // the oldest, so which are the newest to keep is fixed.
        const QDateTime time(QDate(2026, 1, 1), QTime(0, 0));
        QFile file(coversFilesDir() + QStringLiteral("/a.jpg"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(QByteArray(64 * 1024, 'x'));
        file.flush(); // written out now, or the close would move the time set below
        QVERIFY(file.setFileTime(time, QFileDevice::FileModificationTime));
        file.close();
        caching_->refreshUsage();
        QCOMPARE(caching_->coversDiskUsedBytes(), 64 * 1024);
        QCOMPARE(caching_->coversDiskUsedFraction(),
            double(64 * 1024) / double(Covers::CoverArtCache::kDefaultDiskBytes));

        for (int i = 0; i < 24; ++i) {
            QFile more(coversFilesDir() + QStringLiteral("/f%1.jpg").arg(i));
            QVERIFY(more.open(QIODevice::WriteOnly));
            QVERIFY(more.resize(1024 * 1024));
            QVERIFY(more.setFileTime(time.addSecs(i + 1), QFileDevice::FileModificationTime));
            more.close();
        }
        caching_->refreshUsage();
        QCOMPARE(caching_->coversDiskUsedBytes(), qint64(24) * 1024 * 1024 + 64 * 1024);

        // The user's own change: the files are cut down to half of the new
        // limit, and the usage is looked at again by itself.
        QSignalSpy used(caching_.get(), &Caching::coversDiskUsedChanged);
        caching_->setCoversDiskMaxMb(36);
        QCOMPARE(used.size(), 1);
        QCOMPARE(caching_->coversDiskUsedBytes(), qint64(18) * 1024 * 1024);
        QCOMPARE(caching_->coversDiskUsedFraction(), 0.5);

        // Nothing set aside: nothing to fill.
        caching_->setCoversDiskMaxMb(0);
        QCOMPARE(caching_->coversDiskUsedFraction(), 0.0);

        QDir(coversFilesDir()).removeRecursively();
    }

private:
    Config::Settings settings_;
    Rpc::AuthStates authStates_;
    Library::TrackStates trackStates_;
    ViewModel::Messages messages_;
    std::unique_ptr<FakeUpstream> upstream_;
    std::unique_ptr<Rpc::SourceManager> sourceManager_;
    std::unique_ptr<Playback::PlaybackController> playback_;
    std::unique_ptr<Covers::CoverArtCache> covers_;
    std::unique_ptr<Caching> caching_;
    std::unique_ptr<App::SourceSession> session_;
};

QObject* makeCachingTest() { return new CachingTest; }

} // namespace Tests

#include "CachingTest.moc"
