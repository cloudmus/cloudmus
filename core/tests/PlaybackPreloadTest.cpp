#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QUrl>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>

#include <algorithm>
#include <optional>

#include "AuthStates.h"
#include "CoverArtCache.h"
#include "FakeBackend.h"
#include "FakeUpstream.h"
#include "HostMedia.h"
#include "Messages.h"
#include "PlaybackController.h"
#include "Preloader.h"
#include "ProxyRouting.h"
#include "RpcClient.h"
#include "SourceManager.h"
#include "SourceSession.h"
#include "TestSupport.h"
#include "TrackCache.h"
#include "TrackStates.h"

namespace Tests {

// PlaybackController and its Preloader together: what gets downloaded as a
// queue plays, and what the downloaded tracks change about playing it. The
// fake backend's tracks here are the streams FakeUpstream serves — a
// track's id is its URL.
class PlaybackPreloadTest : public QObject {
    Q_OBJECT

private:
    Track track(const QString& name) const
    {
        Track t;
        t.id = upstream_->url(QLatin1Char('/') + name);
        t.title = name;
        t.durationMs = 30000; // what FakeUpstream::silence(30) plays for
        return t;
    }

    bool cached(const QString& name) const
    {
        return playback_->preloader().isCached(QStringLiteral("fake"), track(name).id);
    }

    QStringList queueNames() const
    {
        QStringList names;
        for (const Playback::QueueEntry& entry : playback_->queue())
            names.append(entry.track.title);
        return names;
    }

private slots:
    void initTestCase()
    {
        installFakeBackendManifest();
        Net::bypassProxyForLoopback();
    }

    void init()
    {
        // Tests named aLocal... run against a source without a network.
        qputenv("CLOUDMUS_FAKE_NETWORK", QByteArray(QTest::currentTestFunction()).startsWith("aLocal") ? "0" : "1");
        if (QByteArray(QTest::currentTestFunction()) == "aLocalVolumeTrackPlaysAgainAfterReturning")
            qputenv("CLOUDMUS_FAKE_CHECK_FILES", "1");
        upstream_ = std::make_unique<FakeUpstream>();
        for (const char* name : { "a", "b", "c", "d" })
            upstream_->bodies.insert(QLatin1Char('/') + QLatin1String(name), FakeUpstream::silence(30));
        sourceManager_ = std::make_unique<Rpc::SourceManager>();
        playback_ = std::make_unique<Playback::PlaybackController>(*sourceManager_);
        playback_->setVolume(0);
        playback_->setStreamRouteProvider([](const QString&) { return QNetworkProxy(QNetworkProxy::NoProxy); });
        session_ = std::make_unique<App::SourceSession>(
            *sourceManager_, *playback_, authStates_, trackStates_, coverArtCache_, messages_);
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
        qunsetenv("CLOUDMUS_FAKE_CHECK_FILES");
    }

    void theNextTrackIsNotFetchedBeforeThePlayingOneIsThere()
    {
        upstream_->held.insert(QStringLiteral("/a"));
        playback_->loadQueue(QStringLiteral("fake"), { track(QStringLiteral("a")), track(QStringLiteral("b")) }, 0);
        QTRY_COMPARE(upstream_->requests, QStringList { QStringLiteral("/a@0") });
        QTest::qWait(200);
        QCOMPARE(upstream_->requests.size(), 1);

        upstream_->release(QStringLiteral("/a"));
        QTRY_VERIFY(cached(QStringLiteral("b")));
        QCOMPARE(upstream_->requests.mid(0, 2), (QStringList { QStringLiteral("/a@0"), QStringLiteral("/b@0") }));
    }

    void onlySoManyTracksAreFetchedAhead()
    {
        playback_->setPreloadDepth(1, 0);
        playback_->loadQueue(QStringLiteral("fake"),
            { track(QStringLiteral("a")), track(QStringLiteral("b")), track(QStringLiteral("c")) }, 0);
        QTRY_VERIFY(cached(QStringLiteral("b")));
        QTest::qWait(200);
        QVERIFY(!cached(QStringLiteral("c")));

        // More wanted: the rest follows.
        playback_->setPreloadDepth(2, 0);
        QTRY_VERIFY(cached(QStringLiteral("c")));
    }

