#include <QSignalSpy>
#include <QTest>

#include "AuthStates.h"
#include "CoverArtCache.h"
#include "FakeBackend.h"
#include "FakeUpstream.h"
#include "Messages.h"
#include "PlaybackController.h"
#include "Preloader.h"
#include "ProxyRouting.h"
#include "RpcClient.h"
#include "RpcMethods.h"
#include "SourceManager.h"
#include "SourceSession.h"
#include "TestSupport.h"
#include "TrackStates.h"

namespace Tests {

namespace {
const QString kSource = QStringLiteral("fake");
const QString kStation = QStringLiteral("station");

Track track(const QString& id)
{
    Track result;
    result.id = id;
    result.title = id;
    result.durationMs = 30000;
    return result;
}

QVector<Playback::QueueEntry> entries(const QStringList& ids)
{
    QVector<Playback::QueueEntry> result;
    for (const QString& id : ids)
        result.append({ kSource, track(id), false, { }, false, 999999 });
    return result;
}
}

class QueueEditingTest : public QObject {
    Q_OBJECT

    QStringList ids(bool inPlayOrder = false) const
    {
        QStringList result;
        if (inPlayOrder) {
            for (int i : playback_->playOrder())
                result.append(playback_->queue()[i].track.id);
        } else {
            for (const auto& entry : playback_->queue())
                result.append(entry.track.id);
        }
        return result;
    }

    quint64 uid(int index) const { return playback_->queue().at(index).uid; }

    void expectNewUid(int index, QSet<quint64>& seen) const
    {
        const quint64 value = uid(index);
        QVERIFY(value != 0);
        QVERIFY(value != 999999);
        QVERIFY(!seen.contains(value));
        seen.insert(value);
    }

    Track stream(const QString& name) const
    {
        Track result = track(upstream_->url(QLatin1Char('/') + name));
        result.title = name;
        return result;
    }

private slots:
    void initTestCase()
    {
        installFakeBackendManifest();
        Net::bypassProxyForLoopback();
    }

    void init()
    {
        qputenv("CLOUDMUS_FAKE_NETWORK", "1");
        upstream_ = std::make_unique<FakeUpstream>();
        sourceManager_ = std::make_unique<Rpc::SourceManager>();
        playback_ = std::make_unique<Playback::PlaybackController>(*sourceManager_);
        playback_->setVolume(0);
        playback_->setPreloadDepth(0, 0);
        playback_->setStreamRouteProvider([](const QString&) { return QNetworkProxy(QNetworkProxy::NoProxy); });
        session_ = std::make_unique<App::SourceSession>(
            *sourceManager_, *playback_, authStates_, trackStates_, coverArtCache_, messages_);
        if (QByteArray(QTest::currentTestFunction()) == "editsWhileAwaitingASourceKeepTheTarget") {
            sourceManager_->setDeferredIds({ kSource });
            sourceManager_->startAll();
            return;
        }
        QSignalSpy ready(session_.get(), &App::SourceSession::sourceReady);
        sourceManager_->startAll();
        QVERIFY(ready.wait(10000));
    }

    void cleanup()
    {
        for (Rpc::RpcClient* client : sourceManager_->clients())
            await(client->shutdown());
        session_.reset();
        playback_.reset();
        sourceManager_.reset();
        upstream_.reset();
    }

