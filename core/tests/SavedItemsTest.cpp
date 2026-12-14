#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "Core.h"
#include "FakeBackend.h"
#include "RpcClient.h"
#include "TestSupport.h"

namespace Tests {

namespace {
using Kind = Library::SavedItems::Kind;
using Sidebar = ViewModel::SidebarModel;
const QString kSource = QStringLiteral("fake");
const SavedArtist kArtist { QStringLiteral("artist-1"), QStringLiteral("The Artist"),
    QStringLiteral("file:///artist.jpg") };

Playlist album()
{
    Playlist playlist { };
    playlist.id = QStringLiteral("album-1");
    playlist.title = QStringLiteral("The Album");
    playlist.kind = QStringLiteral("album");
    playlist.year = 2024;
    return playlist;
}
}

class SavedItemsTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { installFakeBackendManifest(); }

    void cleanup()
    {
        if (core_) {
            const QDir dir = QFileInfo(core_->settings().filePath()).absoluteDir();
            stop();
            QFile::remove(dir.filePath(QStringLiteral("saved-items.json")));
            QFile::remove(dir.filePath(QStringLiteral("outbox.json")));
        }
        qunsetenv("CLOUDMUS_FAKE_SAVED");
        qunsetenv("CLOUDMUS_FAKE_NO_CATALOG_PAGES");
        qunsetenv("CLOUDMUS_FAKE_OFFLINE_FILE");
    }

    void localAndRemoteKindsPersistIndependently_data()
    {
        QTest::addColumn<QByteArray>("capabilities");
        QTest::addColumn<bool>("remoteArtist");
        QTest::addColumn<bool>("remoteAlbum");
        QTest::newRow("local") << QByteArray() << false << false;
        QTest::newRow("artists") << QByteArray("artists") << true << false;
        QTest::newRow("albums") << QByteArray("albums") << false << true;
        QTest::newRow("both") << QByteArray("both") << true << true;
    }

    void localAndRemoteKindsPersistIndependently()
    {
        QFETCH(QByteArray, capabilities);
        QFETCH(bool, remoteArtist);
        QFETCH(bool, remoteAlbum);
        start(capabilities);
        QVERIFY(saved().canSave(kSource, Kind::Artist));
        QVERIFY(saved().canSave(kSource, Kind::Album));
        saved().setSaved(kSource, kArtist, true);
        saved().setSaved(kSource, album(), true);
        QVERIFY(artistSaved());
        QVERIFY(saved().isSaved(kSource, Kind::Album, album().id));
        sync();

        auto& model = core_->sources().model();
        const auto artistIndex = model.indexForSaved(Sidebar::Kind::SavedArtist, kSource, kArtist.id);
        const auto albumIndex = model.indexForSaved(Sidebar::Kind::SavedAlbum, kSource, album().id);
        QVERIFY(artistIndex.isValid());
        QVERIFY(albumIndex.isValid());
        QCOMPARE(artistIndex.data(Sidebar::CoverUrlRole).toString(), *kArtist.coverUrl);
        QCOMPARE(albumIndex.data(Sidebar::PlaylistDataRole).value<Playlist>().year, album().year);
        const auto artistGroup = Sidebar::nodeKey(artistIndex.parent());
        const auto albumGroup = Sidebar::nodeKey(albumIndex.parent());
        QCOMPARE(artistGroup, QStringLiteral("artists:fake"));
        QCOMPARE(albumGroup, QStringLiteral("albums:fake"));
        QVERIFY(Sidebar::expandedByDefault(artistGroup));
        core_->sources().setCollapsed(artistGroup, true);
        stop();
        core_ = std::make_unique<App::Core>();
        QVERIFY(artistSaved());
        QCOMPARE(saved().albums(kSource).first().year, album().year);
        QVERIFY(core_->sources().isCollapsed(artistGroup));

        core_->authStates().setSignedOut(kSource);
        QCOMPARE(artistSaved(), !remoteArtist);
        QCOMPARE(saved().isSaved(kSource, Kind::Album, album().id), !remoteAlbum);
        core_->sources().setCollapsed(artistGroup, false);
    }

    void cannotSaveWithoutThePageCapability()
    {
        qputenv("CLOUDMUS_FAKE_NO_CATALOG_PAGES", "1");
        start({ });
        QVERIFY(!saved().canSave(kSource, Kind::Artist));
        QVERIFY(!saved().canSave(kSource, Kind::Album));
        saved().setSaved(kSource, kArtist, true);
        saved().setSaved(kSource, album(), true);
        QVERIFY(!artistSaved());
        QVERIFY(saved().albums(kSource).isEmpty());
    }

    void refreshReadsTheServiceAndAListingErrorKeepsIt()
    {
        start("both");
        control({ { QStringLiteral("seed"), true } });
        refresh();
        QCOMPARE(saved().artists(kSource).first().name, QStringLiteral("The Artist"));
        QCOMPARE(saved().albums(kSource).first().id, album().id);
        control({ { QStringLiteral("rejectList"), true } });
        refresh();
        QVERIFY(artistSaved());
        QCOMPARE(saved().albums(kSource).size(), 1);
    }

    void aRejectedChangeRollsBackAndReportsIt()
    {
        start("both");
        control({ { QStringLiteral("rejectSave"), true } });
        QSignalSpy error(&core_->messages(), &ViewModel::Messages::posted);
        saved().setSaved(kSource, kArtist, true);
        QVERIFY(artistSaved());
        QTRY_VERIFY(!artistSaved());
        QCOMPARE(error.size(), 1);
    }