    // What the window is told to whoever fetches more for it (covers): as
    // far ahead as the tracks themselves.
    void thePreloadWindowIsAnnouncedAsDeepAsTracksArePreloaded()
    {
        playback_->setPreloadDepth(2, 0);
        QSignalSpy window(playback_.get(), &Playback::PlaybackController::preloadWindowChanged);
        QSignalSpy changed(playback_.get(), &Playback::PlaybackController::trackChanged);
        playback_->loadQueue(QStringLiteral("fake"),
            { track(QStringLiteral("a")), track(QStringLiteral("b")), track(QStringLiteral("c")),
                track(QStringLiteral("d")) },
            0);
        const auto names = [&window]() {
            QStringList result;
            if (window.isEmpty())
                return result;
            for (const Playback::QueueEntry& entry : window.last().at(0).value<QVector<Playback::QueueEntry>>())
                result.append(entry.track.title);
            return result;
        };
        QTRY_COMPARE(names(), (QStringList { QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c") }));
        QTRY_COMPARE(changed.size(), 1);

        playback_->next();
        QTRY_COMPARE(names(), (QStringList { QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d") }));
    }

    // No round trip to the source: the track is announced before the
    // event loop has turned once.
    void aDownloadedTrackStartsWithoutAskingTheSource()
    {
        playback_->loadQueue(QStringLiteral("fake"), { track(QStringLiteral("a")), track(QStringLiteral("b")) }, 0);
        QTRY_VERIFY(cached(QStringLiteral("b")));
        QTRY_VERIFY(playback_->hasCurrentTrack());

        QSignalSpy changed(playback_.get(), &Playback::PlaybackController::trackChanged);
        playback_->next();
        QCOMPARE(changed.size(), 1);
        QCOMPARE(playback_->currentTrack().title, QStringLiteral("b"));
        QCOMPARE(upstream_->requests.count(QStringLiteral("/b@0")), 1);
    }

    // A start that takes too long says nothing about the file: it stays,
    // and plays without the source being asked for the track again.
    void aSlowStartKeepsTheDownloadedTrack()
    {
        playback_->loadQueue(QStringLiteral("fake"), { track(QStringLiteral("a")), track(QStringLiteral("b")) }, 0);
        QTRY_VERIFY(cached(QStringLiteral("b")));
        QTRY_VERIFY(playback_->isPlaying());

        playback_->setStartTimeout(0);
        playback_->next();
        playback_->setStartTimeout(10000); // the retry gets its time
        QTRY_VERIFY(playback_->isPlaying());
        QCOMPARE(playback_->currentTrack().title, QStringLiteral("b"));
        QVERIFY(cached(QStringLiteral("b")));
        QCOMPARE(upstream_->requests.count(QStringLiteral("/b@0")), 1);
    }

    // A downloaded file that can't be played is no use: it goes, and the
    // track is fetched anew.
    void aBrokenDownloadedTrackIsFetchedAgain()
    {
        playback_->loadQueue(QStringLiteral("fake"), { track(QStringLiteral("a")), track(QStringLiteral("b")) }, 0);
        QTRY_VERIFY(cached(QStringLiteral("b")));
        QTRY_VERIFY(playback_->isPlaying());
        QFile file(playback_->preloader().readyPath(QStringLiteral("fake"), track(QStringLiteral("b")).id));
        QVERIFY(file.open(QIODevice::WriteOnly | QIODevice::Truncate));
        file.write(QByteArray(4096, 'x'));
        file.close();

        playback_->next();
        QTRY_COMPARE(upstream_->requests.count(QStringLiteral("/b@0")), 2);
        QTRY_VERIFY(playback_->isPlaying());
        QCOMPARE(playback_->currentTrack().title, QStringLiteral("b"));
    }

    // Without an audio output every track fails at once (mpv even reports
    // it started first): rather than run through the queue, playback stops
    // on the track it was at, and the track stays.
    void withoutAnAudioOutputPlaybackStopsOnTheTrack()
    {
#ifdef Q_OS_WIN
        QSKIP("breaks the outputs mpv uses on Linux");
#endif
        // Points every output mpv tries (pipewire, pulse, alsa) nowhere.
        const std::pair<const char*, const char*> broken[] = { { "PIPEWIRE_REMOTE", "cloudmus-test-nowhere" },
            { "PULSE_SERVER", "unix:/nonexistent/cloudmus-test" }, { "ALSA_CONFIG_PATH", "/dev/null" } };
        QList<std::pair<const char*, std::optional<QByteArray>>> saved;
        for (const auto& [name, value] : broken) {
            saved.append({ name, qEnvironmentVariableIsSet(name) ? std::optional(qgetenv(name)) : std::nullopt });
            qputenv(name, value);
        }
        const auto restore = qScopeGuard([&]() {
            for (const auto& [name, value] : saved) {
                if (value)
                    qputenv(name, *value);
                else
                    qunsetenv(name);
            }
        });
        QSignalSpy failed(playback_.get(), &Playback::PlaybackController::failed);
        QSignalSpy errors(playback_.get(), &Playback::PlaybackController::errorOccurred);

        playback_->loadQueue(QStringLiteral("fake"),
            { track(QStringLiteral("a")), track(QStringLiteral("b")), track(QStringLiteral("c")) }, 0);
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 10000);
        QCOMPARE(failed.first().at(1).toString(), QStringLiteral("audio_output"));
        QTest::qWait(500);
        QCOMPARE(failed.size(), 1);
        QCOMPARE(errors.size(), 1);
        QCOMPARE(playback_->currentTrack().title, QStringLiteral("a"));
        QVERIFY(!playback_->isPlaying());
        QCOMPARE(upstream_->requests.count(QStringLiteral("/a@0")), 1);
    }

    // The source says a track can't be played: it is told and the next one
    // plays at once, not after the start timeout.
    void anUnavailableTrackIsSkipped()
    {
        Track gone;
        gone.id = QStringLiteral("gone");
        gone.title = QStringLiteral("gone");
        playback_->loadQueue(
            QStringLiteral("fake"), { track(QStringLiteral("a")), gone, track(QStringLiteral("c")) }, 0);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QSignalSpy unavailable(playback_.get(), &Playback::PlaybackController::trackUnavailable);
        QSignalSpy errors(playback_.get(), &Playback::PlaybackController::errorOccurred);

        playback_->next();
        QTRY_COMPARE(playback_->currentTrack().title, QStringLiteral("c"));
        QCOMPARE(unavailable.size(), 1);
        QCOMPARE(unavailable.first().at(1).toString(), QStringLiteral("gone"));
        QCOMPARE(errors.size(), 1);
    }

    // Each source is given the time its setting says for a track to start.
    void aTrackIsGivenItsSourcesStartTimeout()
    {
        QStringList asked;
        playback_->setStartTimeoutProvider([&asked](const QString& sourceId) {
            asked.append(sourceId);
            return 30000;
        });
        playback_->loadQueue(QStringLiteral("fake"), { track(QStringLiteral("a")), track(QStringLiteral("b")) }, 0);
        QTRY_VERIFY(playback_->isPlaying());
        QVERIFY(!asked.isEmpty());
        QCOMPARE(asked.first(), QStringLiteral("fake"));
        QCOMPARE(asked.count(QStringLiteral("fake")), asked.size());
    }

    // The source refuses this connection: playback stops on the track it
    // refused, and nothing more is asked of it ahead of time.
    void aBlockedSourceStopsPlayback()
    {
        Track refused;
        refused.id = QStringLiteral("blocked");
        refused.title = QStringLiteral("refused");
        QSignalSpy failed(playback_.get(), &Playback::PlaybackController::failed);
        QSignalSpy errors(playback_.get(), &Playback::PlaybackController::errorOccurred);
        QSignalSpy unavailable(playback_.get(), &Playback::PlaybackController::trackUnavailable);
        playback_->loadQueue(
            QStringLiteral("fake"), { track(QStringLiteral("a")), refused, track(QStringLiteral("c")) }, 0);
        // Found out while preloading: what plays goes on, the rest isn't asked.
        QTRY_VERIFY(playback_->preloader().isBlocked(QStringLiteral("fake")));
        QTRY_VERIFY(playback_->isPlaying());
        QTest::qWait(300);
        QVERIFY(!cached(QStringLiteral("c")));
        QCOMPARE(errors.size(), 0);

        playback_->next();
        QTRY_COMPARE(failed.size(), 1);
        QCOMPARE(failed.first().at(1).toString(), QStringLiteral("blocked"));
        QTest::qWait(500);
        QCOMPARE(playback_->currentTrack().title, QStringLiteral("refused"));
        QVERIFY(!playback_->isPlaying());
        QCOMPARE(errors.size(), 1);
        QCOMPARE(errors.first().first().toString(), QStringLiteral("verify that you're human"));
        QCOMPARE(unavailable.size(), 0); // the track itself is fine
        QVERIFY(!cached(QStringLiteral("c")));
    }

    // A stream from the source is its word that it serves again: what comes
    // after is preloaded as before.
    void aStreamLiftsTheBlock()
    {
        playback_->preloader().block(QStringLiteral("fake"), QStringLiteral("no"));
        playback_->loadQueue(QStringLiteral("fake"), { track(QStringLiteral("a")), track(QStringLiteral("b")) }, 0);
        QTRY_VERIFY(cached(QStringLiteral("b")));
        QVERIFY(!playback_->preloader().isBlocked(QStringLiteral("fake")));
    }

    // A source busy past the play's timeout still answers it, the stream
    // right behind: the play was given up, and its stream goes with it.
    void aStreamForAPlayThatTimedOutIsIgnored()
    {
        Track late;
        late.id = QStringLiteral("late");
        late.title = QStringLiteral("late");
        QSignalSpy failed(playback_.get(), &Playback::PlaybackController::failed);
        QSignalSpy resolved(playback_.get(), &Playback::PlaybackController::streamResolved);

        playback_->loadQueue(QStringLiteral("fake"), { late }, 0);
        QTRY_COMPARE_WITH_TIMEOUT(failed.size(), 1, 10000);
        QCOMPARE(failed.first().at(1).toString(), QStringLiteral("rejected"));
        QTest::qWait(1500); // the stream comes half a second after the timeout
        QVERIFY(resolved.isEmpty());
        QVERIFY(!playback_->hasCurrentTrack());
        QVERIFY(!playback_->isPlaying());
    }

    // No network: only a track that needs none is worth going on to.
    void withoutTheNetworkTheNextDownloadedTrackPlays()
    {
        Track offline;
        offline.id = QStringLiteral("offline");
        offline.title = QStringLiteral("offline");
        Track uncached;
        uncached.id = QStringLiteral("uncached");
        uncached.title = QStringLiteral("uncached");
        playback_->loadQueue(
            QStringLiteral("fake"), { track(QStringLiteral("a")), offline, uncached, track(QStringLiteral("d")) }, 0);
        QTRY_VERIFY(cached(QStringLiteral("d")));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QSignalSpy unavailable(playback_.get(), &Playback::PlaybackController::trackUnavailable);

        playback_->next();
        QTRY_COMPARE(playback_->currentTrack().title, QStringLiteral("d"));
        QCOMPARE(unavailable.size(), 0); // the track itself is fine
    }

    // The mark on the seek bar is how much of the track is downloaded —
    // not how far ahead of the playhead mpv happens to have read.
    void theSeekBarShowsHowMuchIsDownloaded()
    {
        QSignalSpy buffered(playback_.get(), &Playback::PlaybackController::bufferedChanged);
        const auto last = [&buffered]() { return buffered.isEmpty() ? -2 : buffered.last().first().toLongLong(); };
        // Half of it arrives, and then no more.
        upstream_->stallAfter.insert(QStringLiteral("/a"), upstream_->bodies.value(QStringLiteral("/a")).size() / 2);
        playback_->loadQueue(QStringLiteral("fake"), { track(QStringLiteral("a")) }, 0);
        QTRY_VERIFY2(last() > 14000 && last() < 16000, qPrintable(QString::number(last())));
        QTest::qWait(500); // it plays on meanwhile
        QVERIFY2(last() > 14000 && last() < 16000, qPrintable(QString::number(last())));

        // All of it there: the whole bar.
        playback_->loadQueue(QStringLiteral("fake"), { track(QStringLiteral("b")), track(QStringLiteral("c")) }, 0);
        QTRY_COMPARE(last(), qint64(30000));
        QTRY_VERIFY(cached(QStringLiteral("c")));
        QTest::qWait(300);
        QCOMPARE(last(), qint64(30000));

        // A track played from the cache has it from the start.
        buffered.clear();
        playback_->next();
        QCOMPARE(last(), qint64(30000));
        QTest::qWait(500);
        QCOMPARE(last(), qint64(30000));
    }

    // A source's own files take nothing of the preload depth and are not
    // fetched — only the next one is kept ready for a start without a gap.
    void aLocalSourcesNextTrackIsPreparedAndNoMoreIsPreloaded()
    {
        playback_->setPreloadDepth(3, 3);
        QList<Track> tracks;
        for (const char* name : { "a", "b", "c", "d", "e" }) {
            Track t;
            t.id = QStringLiteral("file:///music/%1.mp3").arg(QLatin1String(name));
            t.title = QLatin1String(name);
            tracks.append(t);
        }
        playback_->loadQueue(QStringLiteral("fake"), tracks, 0);
        QTRY_VERIFY(playback_->preloader().isLocal(QStringLiteral("fake"), tracks.at(1).id));
        QTRY_VERIFY(!playback_->preloader().readyPath(QStringLiteral("fake"), tracks.at(1).id).isEmpty());
        QTest::qWait(200);
        // Not the ones after it.
        QVERIFY(!playback_->preloader().isLocal(QStringLiteral("fake"), tracks.at(2).id));
        QCOMPARE(playback_->preloader().window().size(), 2);
        // Nothing was fetched from anywhere.
        QCOMPARE(upstream_->requests.size(), 0);
        QCOMPARE(playback_->trackCache().totalBytes(), qint64(0));
    }

    void aLocalVolumeEjectKeepsTheQueue_data()
    {
        QTest::addColumn<bool>("prepared");
        QTest::newRow("current") << false;
        QTest::newRow("prepared-next") << true;
    }

    void aLocalVolumeEjectKeepsTheQueue()
    {
        QFETCH(bool, prepared);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString root = dir.filePath(QStringLiteral("usb"));
        const QString other = dir.filePath(QStringLiteral("usb-other"));
        QVERIFY(QDir().mkpath(root));
        QVERIFY(QDir().mkpath(other));
        const auto fileTrack = [&](const QString& folder, Track& track) {
            QFile file(folder + QLatin1Char('/') + track.title + QStringLiteral(".wav"));
            track.id = QUrl::fromLocalFile(file.fileName()).toString();
            return file.open(QIODevice::WriteOnly) && file.write(FakeUpstream::silence(30)) > 0;
        };
        Track first = track(QStringLiteral("first"));
        Track second = track(QStringLiteral("second"));
        QVERIFY(fileTrack(prepared ? other : root, first));
        QVERIFY(fileTrack(prepared ? root : other, second));
        const QString currentFile = QUrl(first.id).toLocalFile();
#ifdef Q_OS_UNIX
        if (!prepared) {
            const QString link = dir.filePath(QStringLiteral("alias.wav"));
            QVERIFY(QFile::link(currentFile, link));
            first.id = QUrl::fromLocalFile(link).toString();
        }
#endif
        struct Media : Rpc::HostMedia {
            QString libraryPath() const override { return {}; }
            qint64 revision() const override { return 0; }
            void want(const QString&, bool) override {}
        } media;
        sourceManager_->setHostMedia(&media);
        const auto detach = qScopeGuard([&] { sourceManager_->setHostMedia(nullptr); });
        playback_->setOutput("null", 0);
        auto* audio = playback_->findChild<Playback::AudioPlayer*>();
        QVERIFY(audio);
        QSignalSpy queued(audio, &Playback::AudioPlayer::prepared);
        const QString fake = QStringLiteral("fake");
        playback_->loadQueue(fake, { first, second }, 0);
        QTRY_VERIFY(playback_->isPlaying());
        QTRY_COMPARE(queued.size(), 1);

#ifdef Q_OS_LINUX
        const auto readerOpen = [&] {
            const auto files = QDir(QStringLiteral("/proc/self/fd")).entryInfoList(QDir::Files | QDir::System);
            return std::any_of(files.cbegin(), files.cend(),
                [&](const QFileInfo& file) { return file.symLinkTarget() == currentFile; });
        };
        QTRY_VERIFY(readerOpen());
#endif
        const QString sibling = dir.filePath(QStringLiteral("us"));
        QVERIFY(QDir().mkpath(sibling));
        emit media.volumeLeaving(sibling); // a common prefix is not a parent
        QVERIFY(playback_->isPlaying());
        playback_->setEdges(1000, 5000);
        QSignalSpy halted(playback_.get(), &Playback::PlaybackController::halted);
        QSignalSpy changed(playback_.get(), &Playback::PlaybackController::trackChanged);
        emit media.volumeLeaving(root);
        QCOMPARE(halted.size(), 1);
        QVERIFY(!playback_->hasCurrentTrack());
        QCOMPARE(queueNames(), (QStringList {first.title, second.title}));
#ifdef Q_OS_LINUX
        QTRY_VERIFY_WITH_TIMEOUT(!readerOpen(), 1500);
#endif
        QTest::qWait(150);
        QCOMPARE(changed.size(), 0);
        QVERIFY(!playback_->isPlaying());
    }

    void aLocalVolumeTrackPlaysAgainAfterReturning()
    {
        QTemporaryDir dir;
        const QString fileName = dir.filePath(QStringLiteral("returning.wav"));
        Track song = track(QStringLiteral("returning"));
        song.id = QUrl::fromLocalFile(fileName).toString();
        const QString fake = QStringLiteral("fake");
        playback_->setOutput("null", 0);
        playback_->loadQueue(fake, { song }, 0);
        QTRY_VERIFY(playback_->isUnavailable(fake, song.id));
        QVERIFY(playback_->hasQueue());

        QFile file(fileName);
        QVERIFY(file.open(QIODevice::WriteOnly));
        const QByteArray sound = FakeUpstream::silence(30);
        QCOMPARE(file.write(sound), sound.size());
        file.close();
        QSignalSpy available(playback_.get(), &Playback::PlaybackController::trackAvailableAgain);
        playback_->playAt(0);
        QCOMPARE(available.size(), 1);
        QTRY_VERIFY(playback_->isPlaying());
        QVERIFY(!playback_->isUnavailable(fake, song.id));
        QCOMPARE(playback_->currentTrack().id, song.id);
    }

    // A skip makes a radio replace what's coming — after what's already
    // downloaded, which is there to be played.
    void aRadioReplacingItsUpcomingTracksKeepsTheDownloadedOnes()
    {
        playback_->setPreloadDepth(3, 2);
        playback_->startRadio(QStringLiteral("fake"), QStringLiteral("station"),
            { track(QStringLiteral("a")), track(QStringLiteral("b")), track(QStringLiteral("c")),
                track(QStringLiteral("d")) });
        QTRY_VERIFY(cached(QStringLiteral("c")));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QTest::qWait(200);
        QVERIFY(!cached(QStringLiteral("d"))); // a radio's own depth

        TracksAddedParams added;
        added.stationId = QStringLiteral("station");
        added.tracks = { track(QStringLiteral("b")), track(QStringLiteral("x")), track(QStringLiteral("y")) };
        added.replaceUpcoming = true;
        playback_->handleTracksAdded(QStringLiteral("fake"), added);
        QCOMPARE(queueNames(),
            (QStringList { QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("x"),
                QStringLiteral("y") }));
    }

    // However much of the queue the cache holds, a replacement lands no
    // further ahead than tracks are preloaded.
    void aRadioKeepsNoMoreDownloadedTracksThanItPreloads()
    {
        playback_->setPreloadDepth(3, 3);
        playback_->startRadio(QStringLiteral("fake"), QStringLiteral("station"),
            { track(QStringLiteral("a")), track(QStringLiteral("b")), track(QStringLiteral("c")),
                track(QStringLiteral("d")) });
        QTRY_VERIFY(cached(QStringLiteral("d")));
        QTRY_VERIFY(playback_->hasCurrentTrack());

        // Set lower since: b, c and d are all there, but only one is wanted.
        playback_->setPreloadDepth(3, 1);
        TracksAddedParams added;
        added.stationId = QStringLiteral("station");
        added.tracks = { track(QStringLiteral("x")) };
        added.replaceUpcoming = true;
        playback_->handleTracksAdded(QStringLiteral("fake"), added);
        QCOMPARE(queueNames(), (QStringList { QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("x") }));
    }

    // A radio's queue doesn't grow for ever: as it plays on, the oldest
    // played tracks go and the playing one stays.
    void aRadioQueueDropsItsOldestTracksPastTheLimit()
    {
        playback_->setPreloadDepth(0, 0);
        playback_->startRadio(QStringLiteral("fake"), QStringLiteral("station"),
            { track(QStringLiteral("a")), track(QStringLiteral("b")) });
        QTRY_VERIFY(playback_->hasCurrentTrack());

        TracksAddedParams added;
        added.stationId = QStringLiteral("station");
        for (int i = 0; i < Playback::PlaybackController::kMaxRadioQueue + 20; ++i)
            added.tracks.append(track(QStringLiteral("t%1").arg(i)));
        playback_->handleTracksAdded(QStringLiteral("fake"), added);
        // Nothing is played yet: nothing to drop.
        QCOMPARE(playback_->queue().size(), Playback::PlaybackController::kMaxRadioQueue + 22);

        // playAt(), not next(): a skip would make the fake station replace
        // what's upcoming.
        for (int step = 1; step <= 25; ++step) {
            playback_->playAt(playback_->currentIndex() + 1);
            const QString expected = step == 1 ? QStringLiteral("b") : QStringLiteral("t%1").arg(step - 2);
            QTRY_COMPARE(playback_->currentTrack().title, expected);
            QTest::qWait(300); // let it load: cutting a load short makes the player retry it
        }
        QCOMPARE(playback_->queue().size(), Playback::PlaybackController::kMaxRadioQueue);
        QCOMPARE(playback_->currentTrack().title, QStringLiteral("t23"));
        QCOMPARE(playback_->currentIndex(), 3);
    }

    // A radio replaces what's queued when the listener rejects the playing
    // track — Next. Picking another track of the queue, ahead or behind,
    // and going back are not that: the queue stays as it is.
    void onlyNextMakesARadioReplaceItsQueue()
    {
        playback_->setPreloadDepth(0, 0); // nothing downloaded ahead to be kept for that reason
        const QStringList queued { QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("d") };
        playback_->startRadio(QStringLiteral("fake"), QStringLiteral("station"),
            { track(QStringLiteral("a")), track(QStringLiteral("b")), track(QStringLiteral("c")),
                track(QStringLiteral("d")) });
        QTRY_VERIFY(playback_->hasCurrentTrack());

        playback_->playAt(2);
        QTRY_COMPARE(playback_->currentIndex(), 2);
        playback_->previous();
        QTRY_COMPARE(playback_->currentIndex(), 1);
        playback_->playAt(0);
        QTRY_COMPARE(playback_->currentIndex(), 0);
        QTest::qWait(300); // time for a replacement to arrive, had one been asked for
        QCOMPARE(queueNames(), queued);

        // "Not this": the station's new pick replaces what was queued after
        // b, which comes next. c is in the cache (it played a moment ago),
        // but nothing is preloaded ahead here, so it isn't held on to.
        playback_->next();
        QTRY_COMPARE(
            queueNames(), (QStringList { QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("after-skip-1") }));
        QCOMPARE(playback_->currentIndex(), 1);
    }

    // The station tops the queue up by what's left of it here, which the
    // feedback of each track says: picking the last track brings more.
    void aRadioTellsItsStationHowMuchIsLeftQueued()
    {
        playback_->setPreloadDepth(0, 0);
        playback_->startRadio(QStringLiteral("fake"), QStringLiteral("station"),
            { track(QStringLiteral("a")), track(QStringLiteral("b")), track(QStringLiteral("c")) });
        QTRY_VERIFY(playback_->hasCurrentTrack());

        playback_->playAt(1);
        QTRY_COMPARE(playback_->currentIndex(), 1);
        QTest::qWait(300); // one is left after it: nothing to come yet
        QCOMPARE(queueNames(), (QStringList { QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c") }));

        playback_->playAt(2);
        QTRY_COMPARE(queueNames(),
            (QStringList {
                QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("topped-up-1") }));
        QCOMPARE(playback_->currentIndex(), 2);
    }

    // The station counts the tracks it has sent, not the ones queued here:
    // a batch it appends can repeat one that is still to come.
    void aRadioDoesNotQueueAnAppendedTrackTwice()
    {
        playback_->setPreloadDepth(0, 0);
        playback_->startRadio(QStringLiteral("fake"), QStringLiteral("station"),
            { track(QStringLiteral("a")), track(QStringLiteral("b")), track(QStringLiteral("c")) });
        QTRY_VERIFY(playback_->hasCurrentTrack());
        playback_->playAt(1);
        QTRY_COMPARE(playback_->currentIndex(), 1);

        TracksAddedParams added;
        added.stationId = QStringLiteral("station");
        // c is queued to come; a has played, and may well come again.
        added.tracks = { track(QStringLiteral("c")), track(QStringLiteral("x")), track(QStringLiteral("a")),
            track(QStringLiteral("x")) };
        playback_->handleTracksAdded(QStringLiteral("fake"), added);
        QCOMPARE(queueNames(),
            (QStringList { QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c"), QStringLiteral("x"),
                QStringLiteral("a") }));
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

QObject* makePlaybackPreloadTest() { return new PlaybackPreloadTest; }

} // namespace Tests

#include "PlaybackPreloadTest.moc"