    void identitiesAreAssignedOnEveryEntryRoute()
    {
        QSet<quint64> seen;
        playback_->loadQueue(entries({ "a", "a" }), 0);
        expectNewUid(0, seen);
        expectNewUid(1, seen);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        playback_->insertQueueEntry({ kSource, track("b"), true }, playback_->playOrderHead());
        expectNewUid(1, seen);
        playback_->insertQueueEntry({ kSource, track("c"), true }, -1);
        expectNewUid(3, seen);

        QVector<Playback::QueueEntry> updated = entries({ "a", "a", "d" });
        updated[0].track.title = QStringLiteral("fresh");
        const quint64 current = uid(0);
        const quint64 duplicate = uid(2);
        playback_->replaceQueue(updated);
        QCOMPARE(ids(), (QStringList { "a", "b", "a", "c", "d" }));
        QCOMPARE(uid(0), current);
        QCOMPARE(uid(2), duplicate);
        QCOMPARE(playback_->queue()[0].track.title, QStringLiteral("fresh"));
        expectNewUid(4, seen);

        playback_->loadRadioQueue(kSource, kStation, entries({ "a", "b" }), 0);
        expectNewUid(0, seen);
        expectNewUid(1, seen);
        playback_->handleTracksAdded(kSource, { kStation, { track("c") }, false });
        expectNewUid(2, seen);
        QTRY_VERIFY(!playback_->isStarting() && playback_->hasCurrentTrack());
        playback_->handleTracksAdded(kSource, { kStation, { track("d") }, true });
        QCOMPARE(ids(), (QStringList { "a", "d" }));
        expectNewUid(1, seen);
        auto input = entries({ "local" }).first();
        input.localInput = QStringLiteral("file:///queue-editing-test.wav");
        playback_->insertQueueEntry(input, playback_->playOrderHead(), /*playImmediately=*/true);
        expectNewUid(1, seen);
    }