    void togglesForAnItemReachTheServiceInOrder()
    {
        start("both");
        for (bool savedState : { true, false, true }) {
            saved().setSaved(kSource, kArtist, savedState);
            QCOMPARE(artistSaved(), savedState);
        }
        const auto calls = [&] {
            return await(core_->sourceManager().client(kSource)->callRaw(QStringLiteral("fake.received"), { }, 5000))
                .value(QStringLiteral("calls"))
                .toArray();
        };
        QTRY_COMPARE(calls().size(), 3);
        const auto sent = calls();
        const auto savedParam = [&](int index) {
            return sent.at(index)
                .toObject()
                .value(QStringLiteral("params"))
                .toObject()
                .value(QStringLiteral("saved"))
                .toBool();
        };
        QVERIFY(savedParam(0));
        QVERIFY(!savedParam(1));
        QVERIFY(savedParam(2));
    }

    void anRpcThatFindsTheSourceOfflineIsQueued()
    {
        QTemporaryDir offlineDir;
        const auto offlineFile = offlineDir.filePath(QStringLiteral("offline"));
        qputenv("CLOUDMUS_FAKE_OFFLINE_FILE", offlineFile.toUtf8());
        start("both");
        QVERIFY(QFile(offlineFile).open(QIODevice::WriteOnly));
        saved().setSaved(kSource, kArtist, true);
        QTRY_COMPARE(core_->outbox().count(), 1);
        QVERIFY(artistSaved());
        QCOMPARE(core_->outbox().items().first().key, QStringLiteral("saved:artist:artist-1"));
    }

    void queuedChangesSurviveRestartAndAListingAndRollBackOnDrop()
    {
        start("both");
        core_->outbox().setOfflineProvider([](const QString&) { return true; });
        saved().setSaved(kSource, kArtist, true);
        QCOMPARE(core_->outbox().count(), 1);
        QVERIFY(artistSaved());
        refresh();
        QVERIFY(artistSaved());
        stop();
        QTemporaryDir offlineDir;
        const auto offlineFile = offlineDir.filePath(QStringLiteral("offline"));
        QVERIFY(QFile(offlineFile).open(QIODevice::WriteOnly));
        qputenv("CLOUDMUS_FAKE_OFFLINE_FILE", offlineFile.toUtf8());
        start("both");
        QVERIFY(artistSaved());
        QVERIFY(QFile::remove(offlineFile));
        core_->outbox().setOfflineProvider([](const QString&) { return true; });
        control({ { QStringLiteral("rejectSave"), true } });
        await(core_->outbox().flush(kSource));
        QCOMPARE(core_->outbox().count(), 0);
        QVERIFY(!artistSaved());
    }

    void deliveryUpdatesTheCacheAndLogoutCancelsPendingAndLateLists()
    {
        start("both");
        core_->outbox().setOfflineProvider([](const QString&) { return true; });
        saved().setSaved(kSource, kArtist, true);
        await(core_->outbox().flush(kSource));
        QVERIFY(artistSaved());
        QCOMPARE(core_->outbox().count(), 0);

        control({ { QStringLiteral("hold"), true } });
        refresh();
        saved().setSaved(kSource, kArtist, false);
        sync();
        control({ { QStringLiteral("release"), true } });
        QVERIFY(!artistSaved());

        control({ { QStringLiteral("seed"), true }, { QStringLiteral("hold"), true } });
        refresh();
        core_->outbox().setOfflineProvider([](const QString&) { return true; });
        saved().setSaved(kSource, kArtist, true);
        QCOMPARE(core_->outbox().count(), 1);
        core_->authStates().setSignedOut(kSource);
        control({ { QStringLiteral("release"), true } });
        QVERIFY(!artistSaved());
        QVERIFY(saved().albums(kSource).isEmpty());
        QCOMPARE(core_->outbox().count(), 0);
    }

private:
    void start(const QByteArray& capabilities)
    {
        qputenv("CLOUDMUS_FAKE_SAVED", capabilities);
        core_ = std::make_unique<App::Core>();
        QSignalSpy loaded(&core_->sources(), &ViewModel::Sources::playlistsLoaded);
        core_->sourceManager().startAll();
        QVERIFY(loaded.wait(10000));
        QVERIFY(core_->sourceManager().client(kSource));
        sync();
    }

    void stop()
    {
        for (auto* client : core_->sourceManager().clients())
            await(client->shutdown());
        core_.reset();
    }

    void refresh()
    {
        QSignalSpy loaded(&core_->sources(), &ViewModel::Sources::playlistsLoaded);
        core_->sources().refresh(kSource);
        QVERIFY(loaded.wait(10000));
        sync();
    }

    void sync() { await(core_->sourceManager().client(kSource)->callRaw(QStringLiteral("fake.received"), { }, 5000)); }

    void control(const QJsonObject& params)
    {
        await(core_->sourceManager().client(kSource)->callVoid(QStringLiteral("fake.savedControl"), params, 5000));
    }

    Library::SavedItems& saved() const { return core_->savedItems(); }
    bool artistSaved() const { return saved().isSaved(kSource, Kind::Artist, kArtist.id); }

    std::unique_ptr<App::Core> core_;
};

QObject* makeSavedItemsTest() { return new SavedItemsTest; }

} // namespace Tests

#include "SavedItemsTest.moc"