    void editsOnBothSidesKeepNavigationAndRepeatAll()
    {
        playback_->loadQueue(entries({ "a", "b", "c", "d", "e", "f" }), 2);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        const quint64 current = uid(2);
        const quint64 b = uid(1);
        const quint64 f = uid(5);
        QSignalSpy queueChanged(playback_.get(), &Playback::PlaybackController::queueChanged);

        QVERIFY(playback_->removeFromQueue(uid(0)));
        QVERIFY(playback_->removeFromQueue(uid(2)));
        QCOMPARE(uid(playback_->currentIndex()), current);
        QVERIFY(playback_->moveInQueue(f, b));
        QVERIFY(playback_->moveInQueue(b, 0));
        QCOMPARE(ids(true), (QStringList { "f", "c", "e", "b" }));
        QCOMPARE(uid(playback_->currentIndex()), current);
        QCOMPARE(queueChanged.count(), 4);

        playback_->next();
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("e"));
        playback_->previous();
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("c"));
        playback_->setRepeatMode(Playback::RepeatMode::All);
        playback_->previous();
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("f"));
        playback_->previous();
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("b"));
        playback_->next();
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("f"));
    }

    void shuffledEditsChangePlayOrderAndKeepThePhysicalList()
    {
        playback_->loadQueue(entries({ "a", "b", "c", "d" }), 0);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QSignalSpy queueChanged(playback_.get(), &Playback::PlaybackController::queueChanged);
        QSignalSpy orderChanged(playback_.get(), &Playback::PlaybackController::playOrderChanged);
        playback_->setShuffle(true);
        QCOMPARE(orderChanged.count(), 1);

        QVERIFY(playback_->moveInQueue(uid(2), uid(0)));
        QVERIFY(playback_->moveInQueue(uid(1), 0));
        QVERIFY(playback_->moveInQueue(uid(3), uid(1)));
        QCOMPARE(queueChanged.count(), 0);
        QCOMPARE(ids(), (QStringList { "a", "b", "c", "d" }));
        QCOMPARE(ids(true), (QStringList { "c", "a", "d", "b" }));
        QVERIFY(playback_->removeFromQueue(uid(3)));
        QCOMPARE(queueChanged.count(), 1);
        QCOMPARE(ids(true), (QStringList { "c", "a", "b" }));

        playback_->previous();
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("c"));
        playback_->next();
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("a"));
        playback_->replaceQueue(entries({ "a", "d", "b", "c", "e" }));
        QCOMPARE(ids(true), (QStringList { "c", "a", "b", "e" }));
        playback_->playAt(playback_->playOrder().last());
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("e"));

        playback_->setRepeatMode(Playback::RepeatMode::All);
        orderChanged.clear();
        playback_->next();
        QCOMPARE(orderChanged.count(), 1);
        const QString first = ids(true).first();
        QVERIFY(first != QStringLiteral("e"));
        QTRY_COMPARE(playback_->currentTrack().id, first);
        playback_->setShuffle(false);
        QCOMPARE(orderChanged.count(), 2);
        QCOMPARE(ids(true), ids());
    }

    void refusesInvalidEditsAndAnnouncesTheLastRemoval()
    {
        playback_->loadQueue(entries({ "a", "b" }), 0);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QSignalSpy queueChanged(playback_.get(), &Playback::PlaybackController::queueChanged);
        QSignalSpy available(playback_.get(), &Playback::PlaybackController::queueAvailabilityChanged);
        QVERIFY(!playback_->removeFromQueue(0));
        QVERIFY(!playback_->moveInQueue(0, uid(0)));
        QVERIFY(!playback_->moveInQueue(uid(1), 999999));
        QVERIFY(!playback_->removeFromQueue(uid(0)));
        QVERIFY(!playback_->moveInQueue(uid(0), 0));
        QCOMPARE(queueChanged.count(), 0);

        playback_->stop();
        QVERIFY(playback_->removeFromQueue(uid(0)));
        QCOMPARE(available.count(), 0);
        QVERIFY(playback_->removeFromQueue(uid(0)));
        QCOMPARE(available.count(), 1);
        QCOMPARE(available.first().first().toBool(), false);
        QVERIFY(playback_->playOrder().isEmpty());
    }

    void editsDuringPlaybackPlayKeepBothPinnedEntries()
    {
        playback_->loadQueue(entries({ "a", "b", "c", "d", "e" }), 1);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        playback_->playAt(3);
        QVERIFY(playback_->isStarting());
        const quint64 current = uid(1);
        const quint64 starting = uid(3);
        QVERIFY(!playback_->removeFromQueue(starting));
        QVERIFY(!playback_->moveInQueue(starting, 0));
        QVERIFY(!playback_->removeFromQueue(current));
        QVERIFY(!playback_->moveInQueue(current, 0));
        QVERIFY(playback_->removeFromQueue(uid(0)));
        QVERIFY(playback_->moveInQueue(uid(3), current));
        QCOMPARE(uid(playback_->currentIndex()), current);
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("d"));
        QCOMPARE(uid(playback_->currentIndex()), starting);
        QCOMPARE(ids(), (QStringList { "e", "b", "c", "d" }));
    }

    void editsDuringReachabilityKeepTheStartingEntry()
    {
        playback_->setReachableCheck([this](QString sourceId) -> Rpc::Task<bool> {
            co_await Rpc::catalogListPlaylists(*sourceManager_->client(sourceId));
            co_return true;
        });
        playback_->loadQueue(entries({ "a", "b", "c" }), 1);
        QVERIFY(playback_->isStarting());
        const quint64 starting = uid(1);
        QVERIFY(!playback_->removeFromQueue(starting));
        QVERIFY(playback_->removeFromQueue(uid(0)));
        QVERIFY(playback_->moveInQueue(uid(1), starting));
        QTRY_COMPARE(playback_->currentIndex(), 1);
        QCOMPARE(uid(playback_->currentIndex()), starting);
    }

    void editsWhileAwaitingASourceKeepTheTarget()
    {
        playback_->loadRadioQueue(kSource, kStation, entries({ "a", "b", "c", "d" }), 2);
        QVERIFY(playback_->isStarting());
        const quint64 awaited = uid(2);
        QVERIFY(!playback_->removeFromQueue(awaited));
        QVERIFY(!playback_->moveInQueue(awaited, 0));
        QVERIFY(playback_->removeFromQueue(uid(0)));
        QVERIFY(playback_->moveInQueue(uid(0), 0));
        playback_->handleTracksAdded(kSource, { kStation, { track("b"), track("x") }, true });
        QCOMPARE(ids(), (QStringList { "c", "b", "x" }));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(uid(playback_->currentIndex()), awaited);
    }

    void playlistRefreshKeepsEditsAndMatchesDuplicates()
    {
        playback_->loadQueue(entries({ "a", "copy", "copy", "b", "old" }), 0);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        const quint64 survivingCopy = uid(2);
        QVERIFY(playback_->removeFromQueue(uid(1)));
        QVERIFY(playback_->moveInQueue(uid(2), uid(0)));
        playback_->insertQueueEntry({ kSource, track("extra"), true }, -1);

        auto refreshed = entries({ "new", "copy", "copy", "b", "a" });
        refreshed[1].track.title = QStringLiteral("first copy");
        refreshed[2].track.title = QStringLiteral("second copy");
        playback_->replaceQueue(refreshed);
        QCOMPARE(ids(), (QStringList { "b", "a", "copy", "extra", "new" }));
        QCOMPARE(uid(2), survivingCopy);
        QCOMPARE(playback_->queue()[2].track.title, QStringLiteral("second copy"));

        playback_->replaceQueue(entries({ "copy", "new", "b" }));
        QCOMPARE(ids(), (QStringList { "b", "a", "copy", "extra", "new" }));
        QCOMPARE(uid(2), survivingCopy);

        playback_->loadQueue(refreshed, 4);
        playback_->replaceQueue(entries({ "a", "copy", "copy", "b", "new" }));
        QCOMPARE(ids(), (QStringList { "a", "copy", "copy", "b", "new" }));
    }

    void moveToPlayNextWorksOnBothSidesOfTheHead_data()
    {
        QTest::addColumn<bool>("shuffle");
        QTest::newRow("in-order") << false;
        QTest::newRow("shuffled") << true;
    }

    void moveToPlayNextWorksOnBothSidesOfTheHead()
    {
        QFETCH(bool, shuffle);
        playback_->setShuffle(shuffle);
        playback_->loadQueue(entries({ "a", "b", "c", "d", "e" }), 2);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        // Establish the head away from both ends even in a shuffled queue.
        playback_->playAt(playback_->playOrder()[2]);
        QTRY_COMPARE(playback_->currentIndex(), playback_->playOrder()[2]);

        const quint64 head = uid(playback_->currentIndex());
        const quint64 first = uid(playback_->playOrder().first());
        const quint64 last = uid(playback_->playOrder().last());
        const QStringList storage = ids();
        QVERIFY(!playback_->moveToPlayNext(head));
        QVERIFY(playback_->moveToPlayNext(first));
        QCOMPARE(uid(playback_->neighborIndex(1)), first);
        QVERIFY(playback_->moveToPlayNext(last));
        QCOMPARE(uid(playback_->neighborIndex(1)), last);
        QCOMPARE(uid(playback_->currentIndex()), head);
        if (shuffle)
            QCOMPARE(ids(), storage);
    }

    void radioMoveIsPhysicalAndStationCannotRestoreARemovedTrack()
    {
        playback_->setShuffle(true);
        playback_->loadRadioQueue(kSource, kStation, entries({ "a", "b", "c", "d" }), 1);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        const quint64 moved = uid(3);
        QSignalSpy orderChanged(playback_.get(), &Playback::PlaybackController::playOrderChanged);
        QSignalSpy deferred(playback_.get(), &Playback::PlaybackController::feedbackDeferred);
        playback_->setFeedbackHold([](const QString&) { return true; });
        QVERIFY(playback_->removeFromQueue(uid(0)));
        QVERIFY(playback_->removeFromQueue(uid(1)));
        QVERIFY(playback_->moveInQueue(moved, uid(0)));
        QCOMPARE(ids(true), (QStringList { "d", "b" }));
        QCOMPARE(orderChanged.count(), 0);
        QCOMPARE(deferred.count(), 0);
        QCOMPARE(playback_->currentIndex(), 1);
        QVERIFY(playback_->moveInQueue(moved, 0));
        QVERIFY(playback_->queue()[1].userQueued);
        playback_->handleTracksAdded(kSource, { kStation, { track("c"), track("x") }, false });
        QCOMPARE(ids(), (QStringList { "b", "d", "x" }));
        playback_->handleTracksAdded(kSource, { kStation, { track("c"), track("d"), track("y") }, true });
        QCOMPARE(ids(), (QStringList { "b", "d", "y" }));
        QCOMPARE(uid(1), moved);
        playback_->next();
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("d"));
        playback_->previous();
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("b"));

        playback_->loadRadioQueue(kSource, kStation, entries({ "b" }), 0);
        playback_->handleTracksAdded(kSource, { kStation, { track("c") }, false });
        QCOMPARE(ids(), (QStringList { "b", "c" }));
    }

    void offlineRadioTopUpAssignsAnIdentityAndHonorsRemovals()
    {
        upstream_->bodies.insert(QStringLiteral("/a"), FakeUpstream::silence(30));
        upstream_->bodies.insert(QStringLiteral("/b"), FakeUpstream::silence(30));
        upstream_->bodies.insert(QStringLiteral("/c"), FakeUpstream::silence(30));
        const Track a = stream("a");
        const Track b = stream("b");
        const Track c = stream("c");
        playback_->setPreloadDepth(2, 0);
        playback_->loadQueue(kSource, { a, b, c }, 0);
        QSet<quint64> seen;
        for (int i = 0; i < 3; ++i)
            expectNewUid(i, seen);
        QTRY_VERIFY(playback_->preloader().isCached(kSource, c.id));
        playback_->startRadio(kSource, { }, { a, b });
        QTRY_VERIFY(playback_->isPlaying());
        expectNewUid(0, seen);
        expectNewUid(1, seen);

        QVERIFY(playback_->removeFromQueue(uid(1)));
        playback_->setOfflineRadioProvider([b, c](const QString&, int) { return QList<Track> { b, c }; });
        playback_->next();
        QTRY_COMPARE(playback_->currentTrack().id, c.id);
        QCOMPARE(ids(), (QStringList { a.id, c.id }));
        expectNewUid(1, seen);
    }

    void editingReplacesThePreparedNextTrack_data()
    {
        QTest::addColumn<bool>("remove");
        QTest::newRow("remove then finish") << true;
        QTest::newRow("move then skip") << false;
    }

    void editingReplacesThePreparedNextTrack()
    {
        QFETCH(bool, remove);
        for (const QString& name : { QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c") })
            upstream_->bodies.insert(QLatin1Char('/') + name, FakeUpstream::silence(30));
        const Track a = stream("a");
        const Track b = stream("b");
        const Track c = stream("c");
        playback_->setPreloadDepth(2, 0);
        playback_->loadQueue(kSource, { a, b, c }, 0);
        QTRY_VERIFY(playback_->isPlaying());
        QTRY_VERIFY(playback_->preloader().isCached(kSource, c.id));
        QSignalSpy changed(playback_.get(), &Playback::PlaybackController::trackChanged);
        if (remove) {
            QVERIFY(playback_->removeFromQueue(uid(1)));
            playback_->seek(29800);
        } else {
            QVERIFY(playback_->moveInQueue(uid(1), 0));
            playback_->next();
        }
        QTRY_COMPARE(playback_->currentTrack().id, c.id);
        QTRY_VERIFY(playback_->isPlaying());
        QCOMPARE(changed.count(), 1);
    }

private:
    Rpc::AuthStates authStates_;
    Library::TrackStates trackStates_;
    Covers::CoverArtCache coverArtCache_;
    ViewModel::Messages messages_;
    std::unique_ptr<FakeUpstream> upstream_;
    std::unique_ptr<Rpc::SourceManager> sourceManager_;
    std::unique_ptr<Playback::PlaybackController> playback_;
    std::unique_ptr<App::SourceSession> session_;
};

QObject* makeQueueEditingTest() { return new QueueEditingTest; }

} // namespace Tests

#include "QueueEditingTest.moc"
