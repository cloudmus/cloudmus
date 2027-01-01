#include <algorithm>

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QNetworkProxy>
#include <QPersistentModelIndex>
#include <QScopeGuard>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>
#include <QUrl>
#include <QUuid>

#include "ActivePlaylist.h"
#include "ActiveTracks.h"
#include "Caching.h"
#include "AuthStates.h"
#include "CoverArtCache.h"
#include "FakeBackend.h"
#include "FakeUpstream.h"
#include "Messages.h"
#include "Downloads.h"
#include "OpenArtist.h"
#include "OpenPlaylist.h"
#include "PlaybackController.h"
#include "PlaybackHistory.h"
#include "Preload.h"
#include "PlaylistEditing.h"
#include "RpcClient.h"
#include "RpcMethods.h"
#include "Settings.h"
#include "SourceManager.h"
#include "SourceSession.h"
#include "Sources.h"
#include "TestSupport.h"
#include "TrackActions.h"
#include "TrackCache.h"
#include "TrackFetch.h"
#include "TrackStates.h"

namespace Tests {

class ActivePlaylistTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { installFakeBackendManifest(); }

    void init()
    {
        temp_ = std::make_unique<QTemporaryDir>();
        settings_ = std::make_unique<Config::Settings>(temp_->filePath(QStringLiteral("config.ini")));
    }

    void cleanup()
    {
        resetApp();
        temp_.reset();
    }

    void playingAPlaylistMakesItActiveAndRemembersIt()
    {
        start();
        QSignalSpy activated(active_.get(), &ViewModel::ActivePlaylist::activated);
        await(active_->activateAndPlay(QStringLiteral("fake"), playlist(QStringLiteral("p1"))));
        QCOMPARE(activated.count(), 1);
        QCOMPARE(active_->context().playlist.id, QStringLiteral("p1"));
        QCOMPARE(active_->entries().size(), 2);
        QCOMPARE(settings_->lastActivePlaylist().playlistId, QStringLiteral("p1"));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));
    }

    void artistLoadsRetriesAndIgnoresAnOlderReply()
    {
        start();
        ViewModel::OpenPlaylist popular(*sourceManager_, trackStates_, coverArtCache_, history_, *active_,
            *editing_, messages_, *playlistTracks_);
        ViewModel::OpenArtist artist(*sourceManager_, coverArtCache_, popular);
        const QString fake = QStringLiteral("fake");
        artist.open(fake, QStringLiteral("retry"), QStringLiteral("Placeholder"));
        QVERIFY(artist.loading());
        QCOMPARE(artist.details().name, QStringLiteral("Placeholder"));
        QTRY_VERIFY(!artist.loading());
        QVERIFY(!artist.error().isEmpty());
        artist.retry();
        QTRY_VERIFY(artist.hasDetails());
        QVERIFY(artist.error().isEmpty());
        QVERIFY(popular.rows().isEmpty());

        artist.open(fake, QStringLiteral("held"), QStringLiteral("Held Artist"));
        artist.open(fake, QStringLiteral("artist-1"), QStringLiteral("Track Artist"));
        QTRY_COMPARE(popular.rows().size(), 2);
        QCOMPARE(artist.details().name, QStringLiteral("The Artist"));
        QCOMPARE(artist.filteredAlbums(QStringLiteral(" ALBUM ")).size(), 1);
        QCOMPARE(artist.filteredAlbums(QStringLiteral("2024")).size(), 1);
        QVERIFY(artist.filteredAlbums(QStringLiteral("2025")).isEmpty());
        QCOMPARE(artist.filteredSimilar(QStringLiteral(" AnOtHeR ")).size(), 1);
        QVERIFY(artist.filteredSimilar(QStringLiteral("unknown")).isEmpty());
        QCOMPARE(artist.details().links.size(), 1);
        QCOMPARE(artist.details().links.first().url, QStringLiteral("https://example.invalid/artist"));
        QVERIFY(!artist.details().webUrl);
        QCOMPARE(artist.facts(), QStringLiteral("Electronic · Norway · 100 listeners"));
        QSignalSpy changed(&artist, &ViewModel::OpenArtist::changed);
        await(sourceManager_->client(fake)->callVoid(QStringLiteral("fake.releaseArtist"), {}, 5000));
        QCOMPARE(changed.count(), 0);
        QCOMPARE(artist.artistId(), QStringLiteral("artist-1"));
        artist.close();
        QVERIFY(popular.rows().isEmpty());
    }

    void trackNavigationNeedsBothIdsAndCapabilities_data()
    {
        QTest::addColumn<bool>("capabilities");
        QTest::newRow("supported") << true;
        QTest::newRow("unsupported") << false;
    }

    void trackNavigationNeedsBothIdsAndCapabilities()
    {
        QFETCH(bool, capabilities);
        if (!capabilities)
            qputenv("CLOUDMUS_FAKE_NO_CATALOG_PAGES", "1");
        start();
        qunsetenv("CLOUDMUS_FAKE_NO_CATALOG_PAGES");
        ViewModel::Downloads downloads(*sourceManager_, *session_, trackStates_, coverArtCache_,
            *settings_, messages_);
        ViewModel::TrackActions actions(*sourceManager_, *active_, downloads, *editing_);
        const QString fake = QStringLiteral("fake");
        Track item = track(QStringLiteral("t1"));
        item.artists = { Artist { {}, QStringLiteral("No ID") },
            Artist { QStringLiteral("a1"), QStringLiteral("Artist") } };
        item.album = Album { {}, QStringLiteral("Album"), std::nullopt };
        QCOMPARE(actions.artists(fake, item).size(), capabilities ? 1 : 0);
        QVERIFY(!actions.album(fake, item));
        item.album->id = QStringLiteral("album-1");
        const auto album = actions.album(fake, item);
        QCOMPARE(album.has_value(), capabilities);
        if (album) {
            QCOMPARE(album->id, item.album->id);
            QCOMPARE(album->kind, QStringLiteral("album"));
            QCOMPARE(album->coverIcon, std::optional<QString>(QStringLiteral("album")));
        }
    }

    void albumHeaderAndTracksAreRefreshedAndRestored()
    {
        start();
        const QString fake = QStringLiteral("fake");
        Playlist album = playlist(QStringLiteral("album-1"));
        album.kind = QStringLiteral("album");
        {
            ViewModel::OpenPlaylist open(*sourceManager_, trackStates_, coverArtCache_, history_, *active_,
                *editing_, messages_, *playlistTracks_);
            open.open(fake, album);
            QTRY_COMPARE(open.context().playlist.title, QStringLiteral("The Album"));
            QCOMPARE(open.context().playlist.id, album.id);
            QCOMPARE(open.context().playlist.kind, album.kind);
            QCOMPARE(open.context().playlist.year, std::optional<int>(2024));
        }
        QVERIFY(!sources_->toggleFavorite(fake, album.id));
        QVERIFY(!sources_->isFavorite(fake, album.id));

        Track saved = track(QStringLiteral("t2"));
        active_->activate({ fake, album }, { { fake, saved } }, 0);
        QTRY_COMPARE(settings_->lastActiveTrackId(), saved.id);

        restartApp();
        start(false);
        QCOMPARE(active_->context().playlist.title, album.title);
        QCOMPARE(active_->entries().size(), 1);
        sourceManager_->startAll();
        QTRY_COMPARE(active_->context().playlist.title, QStringLiteral("The Album"));
        QCOMPARE(active_->context().playlist.id, album.id);
        QCOMPARE(active_->context().playlist.kind, album.kind);
        QTRY_COMPARE(active_->entries().size(), 2);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, saved.id);
    }

    void deletedListedPlaylistDoesNotResume()
    {
        start();
        const QString fake = QStringLiteral("fake");
        const Playlist removed = playlist(QStringLiteral("removed"));
        const Track saved = track(QStringLiteral("t2"));
        active_->activate({ fake, removed }, { { fake, saved } }, 0);
        QTRY_COMPARE(settings_->lastActiveTrackId(), saved.id);

        restartApp();
        start();
        QVERIFY(!playback_->hasCurrentTrack());
        QCOMPARE(active_->entries().size(), 1);
    }

    void aPlaylistListedLaterResumesOnlyIfStillWanted_data()
    {
        QTest::addColumn<bool>("cachedPlaylist");
        QTest::addColumn<bool>("startupCommand");
        QTest::addColumn<bool>("playsSomethingElse");
        QTest::newRow("settings-autoplay") << false << false << false;
        QTest::newRow("car-autoplay-from-saved-playlist") << true << true << false;
        QTest::newRow("user-picked-another-playlist") << true << true << true;
    }

    void aPlaylistListedLaterResumesOnlyIfStillWanted()
    {
        QFETCH(bool, cachedPlaylist);
        QFETCH(bool, startupCommand);
        QFETCH(bool, playsSomethingElse);
        const QString fake = QStringLiteral("fake");
        const Playlist late = playlist(QStringLiteral("late-playlist"));
        const QString catalog = temp_->filePath(QStringLiteral("extra-playlists.json"));
        qputenv("CLOUDMUS_FAKE_PLAYLISTS_FILE", catalog.toUtf8());
        const auto resetEnv = qScopeGuard([] { qunsetenv("CLOUDMUS_FAKE_PLAYLISTS_FILE"); });
        const auto showPlaylist = [&] {
            QFile file(catalog);
            const QByteArray data = QJsonDocument(QJsonArray { late.toJson() }).toJson();
            return file.open(QIODevice::WriteOnly) && file.write(data) == data.size();
        };
        if (cachedPlaylist) {
            QVERIFY(showPlaylist());
            start();
            await(active_->activateAndPlay(fake, late));
            active_->playRow(1);
            QTRY_VERIFY(playback_->hasCurrentTrack());
            QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
            restartApp();
            QVERIFY(QFile::remove(catalog));
        }
        settings_->setLastActivePlaylist({ fake, late.id, late.kind });
        settings_->setLastActiveTrack(QStringLiteral("t2"), 1);
        settings_->setWasPlaying(true);
        settings_->setResumePlaybackAtStartup(!startupCommand);
        start(false);
        if (startupCommand)
            active_->resumeAtStartup();
        QSignalSpy loaded(sources_.get(), &ViewModel::Sources::playlistsLoaded);
        sourceManager_->startAll();
        QVERIFY(loaded.wait(10000));
        QVERIFY(!playback_->hasCurrentTrack());

        if (playsSomethingElse) {
            await(active_->activateAndPlay(fake, playlist(QStringLiteral("p1"))));
            QTRY_VERIFY(playback_->hasCurrentTrack());
            QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));
        }
        QVERIFY(showPlaylist());
        sourceManager_->notifySettingsChanged(fake);
        QVERIFY(loaded.wait(10000));
        if (playsSomethingElse) {
            QCOMPARE(active_->context().playlist.id, QStringLiteral("p1"));
            QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));
        } else {
            QTRY_COMPARE(active_->context().playlist.id, late.id);
            QTRY_VERIFY(playback_->hasCurrentTrack());
            QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
        }
    }

    void theLastActivePlaylistComesBackOnceItsSourceListsIt()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        start();
        QTRY_COMPARE(active_->context().playlist.id, QStringLiteral("p1"));
        QTRY_COMPARE(active_->entries().size(), 2);
        QVERIFY(!playback_->hasCurrentTrack()); // back, but not playing
    }

    void theLastSongAndTrackListComeBackWithoutAutoplay()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        start();
        QTRY_COMPARE(active_->entries().size(), 2);
        active_->playRow(1);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
        QCOMPARE(settings_->lastActiveTrackId(), QStringLiteral("t2"));

        resetApp();
        settings_ = std::make_unique<Config::Settings>(temp_->filePath(QStringLiteral("config.ini")));
        start(false);
        QCOMPARE(active_->context().playlist.id, QStringLiteral("p1"));
        QCOMPARE(active_->entries().size(), 2); // cached before the source starts
        QCOMPARE(active_->savedRow(), 1);
        QVERIFY(!playback_->hasCurrentTrack());

        QSignalSpy loaded(sources_.get(), &ViewModel::Sources::playlistsLoaded);
        sourceManager_->startAll();
        QVERIFY(loaded.wait(10000));
        active_->play();
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
    }

    // The saved tracks are the queue too, though nothing plays: rows come
    // with their uids, for the views to move and remove them.
    void theSavedTracksAreQueuedAndEditableBeforeAnythingPlays()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        start();
        QTRY_COMPARE(active_->entries().size(), 2);
        active_->playRow(1);
        QTRY_VERIFY(playback_->hasCurrentTrack());

        resetApp();
        settings_ = std::make_unique<Config::Settings>(temp_->filePath(QStringLiteral("config.ini")));
        start(false);
        QTRY_VERIFY(playback_->hasQueue());
        QVERIFY(!playback_->hasCurrentTrack());
        QCOMPARE(active_->savedRow(), 1);
        const auto rows = active_->entries();
        QCOMPARE(rows.size(), 2);
        QVERIFY(rows[0].uid != 0 && rows[1].uid != 0);
        QVERIFY(playback_->canEditQueueIndex(0));

        QVERIFY(active_->removeFromQueue(rows[0].uid));
        QCOMPARE(active_->entries().size(), 1);
        QCOMPARE(active_->savedRow(), 0);

        // The source's fresh tracks go into the waiting queue, and what was
        // removed stays removed.
        QSignalSpy loaded(sources_.get(), &ViewModel::Sources::playlistsLoaded);
        sourceManager_->startAll();
        QVERIFY(loaded.wait(10000));
        QTest::qWait(300);
        QVERIFY(!playback_->hasCurrentTrack());
        QCOMPARE(active_->entries().size(), 1);
        QCOMPARE(active_->entries()[0].track.id, QStringLiteral("t2"));

        active_->play();
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
    }

    void aDynamicPlaylistRestoresItsTracksAndResumesItsLastSong()
    {
        start();
        Playlist station = playlist(QStringLiteral("wave"));
        station.kind = QStringLiteral("radioStation");
        active_->setContext({ QStringLiteral("fake"), station });
        Track first;
        first.id = QStringLiteral("old-1");
        first.title = QStringLiteral("Old track 1");
        Track second;
        second.id = QStringLiteral("old-2");
        second.title = QStringLiteral("Old track 2");
        second.liked = false;
        playback_->startRadio(QStringLiteral("fake"), QStringLiteral("old-station"), { first, second });
        QTRY_VERIFY(playback_->hasCurrentTrack());
        playback_->playAt(1);
        QTRY_COMPARE(settings_->lastActiveTrackId(), QStringLiteral("old-2"));

        resetApp();
        settings_ = std::make_unique<Config::Settings>(temp_->filePath(QStringLiteral("config.ini")));
        start(false);
        QCOMPARE(active_->context().playlist.id, QStringLiteral("wave"));
        QCOMPARE(active_->entries().size(), 2);
        QCOMPARE(active_->entries()[0].track.id, QStringLiteral("old-1"));
        QCOMPARE(active_->entries()[1].track.id, QStringLiteral("old-2"));
        QCOMPARE(trackStates_.state(QStringLiteral("fake"), QStringLiteral("old-2")).liked, std::optional<bool>(false));
        QVERIFY(!playback_->hasCurrentTrack());
        // Queued, to be edited, with no station behind it: that comes with the play.
        QTRY_VERIFY(playback_->hasQueue());
        QVERIFY(playback_->awaitsStation());

        QSignalSpy loaded(sources_.get(), &ViewModel::Sources::playlistsLoaded);
        sourceManager_->startAll();
        QVERIFY(loaded.wait(10000));
        QTRY_COMPARE(
            trackStates_.state(QStringLiteral("fake"), QStringLiteral("old-2")).liked, std::optional<bool>(true));
        QFile cache(temp_->filePath(QStringLiteral("active-playlist.json")));
        QVERIFY(cache.open(QIODevice::ReadOnly));
        const QJsonArray cachedRows
            = QJsonDocument::fromJson(cache.readAll()).object().value(QStringLiteral("tracks")).toArray();
        QCOMPARE(cachedRows[1].toObject().value(QStringLiteral("track")).toObject().value(QStringLiteral("liked")),
            QJsonValue(true));
        QVERIFY(!playback_->hasCurrentTrack());
        QVERIFY(playback_->awaitsStation());
        active_->play();
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("old-2"));
        QCOMPARE(trackStates_.state(QStringLiteral("fake"), QStringLiteral("old-2")).liked, std::optional<bool>(true));
        QVERIFY(playback_->isRadio());
        QCOMPARE(active_->entries().size(), 2); // resumed track, then the new station's first track
        QCOMPARE(active_->entries()[1].track.id, QStringLiteral("fresh"));
    }

    // Restored tracks' covers go the way their source connects, as listed
    // ones' do: straight, with the source behind a proxy, they may not come.
    void restoredTracksCoversTakeTheirSourcesProxy()
    {
        FakeUpstream covers;
        start();
        Track track;
        track.id = QStringLiteral("old-1");
        track.coverUrl = covers.url(QStringLiteral("/cover"));
        active_->activate({ QStringLiteral("fake"), playlist(QStringLiteral("p1")) },
            { Playback::QueueEntry { QStringLiteral("fake"), track } }, 0);

        resetApp();
        settings_ = std::make_unique<Config::Settings>(temp_->filePath(QStringLiteral("config.ini")));
        QStringList askedFor;
        coverArtCache_.setProxyProvider([&askedFor](const QString& sourceId, const QUrl&) {
            askedFor.append(sourceId);
            return QNetworkProxy(QNetworkProxy::NoProxy);
        });
        const auto reset = qScopeGuard([this] { coverArtCache_.setProxyProvider({ }); });
        start(false);
        QCOMPARE(active_->entries().size(), 1);
        coverArtCache_.request(*track.coverUrl);
        QTRY_VERIFY(!covers.requests.isEmpty());
        QCOMPARE(askedFor, QStringList { QStringLiteral("fake") });
    }

    // A radio started from a track is no playlist of its source, yet it is
    // what comes back — not the playlist that was active before it.
    void aRadioFromATrackIsRestoredAndResumed()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        start();
        Playlist station = playlist(QStringLiteral("seed-track"));
        station.kind = QStringLiteral("radioStation");
        station.title = QStringLiteral("Radio: Seed");
        active_->setContext({ QStringLiteral("fake"), station });
        Track first;
        first.id = QStringLiteral("old-1");
        Track second;
        second.id = QStringLiteral("old-2");
        playback_->startRadio(QStringLiteral("fake"), QStringLiteral("old-station"), { first, second });
        QTRY_VERIFY(playback_->hasCurrentTrack());
        playback_->playAt(1);
        QTRY_COMPARE(settings_->lastActiveTrackId(), QStringLiteral("old-2"));

        resetApp();
        settings_ = std::make_unique<Config::Settings>(temp_->filePath(QStringLiteral("config.ini")));
        settings_->setResumePlaybackAtStartup(true);
        start(false);
        QCOMPARE(active_->context().playlist.id, QStringLiteral("seed-track"));
        QCOMPARE(active_->context().playlist.title, QStringLiteral("Radio: Seed"));
        QCOMPARE(active_->entries().size(), 2);

        QSignalSpy loaded(sources_.get(), &ViewModel::Sources::playlistsLoaded);
        sourceManager_->startAll();
        QVERIFY(loaded.wait(10000));
        QCOMPARE(active_->context().playlist.id, QStringLiteral("seed-track"));
        active_->play();
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("old-2"));
        QVERIFY(playback_->isRadio());
    }

    // A tap on a saved radio's song while its source is still starting plays
    // that song of what's saved, not a new station's tracks later.
    void aTapOnASavedRadioBeforeItsSourceIsUpPlaysThatSong()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        start();
        Playlist station = playlist(QStringLiteral("seed-track"));
        station.kind = QStringLiteral("radioStation");
        active_->setContext({ QStringLiteral("fake"), station });
        Track first;
        first.id = QStringLiteral("old-1");
        Track second;
        second.id = QStringLiteral("old-2");
        playback_->startRadio(QStringLiteral("fake"), QStringLiteral("old-station"), { first, second });
        QTRY_VERIFY(playback_->hasCurrentTrack());

        resetApp();
        settings_ = std::make_unique<Config::Settings>(temp_->filePath(QStringLiteral("config.ini")));
        start(false);
        QCOMPARE(active_->entries().size(), 2);
        QSignalSpy errors(playback_.get(), &Playback::PlaybackController::errorOccurred);
        active_->playRow(1);
        QVERIFY(playback_->hasQueue());
        sourceManager_->startAll();
        QTRY_VERIFY_WITH_TIMEOUT(playback_->hasCurrentTrack(), 10000);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("old-2"));
        QVERIFY(playback_->isRadio());
        QCOMPARE(errors.count(), 0);
    }

    void playbackGoingAtQuitResumesFromTheSameSong()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        settings_->setLastActiveTrack(QStringLiteral("t2"), 1);
        settings_->setWasPlaying(true);
        settings_->setResumePlaybackAtStartup(true);
        start();
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
    }

    // A car starting, "play" on the steering wheel: asked for by hand, whatever
    // the setting says, and before the source has even listed its playlists.
    void resumeAskedForGoesOnFromTheSavedSong()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        settings_->setLastActiveTrack(QStringLiteral("t2"), 1);
        start();
        QVERIFY(!playback_->hasCurrentTrack());
        active_->resume();
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
    }

    // No network, and a song that isn't on disk: on to the next one that is,
    // quietly. The playlist and its tracks come from what was saved.
    void withNoNetworkItPlaysWhatIsOnDisk()
    {
        const QString down = temp_->filePath(QStringLiteral("network-down"));
        qputenv("CLOUDMUS_FAKE_OFFLINE_FILE", down.toUtf8());
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        start();
        QTRY_COMPARE(active_->entries().size(), 2);
        active_->playRow(0);
        QTRY_VERIFY(playback_->hasCurrentTrack());

        resetApp();
        settings_ = std::make_unique<Config::Settings>(temp_->filePath(QStringLiteral("config.ini")));
        QFile(down).open(QIODevice::WriteOnly);
        seedCached(QStringLiteral("t2"));
        messages_.setOfflineShownElsewhere(true);
        start();
        QCOMPARE(active_->entries().size(), 2);
        QSignalSpy errors(playback_.get(), &Playback::PlaybackController::errorOccurred);
        QSignalSpy notices(playback_.get(), &Playback::PlaybackController::offlineNotice);
        active_->resume();
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
        QCOMPARE(errors.size(), 0);
        QVERIFY(notices.size() >= 1);

        // Back: the tracks that couldn't load are asked for again.
        QFile::remove(down);
        QSignalSpy loading(active_.get(), &ViewModel::ActivePlaylist::loadingChanged);
        sources_->refresh(QStringLiteral("fake"));
        QTRY_VERIFY(loading.size() >= 2);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2")); // not started over
        qunsetenv("CLOUDMUS_FAKE_OFFLINE_FILE");
        messages_.setOfflineShownElsewhere(false);
    }

    // A playlist played once plays again with no network, from the tracks it
    // had: nothing to wait for, nothing to fail.
    void aPlaylistPlaysFromItsSavedTracksWhenNothingAnswers()
    {
        const QString down = temp_->filePath(QStringLiteral("network-down"));
        qputenv("CLOUDMUS_FAKE_OFFLINE_FILE", down.toUtf8());
        start();
        await(active_->activateAndPlay(QStringLiteral("fake"), playlist(QStringLiteral("p1"))));
        QCOMPARE(active_->entries().size(), 2);

        resetApp();
        settings_ = std::make_unique<Config::Settings>(temp_->filePath(QStringLiteral("config.ini")));
        QFile(down).open(QIODevice::WriteOnly);
        messages_.setOfflineShownElsewhere(true);
        // The source isn't even started: there is nobody to ask.
        start(false);
        QSignalSpy activated(active_.get(), &ViewModel::ActivePlaylist::activated);
        QSignalSpy errors(&messages_, &ViewModel::Messages::posted);
        await(active_->activateAndPlay(QStringLiteral("fake"), playlist(QStringLiteral("p1"))));
        QCOMPARE(activated.count(), 1);
        QCOMPARE(errors.count(), 0);
        QCOMPARE(active_->entries().size(), 2);
        QCOMPARE(active_->context().playlist.id, QStringLiteral("p1"));
        qunsetenv("CLOUDMUS_FAKE_OFFLINE_FILE");
        messages_.setOfflineShownElsewhere(false);
    }

    // A tap right after launch, with the source still starting, isn't lost:
    // the track plays the moment the source is up.
    void aTrackPickedBeforeItsSourceIsUpPlaysOnceItIs()
    {
        start(false);
        QSignalSpy errors(playback_.get(), &Playback::PlaybackController::errorOccurred);
        Track first;
        first.id = QStringLiteral("t1");
        Track second;
        second.id = QStringLiteral("t2");
        playback_->loadQueue(QStringLiteral("fake"), { first, second }, 1);
        QTest::qWait(100);
        QCOMPARE(errors.count(), 0);
        QVERIFY(!playback_->hasCurrentTrack());
        sourceManager_->startAll();
        QTRY_VERIFY_WITH_TIMEOUT(playback_->hasCurrentTrack(), 10000);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
        QCOMPARE(errors.count(), 0);
    }

    void thePlaylistTrackCacheKeepsWhatItWasGivenAndForgetsASource()
    {
        App::PlaylistTrackCache cache(temp_->filePath(QStringLiteral("pt")));
        QVERIFY(!cache.load(QStringLiteral("fake"), QStringLiteral("p1")));
        Track track;
        track.id = QStringLiteral("t9");
        track.title = QStringLiteral("Nine");
        cache.save(QStringLiteral("fake"), QStringLiteral("p1"), { { QStringLiteral("fake"), track } });
        const auto loaded = cache.load(QStringLiteral("fake"), QStringLiteral("p1"));
        QVERIFY(loaded);
        QCOMPARE(loaded->size(), 1);
        QCOMPARE(loaded->first().track.id, QStringLiteral("t9"));
        QVERIFY(!cache.load(QStringLiteral("fake"), QStringLiteral("p2")));
        cache.removeSource(QStringLiteral("fake"));
        QVERIFY(!cache.load(QStringLiteral("fake"), QStringLiteral("p1")));
    }

    // With a delay asked for, what's saved stands for now and is freshened after.
    void savedTracksCanBeFreshenedLater()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        start();
        QTRY_COMPARE(active_->entries().size(), 2);
        active_->playRow(0);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        resetApp();
        settings_ = std::make_unique<Config::Settings>(temp_->filePath(QStringLiteral("config.ini")));
        start(false);
        active_->setRefreshDelay(400);
        QSignalSpy loading(active_.get(), &ViewModel::ActivePlaylist::loadingChanged);
        QSignalSpy loaded(sources_.get(), &ViewModel::Sources::playlistsLoaded);
        sourceManager_->startAll();
        QVERIFY(loaded.wait(10000));
        QCOMPARE(active_->entries().size(), 2);
        QCOMPARE(loading.size(), 0);
        QTRY_VERIFY(loading.size() >= 1);
    }

    // Back to the song, and to where in it.
    void resumingGoesOnFromWhereInTheSongItWas()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        settings_->setLastActiveTrack(QStringLiteral("t2"), 1);
        settings_->setLastActivePositionMs(12000);
        seedCached(QStringLiteral("t2"));
        start();
        active_->resume();
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
        QTRY_VERIFY(playback_->positionMs() >= 12000);
        // Another song starts from its beginning.
        settings_->setLastActiveTrack(QStringLiteral("t1"), 0);
        QCOMPARE(settings_->lastActivePositionMs(), qint64(0));
    }

    // Play with what was saved doesn't wait for the source to list anything.
    void resumePlaysTheSavedTracksBeforeTheSourceListsThem()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        start();
        QTRY_COMPARE(active_->entries().size(), 2);
        active_->playRow(1);
        QTRY_VERIFY(playback_->hasCurrentTrack());

        restartApp();
        start(false);
        QCOMPARE(active_->savedRow(), 1);
        QVERIFY(active_->savedEntry());
        QCOMPARE(active_->savedEntry()->track.id, QStringLiteral("t2"));
        active_->resume();
        QVERIFY(playback_->hasQueue());
        sourceManager_->startAll();
        QTRY_VERIFY_WITH_TIMEOUT(playback_->hasCurrentTrack(), 10000);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
    }

    void carAutoplayResumesASystemPausedTrack_data()
    {
        QTest::addColumn<bool>("pendingPlaylist");
        QTest::newRow("source-already-listed") << false;
        QTest::newRow("source-still-to-list") << true;
    }

    void carAutoplayResumesASystemPausedTrack()
    {
        QFETCH(bool, pendingPlaylist);
        const QString sourceId = QStringLiteral("fake");
        const QString trackId = QStringLiteral("t1");
        seedCached(trackId);
        start();
        playback_->setOutput("null", 0);
        await(active_->activateAndPlay(sourceId, playlist(QStringLiteral("p1"))));
        QTRY_VERIFY(playback_->isPlaying());

        if (pendingPlaylist) {
            restartApp();
            // The track can play from the cache before the source lists its
            // playlists, so the startup playlist restore is still pending.
            start(false);
            playback_->setOutput("null", 0);
            QTRY_VERIFY(playback_->isPlaying());
        }
        QCOMPARE(playback_->currentTrack().id, trackId);

        // The service preserves this setting across a pause imposed by the car.
        playback_->togglePause();
        QVERIFY(!playback_->isPlaying());
        QVERIFY(playback_->hasCurrentTrack());
        settings_->setWasPlaying(true);
        QSignalSpy playing(playback_.get(), &Playback::PlaybackController::playingChanged);

        active_->resumeAtStartup();
        QVERIFY(playback_->isPlaying());
        QCOMPARE(playback_->currentTrack().id, trackId);
        QCOMPARE(playing.count(), 1);

        active_->resumeAtStartup();
        QVERIFY(playback_->isPlaying());
        QCOMPARE(playing.count(), 1);
    }

    void carAutoplayLeavesAStartingTrackAlone()
    {
        const QString trackId = QStringLiteral("t1");
        seedCached(trackId);
        start();
        playback_->setOutput("null", 0);
        playback_->loadQueue(QStringLiteral("fake"), { track(trackId) }, 0);
        // The queue has a current track as soon as mpv is told to load it.
        QVERIFY(playback_->hasCurrentTrack());
        QVERIFY(!playback_->isPlaying());

        active_->resumeAtStartup();
        QVERIFY(!playback_->isPlaying());
        QTRY_VERIFY(playback_->isPlaying());
        QCOMPARE(playback_->currentTrack().id, trackId);
    }

    void resumeAfterStopGoesOnWithTheSameSong()
    {
        start();
        await(active_->activateAndPlay(QStringLiteral("fake"), playlist(QStringLiteral("p1"))));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        active_->playRow(1);
        QTRY_COMPARE(settings_->lastActiveTrackId(), QStringLiteral("t2"));
        playback_->stop();
        QVERIFY(!playback_->hasCurrentTrack());
        QCOMPARE(active_->savedRow(), 1);
        active_->resume();
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
    }

    // A radio comes back playing what was saved, with a station behind it.
    void resumingASavedRadioPlaysItsSongAndAttachesAStation()
    {
        start();
        Playlist station = playlist(QStringLiteral("wave"));
        station.kind = QStringLiteral("radioStation");
        active_->setContext({ QStringLiteral("fake"), station });
        playback_->startRadio(QStringLiteral("fake"), QStringLiteral("old-station"),
            { track(QStringLiteral("old-1")), track(QStringLiteral("old-2")) });
        QTRY_VERIFY(playback_->hasCurrentTrack());
        playback_->playAt(1);
        QTRY_COMPARE(settings_->lastActiveTrackId(), QStringLiteral("old-2"));

        restartApp();
        start(false);
        QCOMPARE(active_->savedRow(), 1);
        active_->resume();
        QVERIFY(playback_->hasQueue());
        sourceManager_->startAll();
        QTRY_VERIFY_WITH_TIMEOUT(playback_->hasCurrentTrack(), 10000);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("old-2"));
        QVERIFY(playback_->isRadio());
        QTRY_VERIFY(!playback_->awaitsStation());
        QTRY_VERIFY(playback_->queue().size() > 2);
    }

    void aStepFromTheSavedSongPlaysItsNeighbour()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        settings_->setLastActiveTrack(QStringLiteral("t2"), 1);
        start();
        QTRY_COMPARE(active_->entries().size(), 2);
        active_->step(-1);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));
    }

    void resumeWithNothingSavedDoesNothing()
    {
        start();
        active_->resume();
        QTest::qWait(100);
        QVERIFY(!playback_->hasCurrentTrack());
    }

    void noResumeWhenItsOffOrPlaybackWasHalted()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        settings_->setWasPlaying(true);
        start();
        QTRY_COMPARE(active_->entries().size(), 2);
        QVERIFY(!playback_->hasCurrentTrack());

        // Stopping is what the next run goes by.
        active_->play();
        QTRY_VERIFY(playback_->hasCurrentTrack());
        playback_->stop();
        QVERIFY(!settings_->wasPlaying());

        resetApp();
        settings_ = std::make_unique<Config::Settings>(temp_->filePath(QStringLiteral("config.ini")));
        settings_->setResumePlaybackAtStartup(true);
        start();
        QTRY_COMPARE(active_->entries().size(), 2);
        QVERIFY(!playback_->hasCurrentTrack());
    }

    // The song is on disk, so nothing needs its source: it plays before the
    // source has even started, and goes on playing when it is up.
    void aDownloadedSongResumesBeforeItsSourceStarts()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        start();
        QTRY_COMPARE(active_->entries().size(), 2);
        active_->playRow(1);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(settings_->lastActiveTrackId(), QStringLiteral("t2"));

        restartApp();
        seedCached(QStringLiteral("t2"));
        start(false);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
        QVERIFY(!playback_->isRadio());

        QSignalSpy changed(playback_.get(), &Playback::PlaybackController::trackChanged);
        QSignalSpy loaded(sources_.get(), &ViewModel::Sources::playlistsLoaded);
        sourceManager_->startAll();
        QVERIFY(loaded.wait(10000));
        QTRY_COMPARE(active_->entries().size(), 2);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
        QCOMPARE(changed.size(), 0); // not started over
    }

    void aSongThatIsNotDownloadedWaitsForItsSource()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        start();
        QTRY_COMPARE(active_->entries().size(), 2);
        active_->playRow(1);
        QTRY_VERIFY(playback_->hasCurrentTrack());

        restartApp();
        start(false);
        QTest::qWait(300);
        QVERIFY(!playback_->hasCurrentTrack());

        QSignalSpy loaded(sources_.get(), &ViewModel::Sources::playlistsLoaded);
        sourceManager_->startAll();
        QVERIFY(loaded.wait(10000));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
    }

    // The old station's tracks play from disk; once its source is up a
    // station is started behind them and keeps the queue filling.
    void aDownloadedRadioSongResumesAndGetsItsStationLater()
    {
        start();
        Playlist station = playlist(QStringLiteral("wave"));
        station.kind = QStringLiteral("radioStation");
        active_->setContext({ QStringLiteral("fake"), station });
        Track first = track(QStringLiteral("old-1"));
        first.title = QStringLiteral("Old track 1");
        Track second = track(QStringLiteral("old-2"));
        second.title = QStringLiteral("Old track 2");
        playback_->startRadio(QStringLiteral("fake"), QStringLiteral("old-station"), { first, second });
        QTRY_VERIFY(playback_->hasCurrentTrack());
        playback_->playAt(1);
        QTRY_COMPARE(settings_->lastActiveTrackId(), QStringLiteral("old-2"));

        restartApp();
        seedCached(QStringLiteral("old-2"));
        start(false);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("old-2"));
        QVERIFY(playback_->isRadio());
        QVERIFY(playback_->awaitsStation());

        QSignalSpy changed(playback_.get(), &Playback::PlaybackController::trackChanged);
        QSignalSpy loaded(sources_.get(), &ViewModel::Sources::playlistsLoaded);
        sourceManager_->startAll();
        QVERIFY(loaded.wait(10000));
        QTRY_VERIFY(!playback_->awaitsStation());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("old-2"));
        QCOMPARE(changed.size(), 0);
        QTRY_VERIFY(playback_->queue().size() > 2);
        QCOMPARE(playback_->queue().last().track.id, QStringLiteral("fresh"));
    }

    // Started from the track that plays: it plays on, first in the radio's
    // queue, whether or not the station serves it itself.
    void aRadioFromTheCurrentTrackGoesOnWithIt_data()
    {
        QTest::addColumn<QString>("seed");
        QTest::addColumn<QStringList>("queue");
        QTest::newRow("not served") << QStringLiteral("t1")
                                    << QStringList { QStringLiteral("t1"), QStringLiteral("old-2"),
                                           QStringLiteral("fresh") };
        QTest::newRow("served") << QStringLiteral("fresh")
                                << QStringList { QStringLiteral("fresh"), QStringLiteral("old-2") };
    }

    void aRadioFromTheCurrentTrackGoesOnWithIt()
    {
        QFETCH(QString, seed);
        QFETCH(QStringList, queue);
        start();
        ViewModel::Downloads downloads(*sourceManager_, *session_, trackStates_, coverArtCache_, *settings_, messages_);
        ViewModel::TrackActions actions(*sourceManager_, *active_, downloads, *editing_);
        const QString fake = QStringLiteral("fake");
        active_->activate({ fake, playlist(QStringLiteral("p1")) },
            { { fake, track(QStringLiteral("before")) }, { fake, track(seed) },
                { fake, track(QStringLiteral("after")) } },
            1);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        const quint64 uid = playback_->queue()[playback_->currentIndex()].uid;
        QSignalSpy changed(playback_.get(), &Playback::PlaybackController::trackChanged);

        actions.startRadio(fake, track(seed), QStringLiteral("Radio"));
        QTRY_VERIFY(playback_->isRadio());
        QStringList ids;
        for (const Playback::QueueEntry& entry : playback_->queue())
            ids.append(entry.track.id);
        QCOMPARE(ids, queue);
        QCOMPARE(playback_->currentIndex(), 0);
        QCOMPARE(playback_->queue().first().uid, uid);
        QCOMPARE(changed.size(), 0); // without a break
        QVERIFY(!playback_->awaitsStation());
        QCOMPARE(active_->context().playlist.id, seed);
        QCOMPARE(active_->currentRow(), 0);
        QCOMPARE(settings_->lastActiveTrackId(), seed);
        QCOMPARE(settings_->lastActiveTrackIndex(), 0);
    }

    void aRadioFromAnotherTrackStartsWithIt()
    {
        start();
        ViewModel::Downloads downloads(*sourceManager_, *session_, trackStates_, coverArtCache_, *settings_, messages_);
        ViewModel::TrackActions actions(*sourceManager_, *active_, downloads, *editing_);
        const QString fake = QStringLiteral("fake");
        playback_->loadQueue(fake, { track(QStringLiteral("a")), track(QStringLiteral("b")) }, 0);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        actions.startRadio(fake, track(QStringLiteral("b")), QStringLiteral("Radio"));
        QTRY_VERIFY(playback_->isRadio() && playback_->hasCurrentTrack());
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("b"));
        QCOMPARE(playback_->queue().size(), 3);
        QCOMPARE(playback_->currentIndex(), 0);
    }

    // The same with no network: what's downloaded follows it.
    void anOfflineRadioFromTheCurrentTrackGoesOnWithIt()
    {
        const QString next = QStringLiteral("led-") + QUuid::createUuid().toString(QUuid::Id128);
        seedCached(next);
        start();
        wireOfflineRadio();
        active_->setOfflineProvider([](const QString&) { return true; });
        ViewModel::Downloads downloads(*sourceManager_, *session_, trackStates_, coverArtCache_, *settings_, messages_);
        ViewModel::TrackActions actions(*sourceManager_, *active_, downloads, *editing_);
        const QString fake = QStringLiteral("fake");
        playback_->loadQueue(fake, { track(QStringLiteral("a")), track(QStringLiteral("b")) }, 0);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        history_.record(fake, track(next));
        QSignalSpy changed(playback_.get(), &Playback::PlaybackController::trackChanged);
        actions.startRadio(fake, track(QStringLiteral("a")), QStringLiteral("Radio"));
        QTRY_VERIFY(playback_->isRadio());
        QVERIFY(playback_->awaitsStation());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("a"));
        QCOMPARE(playback_->queue().size(), 2);
        QCOMPARE(playback_->queue()[1].track.id, next);
        QCOMPARE(changed.size(), 0);
    }

    // A radio with no station to be had goes on past its last downloaded
    // track with others on the disk, from History: not disliked ones, and
    // not one already queued.
    void aRadioWithNoStationGoesOnWithDownloadedTracks()
    {
        for (const char* id : { "pool-1", "pool-2", "pool-3", "pool-disliked", "pool-start" })
            seedCached(QString::fromLatin1(id));
        start(false);
        wireOfflineRadio();
        for (const char* id : { "pool-1", "pool-2", "pool-3", "pool-disliked", "not-downloaded" })
            history_.record(QStringLiteral("fake"), track(QString::fromLatin1(id)));
        trackStates_.setDisliked(QStringLiteral("fake"), QStringLiteral("pool-disliked"), true);
        Playlist station = playlist(QStringLiteral("wave"));
        station.kind = QStringLiteral("radioStation");
        active_->setContext({ QStringLiteral("fake"), station });
        playback_->startRadio(QStringLiteral("fake"), QString(), { track(QStringLiteral("pool-start")) });
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QVERIFY(playback_->awaitsStation());

        const QStringList pool { QStringLiteral("pool-1"), QStringLiteral("pool-2"), QStringLiteral("pool-3") };
        QStringList played;
        for (int i = 0; i < 3; ++i) {
            playback_->next();
            QTRY_VERIFY(playback_->hasCurrentTrack() && playback_->currentTrack().id != QStringLiteral("pool-start")
                && !played.contains(playback_->currentTrack().id));
            played.append(playback_->currentTrack().id);
        }
        std::sort(played.begin(), played.end());
        QCOMPARE(played, pool);
        for (const Playback::QueueEntry& entry : playback_->queue()) {
            QVERIFY(entry.track.id != QStringLiteral("pool-disliked"));
            QVERIFY(entry.track.id != QStringLiteral("not-downloaded"));
        }
        trackStates_.setDisliked(QStringLiteral("fake"), QStringLiteral("pool-disliked"), false);
    }

    // A running station whose service is gone: its queue's end goes on
    // with what's on the disk at once, not after waiting for the station.
    void aStationGoneOfflineGoesOnFromTheDiskAtOnce()
    {
        seedCached(QStringLiteral("gone-1"));
        seedCached(QStringLiteral("gone-start"));
        start(false);
        wireOfflineRadio();
        playback_->setFeedbackHold([](const QString&) { return true; }); // the service is offline
        history_.record(QStringLiteral("fake"), track(QStringLiteral("gone-1")));
        playback_->startRadio(
            QStringLiteral("fake"), QStringLiteral("station"), { track(QStringLiteral("gone-start")) });
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QSignalSpy errors(playback_.get(), &Playback::PlaybackController::failed);
        playback_->next();
        QTRY_COMPARE_WITH_TIMEOUT(playback_->currentTrack().id, QStringLiteral("gone-1"), 3000);
        QVERIFY(!playback_->awaitsStation());
        QCOMPARE(errors.size(), 0);
    }

    // Started with no network and nothing saved of it: what's on the disk
    // plays, and the station attaches once the network is back.
    void aRadioStartedWithNoNetworkPlaysDownloadedTracks()
    {
        const QString down = temp_->filePath(QStringLiteral("network-down"));
        qputenv("CLOUDMUS_FAKE_OFFLINE_FILE", down.toUtf8());
        QFile(down).open(QIODevice::WriteOnly);
        seedCached(QStringLiteral("offline-1"));
        start(false);
        wireOfflineRadio();
        history_.record(QStringLiteral("fake"), track(QStringLiteral("offline-1")));
        QSignalSpy ready(sourceManager_.get(), &Rpc::SourceManager::sourceReady);
        sourceManager_->startAll();
        QVERIFY(ready.wait(10000));
        Playlist station = playlist(QStringLiteral("wave"));
        station.kind = QStringLiteral("radioStation");
        await(active_->startRadio(QStringLiteral("fake"), station.id, { QStringLiteral("fake"), station }));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("offline-1"));
        QVERIFY(playback_->isRadio());
        QVERIFY(playback_->awaitsStation());
        QCOMPARE(active_->context().playlist.id, QStringLiteral("wave"));

        QFile::remove(down);
        QSignalSpy loaded(sources_.get(), &ViewModel::Sources::playlistsLoaded);
        sources_->refresh(QStringLiteral("fake"));
        QVERIFY(loaded.wait(10000));
        QTRY_VERIFY(!playback_->awaitsStation());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("offline-1"));
        qunsetenv("CLOUDMUS_FAKE_OFFLINE_FILE");
    }

    // Another radio playing, and a station started with no network: what's
    // downloaded of the new one's source plays in its place.
    void aStationStartedOfflineOverAnotherRadioPlaysDownloadedTracks()
    {
        const QString down = temp_->filePath(QStringLiteral("network-down"));
        qputenv("CLOUDMUS_FAKE_OFFLINE_FILE", down.toUtf8());
        seedCached(QStringLiteral("over-1"));
        seedCached(QStringLiteral("other-radio"));
        start();
        wireOfflineRadio();
        history_.record(QStringLiteral("fake"), track(QStringLiteral("over-1")));
        Playlist other = playlist(QStringLiteral("other-wave"));
        other.kind = QStringLiteral("radioStation");
        active_->setContext({ QStringLiteral("fake"), other });
        playback_->startRadio(
            QStringLiteral("fake"), QStringLiteral("station"), { track(QStringLiteral("other-radio")) });
        QTRY_VERIFY(playback_->hasCurrentTrack());

        QFile(down).open(QIODevice::WriteOnly);
        Playlist station = playlist(QStringLiteral("wave"));
        station.kind = QStringLiteral("radioStation");
        active_->activate({ QStringLiteral("fake"), station }, { }, 0);
        QTRY_COMPARE(active_->context().playlist.id, QStringLiteral("wave"));
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("over-1"));
        qunsetenv("CLOUDMUS_FAKE_OFFLINE_FILE");
    }

    // A service known to be offline isn't asked for a station (with no
    // network the asking can time out instead of failing): the disk plays.
    // With nothing downloaded of it, that is said — not left silent.
    void aStationOfAnOfflineServiceStartsFromTheDiskOrSaysWhyNot()
    {
        // History outlives the test run: a name of this run's own.
        const QString id = QStringLiteral("known-offline-") + QUuid::createUuid().toString(QUuid::Id128);
        seedCached(id);
        start();
        wireOfflineRadio();
        bool offline = true;
        active_->setOfflineProvider([&offline](const QString&) { return offline; });
        Playlist station = playlist(QStringLiteral("wave"));
        station.kind = QStringLiteral("radioStation");
        QSignalSpy posted(&messages_, &ViewModel::Messages::posted);

        // Nothing of it on the disk that History knows of yet (this cache
        // directory is the test's own).
        QVERIFY(active_->cachedRadioTracks(QStringLiteral("fake"), 5).isEmpty());
        active_->activate({ QStringLiteral("fake"), station }, { }, 0);
        QTRY_COMPARE(posted.size(), 1);
        QCOMPARE(posted.first().first().value<ViewModel::Messages::Kind>(), ViewModel::Messages::Kind::Error);
        QVERIFY(!playback_->hasCurrentTrack());

        history_.record(QStringLiteral("fake"), track(id));
        active_->activate({ QStringLiteral("fake"), station }, { }, 0);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, id);
        QVERIFY(playback_->awaitsStation()); // the source wasn't asked
        offline = false;
    }

    // A service says "unavailable" of tracks that play later: picking one
    // yourself tries it again, and the mark fades by itself.
    void anUnavailableTrackIsTriedAgainWhenPicked()
    {
        start();
        playback_->loadQueue(QStringLiteral("fake"), { track(QStringLiteral("a")), track(QStringLiteral("b")) }, 0);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        playback_->setUnavailable(QStringLiteral("fake"), QStringLiteral("b"));
        QVERIFY(playback_->isUnavailable(QStringLiteral("fake"), QStringLiteral("b")));
        QSignalSpy again(playback_.get(), &Playback::PlaybackController::trackAvailableAgain);
        playback_->playAt(1);
        QVERIFY(!playback_->isUnavailable(QStringLiteral("fake"), QStringLiteral("b")));
        QCOMPARE(again.size(), 1);
    }

    // A station is told what played lately from its source — as far back
    // as that source's setting says — to keep it from playing that again.
    void aRadioIsStartedWithTheTracksPlayedLately()
    {
        start();
        QCOMPARE(settings_->sourceRadioRepeatGap(QStringLiteral("fake")), Config::Settings::kDefaultRadioRepeatGap);
        const auto heard = [this](const QString& sourceId, const QString& id) {
            Track track;
            track.id = id;
            track.title = QStringLiteral("Title of ") + id;
            history_.record(sourceId, track);
        };
        heard(QStringLiteral("fake"), QStringLiteral("heard-1"));
        heard(QStringLiteral("fake"), QStringLiteral("heard-2"));
        heard(QStringLiteral("fake"), QStringLiteral("heard-3"));
        heard(QStringLiteral("another"), QStringLiteral("heard-elsewhere"));
        heard(QStringLiteral("fake"), QStringLiteral("heard-2")); // once more: counted once, as the latest
        QCOMPARE(history_.recentTrackIds(QStringLiteral("fake"), 2),
            (QStringList { QStringLiteral("heard-2"), QStringLiteral("heard-3") }));

        settings_->setSourceRadioRepeatGap(QStringLiteral("fake"), 2);
        Playlist station = playlist(QStringLiteral("recent-check"));
        station.kind = QStringLiteral("radioStation");
        active_->activate({ QStringLiteral("fake"), station }, { }, 0);
        // The fake station plays back what it was told.
        QTRY_COMPARE(playback_->queue().size(), 2);
        QCOMPARE(playback_->queue()[0].track.id, QStringLiteral("recent:heard-2"));
        QCOMPARE(playback_->queue()[1].track.id, QStringLiteral("recent:heard-3"));
        // ...and the titles, for a source to tell other versions of these.
        QCOMPARE(playback_->queue()[0].track.title, QStringLiteral("recent:Title of heard-2"));

        settings_->setSourceRadioRepeatGap(QStringLiteral("fake"), 9999);
        QCOMPARE(settings_->sourceRadioRepeatGap(QStringLiteral("fake")), Config::Settings::kMaxRadioRepeatGap);

        // Made anew, a radio's queue is a new station's, with the settings
        // as they are now.
        settings_->setSourceRadioRepeatGap(QStringLiteral("fake"), 1);
        active_->restartRadio();
        QTRY_COMPARE(playback_->queue().size(), 1);
        QCOMPARE(playback_->queue()[0].track.id, QStringLiteral("recent:heard-2"));
    }

    // A repeat gap in days reaches past the count of tracks, never short
    // of it.
    void theRecentTracksReachBackSoManyDaysIfThatIsMore()
    {
        const QString sourceId = QStringLiteral("days-%1").arg(QDateTime::currentMSecsSinceEpoch());
        for (const QString& id : { QStringLiteral("a"), QStringLiteral("b"), QStringLiteral("c") }) {
            Track track;
            track.id = id;
            history_.record(sourceId, track);
        }
        const QDateTime now = QDateTime::currentDateTimeUtc();
        QCOMPARE(history_.recentTrackIds(sourceId, 1, now.addDays(-1)),
            (QStringList { QStringLiteral("c"), QStringLiteral("b"), QStringLiteral("a") }));
        QCOMPARE(history_.recentTrackIds(sourceId, 2, now.addDays(1)),
            (QStringList { QStringLiteral("c"), QStringLiteral("b") }));

        settings_->setSourceRadioRepeatDays(sourceId, 9999);
        QCOMPARE(settings_->sourceRadioRepeatDays(sourceId), Config::Settings::kMaxRadioRepeatDays);
    }

    // Listening to one source doesn't push another's tracks out of History,
    // and so out of what its radio keeps from repeating.
    void historyIsCappedPerSource()
    {
        Track kept;
        kept.id = QStringLiteral("kept");
        history_.record(QStringLiteral("quiet"), kept);
        for (int i = 0; i <= Config::Settings::kMaxRadioRepeatGap; ++i) {
            Track track;
            track.id = QStringLiteral("busy-%1").arg(i);
            history_.record(QStringLiteral("busy"), track);
        }
        QCOMPARE(history_.recentTrackIds(QStringLiteral("quiet"), 1), QStringList { QStringLiteral("kept") });
        QCOMPARE(history_.recentTrackIds(QStringLiteral("busy"), Config::Settings::kMaxRadioRepeatGap + 1).size(),
            Config::Settings::kMaxRadioRepeatGap);
    }

    void refreshingActivePlaylistUpdatesQueueWithoutStoppingPlayback()
    {
        start();
        await(active_->activateAndPlay(QStringLiteral("fake"), playlist(QStringLiteral("p1"))));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));
        QVERIFY(active_->canRefresh());
        QVERIFY(!active_->isRadio());

        // Replacing the queue moves the playing track to its new row without
        // interrupting playback.
        const QVector<Playback::QueueEntry> reordered {
            { QStringLiteral("fake"), track(QStringLiteral("t2")) },
            { QStringLiteral("fake"), track(QStringLiteral("t1")) },
            { QStringLiteral("fake"), track(QStringLiteral("t3")) },
        };
        playback_->replaceQueue(reordered);
        QCOMPARE(playback_->queue().size(), 3);
        QCOMPARE(playback_->currentIndex(), 1);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));

        // If the playing track left the refreshed playlist, it stays in place
        // so playback never cuts out.
        const QVector<Playback::QueueEntry> withoutCurrent {
            { QStringLiteral("fake"), track(QStringLiteral("t2")) },
            { QStringLiteral("fake"), track(QStringLiteral("t3")) },
        };
        playback_->replaceQueue(withoutCurrent);
        QCOMPARE(playback_->queue().size(), 3);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));

        // Explicit refresh re-fetches from the source and updates the queue.
        QSignalSpy loading(active_.get(), &ViewModel::ActivePlaylist::loadingChanged);
        active_->refresh();
        QTRY_VERIFY(!active_->isLoading() && loading.count() >= 2);
        QCOMPARE(playback_->queue().size(), 2);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));
    }

    void activePlaylistMirrorsAndSavesManualQueueEdits()
    {
        start();
        const QString fake = QStringLiteral("fake");
        active_->activate({ fake, playlist(QStringLiteral("p1")) },
            { { fake, track(QStringLiteral("t1")) }, { fake, track(QStringLiteral("t2")) },
                { fake, track(QStringLiteral("t3")) } },
            0);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QVERIFY(playback_->moveInQueue(playback_->queue()[2].uid, playback_->queue()[0].uid));
        QVERIFY(playback_->removeFromQueue(playback_->queue()[2].uid));
        QCOMPARE(settings_->lastActiveTrackIndex(), 1);
        QCOMPARE(active_->entries().size(), 2);
        QCOMPARE(active_->entries()[0].track.id, QStringLiteral("t3"));
        QCOMPARE(active_->entries()[1].track.id, QStringLiteral("t1"));

        QSignalSpy loading(active_.get(), &ViewModel::ActivePlaylist::loadingChanged);
        active_->refresh();
        QTRY_VERIFY(!active_->isLoading() && loading.count() >= 2);
        QCOMPARE(active_->entries().size(), 1);
        QCOMPARE(active_->entries()[0].track.id, QStringLiteral("t1"));
        QCOMPARE(settings_->lastActiveTrackIndex(), 0);

        playback_->stop();
        QVERIFY(playback_->removeFromQueue(playback_->queue()[0].uid));
        QVERIFY(active_->entries().isEmpty());
        loading.clear();
        active_->refresh();
        QTRY_VERIFY(!active_->isLoading() && loading.count() >= 2);
        QVERIFY(active_->entries().isEmpty());
        QFile cache(temp_->filePath(QStringLiteral("active-playlist.json")));
        QVERIFY(cache.open(QIODevice::ReadOnly));
        const auto rows = QJsonDocument::fromJson(cache.readAll()).object().value(QStringLiteral("tracks"));
        QVERIFY(rows.isArray());
        QVERIFY(rows.toArray().isEmpty());
    }

    void playNowContinuesTheCurrentTrackAndInsertsAfterIt()
    {
        const QString fake = QStringLiteral("fake");
        const QString a = QStringLiteral("a");
        const QString b = QStringLiteral("b");
        const QString c = QStringLiteral("c");
        seedCached(a);
        seedCached(b);
        start();
        playback_->setVolume(0);
        ViewModel::Downloads downloads(*sourceManager_, *session_, trackStates_, coverArtCache_, *settings_, messages_);
        ViewModel::TrackActions actions(*sourceManager_, *active_, downloads, *editing_);
        active_->activate({ fake, playlist(QStringLiteral("p1")) }, { { fake, track(a) }, { fake, track(c) } }, 0);
        QTRY_VERIFY(playback_->isPlaying());

        QSignalSpy queueChanged(playback_.get(), &Playback::PlaybackController::queueChanged);
        actions.playNow(fake, track(a));
        QCOMPARE(queueChanged.size(), 0);
        playback_->togglePause();
        QVERIFY(!playback_->isPlaying());
        actions.playNow(fake, track(a));
        QVERIFY(playback_->isPlaying());
        QCOMPARE(queueChanged.size(), 0);

        actions.playNow(fake, track(b));
        QCOMPARE(queueIds(), (QStringList { a, b, c }));
        QVERIFY(playback_->queue()[1].userQueued);
        QTRY_VERIFY(playback_->isPlaying());
        playback_->togglePause();
        actions.playNow(fake, track(c));
        QCOMPARE(queueIds(), (QStringList { a, b, c, c }));
        QTRY_COMPARE(playback_->currentTrack().id, c);
        playback_->stop();
        actions.playNow(fake, track(a));
        QCOMPARE(queueIds(), (QStringList { a, b, c, a, c }));
        QTRY_COMPARE(playback_->currentTrack().id, a);
        QCOMPARE(playback_->currentIndex(), 3);
    }

    void playNowTwiceWhileStartingFollowsTheNewHead()
    {
        const QString fake = QStringLiteral("fake");
        const QString a = QStringLiteral("a");
        const QString b = QStringLiteral("b");
        const QString c = QStringLiteral("c");
        start();
        active_->activate({ fake, playlist(QStringLiteral("p1")) }, { { fake, track(a) }, { fake, track(b) } }, 1);
        QVERIFY(playback_->isStarting());
        active_->playNow(fake, track(b));
        QCOMPARE(queueIds(), (QStringList { a, b }));
        active_->playNow(fake, track(c));
        QCOMPARE(queueIds(), (QStringList { a, b, c }));
        QCOMPARE(playback_->playOrderHead(), 2);

        active_->playNow(fake, track(a));
        QCOMPARE(queueIds(), (QStringList { a, b, c, a }));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentIndex(), 3);
        QCOMPARE(playback_->currentTrack().id, a);
    }

    void insertionKeepsRestoredTracks_data()
    {
        QTest::addColumn<int>("action");
        QTest::addColumn<bool>("radio");
        QTest::newRow("play-now") << 0 << false;
        QTest::newRow("play-next") << 1 << false;
        QTest::newRow("add-to-queue") << 2 << false;
        QTest::newRow("restored-radio") << 0 << true;
    }

    void insertionKeepsRestoredTracks()
    {
        QFETCH(int, action);
        QFETCH(bool, radio);
        const QString fake = QStringLiteral("fake");
        const QString a = QStringLiteral("a");
        const QString b = QStringLiteral("b");
        const QString c = QStringLiteral("c");
        const QString found = QStringLiteral("found");
        auto header = playlist(QStringLiteral("p1"));
        if (radio)
            header.kind = QStringLiteral("radioStation");
        const QVector<Playback::QueueEntry> tracks { { fake, track(a) }, { fake, track(b) }, { fake, track(c) } };
        start();
        active_->setContext({ fake, header });
        if (radio)
            playback_->loadRadioQueue(fake, QStringLiteral("station"), tracks, 1);
        else
            playback_->loadQueue(tracks, 1);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        restartApp();
        settings_->setResumePlaybackAtStartup(false);
        start(false);
        QVERIFY(!playback_->hasCurrentTrack());
        QCOMPARE(active_->savedRow(), 1);
        ViewModel::Preload preload(*playback_, *settings_);
        ViewModel::Caching caching(*playback_, coverArtCache_, *settings_);
        ViewModel::ActiveTracks model(*active_, *playback_, trackStates_, preload, caching, coverArtCache_);
        QCOMPARE(model.index(1).data(ViewModel::ActiveTracks::UidRole).toULongLong(), 0u);
        QVERIFY(!model.index(1).data(ViewModel::ActiveTracks::PlayedRole).toBool());
        QVERIFY(!model.index(1).data(ViewModel::ActiveTracks::EditableRole).toBool());
        QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
        QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);
        if (action == 0)
            active_->playNow(fake, track(found));
        else if (action == 1)
            active_->playNext(fake, track(found));
        else
            active_->addToQueue(fake, track(found));
        QCOMPARE(queueIds(), action == 2 ? (QStringList { a, b, c, found }) : (QStringList { a, b, found, c }));
        QCOMPARE(active_->context().playlist.id, header.id);
        QCOMPARE(playback_->isRadio(), radio);
        QCOMPARE(playback_->queue()[playback_->playOrderHead()].track.id, found);
        QCOMPARE(reset.size(), 0);
        // The rows listed before are the queue's now, not new ones.
        QCOMPARE(removed.size(), 0);
    }

    void playNowInRunningRadioKeepsTheStation()
    {
        const QString fake = QStringLiteral("fake");
        const QString a = QStringLiteral("a");
        const QString b = QStringLiteral("b");
        const QString found = QStringLiteral("found");
        const QString station = QStringLiteral("station");
        auto header = playlist(QStringLiteral("p1"));
        header.kind = QStringLiteral("radioStation");
        start();
        active_->setContext({ fake, header });
        playback_->loadRadioQueue(fake, station, { { fake, track(a) }, { fake, track(b) } }, 0);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        active_->playNow(fake, track(found));
        QTRY_COMPARE(playback_->currentTrack().id, found);
        QCOMPARE(queueIds(), (QStringList { a, found, b }));
        QVERIFY(playback_->isRadio());
        QVERIFY(playback_->queue()[1].userQueued);
        QCOMPARE(settings_->lastActiveTrackId(), a);
        playback_->handleTracksAdded(fake, { station, { track(QStringLiteral("more")) }, false });
        QCOMPARE(playback_->queue().size(), 4);
    }

    void rowsFollowShuffleAndTheStoredSongSurvivesRestart()
    {
        const QString fake = QStringLiteral("fake");
        const QString a = QStringLiteral("t1");
        const QString b = QStringLiteral("t2");
        const QString c = QStringLiteral("t3");
        const QString found = QStringLiteral("found");
        start();
        active_->activate({ fake, playlist(QStringLiteral("p1")) },
            { { fake, track(a) }, { fake, track(b) }, { fake, track(c) } }, 1);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(active_->currentRow(), 1);
        QSignalSpy changed(active_.get(), &ViewModel::ActivePlaylist::entriesChanged);
        playback_->setShuffle(true);
        QCOMPARE(changed.size(), 1);
        QCOMPARE(active_->currentRow(), 0);
        QCOMPARE(active_->savedRow(), 0);
        QCOMPARE(active_->entries().first().track.id, b);
        QCOMPARE(settings_->lastActiveTrackIndex(), 1);

        active_->playNow(fake, track(found));
        QTRY_COMPARE(playback_->currentTrack().id, found);
        QCOMPARE(active_->currentRow(), 1);
        QCOMPARE(active_->entries()[1].track.id, found);
        QCOMPARE(queueIds(), (QStringList { a, b, found, c }));
        const int target = active_->rowForQueueIndex(3);
        QCOMPARE(active_->entries()[target].track.id, c);
        active_->playRow(target);
        QTRY_COMPARE(playback_->currentTrack().id, c);
        QCOMPARE(playback_->currentIndex(), 3);
        QCOMPARE(settings_->lastActiveTrackIndex(), 2);

        playback_->setShuffle(false);
        QCOMPARE(active_->currentRow(), 3);
        QCOMPARE(active_->savedRow(), 3);
        QCOMPARE(settings_->lastActiveTrackIndex(), 2);
        restartApp();
        settings_->setResumePlaybackAtStartup(false);
        start(false);
        QCOMPARE(active_->entries().size(), 3);
        QCOMPARE(active_->entries()[0].track.id, a);
        QCOMPARE(active_->entries()[1].track.id, b);
        QCOMPARE(active_->entries()[2].track.id, c);
        QCOMPARE(active_->savedEntry()->track.id, c);
        QCOMPARE(active_->savedRow(), 2);
    }

    void shufflingIsToldOfAtOnce()
    {
        using Model = ViewModel::ActiveTracks;
        const QString fake = QStringLiteral("fake");
        start();
        ViewModel::Preload preload(*playback_, *settings_);
        ViewModel::Caching caching(*playback_, coverArtCache_, *settings_);
        Model model(*active_, *playback_, trackStates_, preload, caching, coverArtCache_);
        QVector<Playback::QueueEntry> tracks;
        for (int i = 0; i < 40; ++i)
            tracks.append({ fake, track(QStringLiteral("t%1").arg(i)) });
        active_->activate({ fake, playlist(QStringLiteral("p1")) }, tracks, 20);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
        QSignalSpy moved(&model, &QAbstractItemModel::rowsMoved);
        playback_->setShuffle(true);
        QCOMPARE(reset.size(), 1);
        QCOMPARE(moved.size(), 0);
        const auto rows = active_->entries();
        for (int row = 0; row < rows.size(); ++row) {
            QCOMPARE(model.index(row).data(Model::UidRole).toULongLong(), rows[row].uid);
            QCOMPARE(model.index(row).data(Model::TrackIdRole).toString(), rows[row].track.id);
        }
        QVERIFY(model.index(0).data(Model::IsCurrentRole).toBool());

        // All the rows a jump goes past are told of as one change.
        QSignalSpy changed(&model, &QAbstractItemModel::dataChanged);
        active_->playRow(39);
        QTRY_COMPARE(active_->currentRow(), 39);
        int played = 0;
        for (const auto& change : changed)
            played += change[2].value<QList<int>>().contains(Model::PlayedRole) ? 1 : 0;
        QCOMPARE_LE(played, 2);
        QVERIFY(model.index(38).data(Model::PlayedRole).toBool());
    }

    void activeRowsUseQueueIdentityAndNotifyOnlyChangedPlaybackRoles()
    {
        using Model = ViewModel::ActiveTracks;
        const QString fake = QStringLiteral("fake");
        const QString copy = QStringLiteral("copy");
        start();
        ViewModel::Preload preload(*playback_, *settings_);
        ViewModel::Caching caching(*playback_, coverArtCache_, *settings_);
        Model model(*active_, *playback_, trackStates_, preload, caching, coverArtCache_);
        active_->activate({ fake, playlist(QStringLiteral("p1")) },
            { { fake, track(copy) }, { fake, track(copy) }, { fake, track(QStringLiteral("tail")) } }, 0);
        QTRY_VERIFY(playback_->hasCurrentTrack());
        const QPersistentModelIndex first(model.index(0));
        const QPersistentModelIndex second(model.index(1));
        const QPersistentModelIndex tail(model.index(2));
        const quint64 firstUid = first.data(Model::UidRole).toULongLong();
        const quint64 secondUid = second.data(Model::UidRole).toULongLong();
        QVERIFY(firstUid != secondUid);
        QCOMPARE(model.roleNames().value(Model::UidRole), QByteArray("uid"));
        QCOMPARE(model.roleNames().value(Model::PlayedRole), QByteArray("played"));
        QCOMPARE(model.roleNames().value(Model::EditableRole), QByteArray("editable"));
        QVERIFY(!first.data(Model::EditableRole).toBool());
        QVERIFY(second.data(Model::EditableRole).toBool());

        QList<QPair<int, QList<int>>> playbackChanges;
        connect(&model, &QAbstractItemModel::dataChanged, this,
            [&](const QModelIndex& first, const QModelIndex&, const QList<int>& roles) {
                if (roles.contains(Model::IsCurrentRole) || roles.contains(Model::PlayedRole)
                    || roles.contains(Model::EditableRole))
                    playbackChanges.append({ first.row(), roles });
            });
        active_->playRow(1);
        QVERIFY(playback_->isStarting());
        QVERIFY(!first.data(Model::EditableRole).toBool());
        QVERIFY(!second.data(Model::EditableRole).toBool());
        QVERIFY(!first.data(Model::PlayedRole).toBool());
        QCOMPARE(playbackChanges.size(), 1);
        QCOMPARE(playbackChanges[0].first, 1);
        QCOMPARE(playbackChanges[0].second, QList<int> { Model::EditableRole });
        QTRY_COMPARE(playback_->currentIndex(), 1);
        QVERIFY(first.data(Model::PlayedRole).toBool());
        QVERIFY(first.data(Model::EditableRole).toBool());
        QVERIFY(!second.data(Model::PlayedRole).toBool());
        QCOMPARE(playbackChanges.size(), 3);
        QCOMPARE(playbackChanges[1].first, 0);
        QCOMPARE(playbackChanges[1].second, (QList<int> { Model::IsCurrentRole, Model::PlayedRole, Model::EditableRole }));
        QCOMPARE(playbackChanges[2].first, 1);
        QCOMPARE(playbackChanges[2].second, QList<int> { Model::IsCurrentRole });

        QSignalSpy reset(&model, &QAbstractItemModel::modelReset);
        QSignalSpy moved(&model, &QAbstractItemModel::rowsMoved);
        QSignalSpy removed(&model, &QAbstractItemModel::rowsRemoved);
        QSignalSpy inserted(&model, &QAbstractItemModel::rowsInserted);
        QVERIFY(!active_->canMoveToPlayNext(secondUid)); // it plays
        QVERIFY(!active_->canMoveToPlayNext(tail.data(Model::UidRole).toULongLong())); // it's next already
        QVERIFY(active_->canMoveToPlayNext(firstUid));
        QVERIFY(active_->moveInQueue(firstUid, 0));
        QCOMPARE(moved.size(), 1);
        QCOMPARE(first.row(), 2);
        QCOMPARE(second.row(), 0);
        QCOMPARE(first.data(Model::UidRole).toULongLong(), firstUid);
        QVERIFY(!first.data(Model::PlayedRole).toBool());
        QVERIFY(active_->removeFromQueue(firstUid));
        QCOMPARE(removed.size(), 1);
        QVERIFY(!first.isValid());
        active_->playNext(fake, track(copy));
        QCOMPARE(inserted.size(), 1);
        QCOMPARE(model.rowCount(), 3);
        QCOMPARE(reset.size(), 0);
        QVERIFY(!active_->removeFromQueue(secondUid));
        playbackChanges.clear();
        playback_->stop();
        QVERIFY(second.data(Model::EditableRole).toBool());
        QCOMPARE(playbackChanges.size(), 1);
        QCOMPARE(playbackChanges[0].first, 0);
        QCOMPARE(playbackChanges[0].second, QList<int> { Model::EditableRole });
    }

    void refreshingActivePlaylistKeepsUserQueuedTracks()
    {
        start();
        const QString fake = QStringLiteral("fake");
        await(active_->activateAndPlay(fake, playlist(QStringLiteral("p1"))));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        active_->playNext(fake, track(QStringLiteral("mine")));
        active_->addToQueue(fake, track(QStringLiteral("tail")));
        QCOMPARE(playback_->queue().size(), 4);

        QSignalSpy loading(active_.get(), &ViewModel::ActivePlaylist::loadingChanged);
        active_->refresh();
        QTRY_VERIFY(!active_->isLoading() && loading.count() >= 2);
        QCOMPARE(queueIds(),
            (QStringList { QStringLiteral("t1"), QStringLiteral("mine"), QStringLiteral("t2"), QStringLiteral("tail") }));
        QCOMPARE(playback_->currentIndex(), 0);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));
    }

    void userQueuedTrackWithSameIdAsPlaylistRowSurvivesRefreshOnce()
    {
        start();
        const QString fake = QStringLiteral("fake");
        await(active_->activateAndPlay(fake, playlist(QStringLiteral("p1"))));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        active_->playNext(fake, track(QStringLiteral("t2")));
        QCOMPARE(queueIds(), (QStringList { QStringLiteral("t1"), QStringLiteral("t2"), QStringLiteral("t2") }));

        QSignalSpy loading(active_.get(), &ViewModel::ActivePlaylist::loadingChanged);
        active_->refresh();
        QTRY_VERIFY(!active_->isLoading() && loading.count() >= 2);
        QCOMPARE(queueIds(), (QStringList { QStringLiteral("t1"), QStringLiteral("t2"), QStringLiteral("t2") }));
        QVERIFY(!playback_->queue()[0].userQueued);
        QVERIFY(playback_->queue()[1].userQueued);
        QVERIFY(!playback_->queue()[2].userQueued);
        QCOMPARE(playback_->currentIndex(), 0);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));

        loading.clear();
        active_->refresh();
        QTRY_VERIFY(!active_->isLoading() && loading.count() >= 2);
        QCOMPARE(queueIds(), (QStringList { QStringLiteral("t1"), QStringLiteral("t2"), QStringLiteral("t2") }));
        QVERIFY(!playback_->queue()[0].userQueued);
        QVERIFY(playback_->queue()[1].userQueued);
        QVERIFY(!playback_->queue()[2].userQueued);
    }

    void shuffledEnqueueNextStaysNextAfterRefresh()
    {
        start();
        const QString fake = QStringLiteral("fake");
        await(active_->activateAndPlay(fake, playlist(QStringLiteral("p1"))));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        playback_->setShuffle(true);
        QVERIFY(playback_->shuffleActive());
        active_->playNext(fake, track(QStringLiteral("mine")));
        QCOMPARE(playback_->queue()[playback_->neighborIndex(1)].track.id, QStringLiteral("mine"));

        QSignalSpy loading(active_.get(), &ViewModel::ActivePlaylist::loadingChanged);
        active_->refresh();
        QTRY_VERIFY(!active_->isLoading() && loading.count() >= 2);
        QVERIFY(playback_->shuffleActive());
        const int nextAfterRefresh = playback_->neighborIndex(1);
        QVERIFY(nextAfterRefresh >= 0);
        QCOMPARE(playback_->queue()[nextAfterRefresh].track.id, QStringLiteral("mine"));

        QVector<Playback::QueueEntry> grown {
            { fake, track(QStringLiteral("t1")) },
            { fake, track(QStringLiteral("t2")) },
        };
        for (int i = 0; i < 10; ++i)
            grown.append({ fake, track(QStringLiteral("extra-%1").arg(i)) });
        playback_->replaceQueue(grown);
        const int nextAfterGrow = playback_->neighborIndex(1);
        QVERIFY(nextAfterGrow >= 0);
        QCOMPARE(playback_->queue()[nextAfterGrow].track.id, QStringLiteral("mine"));

        QSignalSpy changed(playback_.get(), &Playback::PlaybackController::trackChanged);
        playback_->next();
        QTRY_COMPARE(changed.count(), 1);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("mine"));
    }

    void openedLocalFileSurvivesActiveRefresh()
    {
        const QString localPath = temp_->filePath(QStringLiteral("opened.wav"));
        {
            QFile file(localPath);
            QVERIFY(file.open(QIODevice::WriteOnly));
            file.write(FakeUpstream::silence(30));
        }
        const QString localUrl = QUrl::fromLocalFile(localPath).toString();

        start();
        playback_->setVolume(0);
        await(active_->activateAndPlay(QStringLiteral("fake"), playlist(QStringLiteral("p1"))));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));

        active_->playLocalInput(track(QStringLiteral("local-1")), localUrl, /*persistent=*/true);
        QCOMPARE(queueIds(), (QStringList { QStringLiteral("t1"), QStringLiteral("local-1"), QStringLiteral("t2") }));
        QCOMPARE(playback_->currentIndex(), 1);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("local-1"));
        QTRY_VERIFY(playback_->isPlaying());

        QSignalSpy loading(active_.get(), &ViewModel::ActivePlaylist::loadingChanged);
        active_->refresh();
        QTRY_VERIFY(!active_->isLoading() && loading.count() >= 2);
        QCOMPARE(queueIds(), (QStringList { QStringLiteral("t1"), QStringLiteral("local-1"), QStringLiteral("t2") }));
        QCOMPARE(playback_->currentIndex(), 1);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("local-1"));
        QCOMPARE(playback_->queue()[1].localInput, localUrl);
        QVERIFY(playback_->queue()[1].persistentInput);

        // Also survives when no longer the current (pinned) track.
        playback_->playAt(0);
        QTRY_COMPARE(playback_->currentTrack().id, QStringLiteral("t1"));
        loading.clear();
        active_->refresh();
        QTRY_VERIFY(!active_->isLoading() && loading.count() >= 2);
        QCOMPARE(queueIds(), (QStringList { QStringLiteral("t1"), QStringLiteral("local-1"), QStringLiteral("t2") }));
        QCOMPARE(playback_->currentIndex(), 0);
        QCOMPARE(playback_->queue()[1].localInput, localUrl);
        QVERIFY(playback_->queue()[1].persistentInput);
    }

    void reorderingQueueWhileCheckingReachabilityKeepsTargetTrack()
    {
        start();
        const QString fake = QStringLiteral("fake");
        await(active_->activateAndPlay(fake, playlist(QStringLiteral("p1"))));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        playback_->setReachableCheck([this](QString id) -> Rpc::Task<bool> {
            co_await Rpc::catalogListPlaylists(*sourceManager_->client(id));
            co_return true;
        });

        QSignalSpy changed(playback_.get(), &Playback::PlaybackController::trackChanged);
        playback_->playAt(1); // t2
        QVERIFY(playback_->isStarting());
        playback_->replaceQueue({ { fake, track(QStringLiteral("t2")) }, { fake, track(QStringLiteral("t1")) } });
        QTRY_COMPARE(changed.count(), 1);
        QCOMPARE(playback_->currentIndex(), 0);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));
    }

    void shrinkingQueueWhileCheckingReachabilityKeepsTargetTrack()
    {
        start();
        const QString fake = QStringLiteral("fake");
        playback_->setReachableCheck([this](QString id) -> Rpc::Task<bool> {
            co_await Rpc::catalogListPlaylists(*sourceManager_->client(id));
            co_return true;
        });
        QTRY_VERIFY(sourceManager_->client(fake) && sourceManager_->client(fake)->available());
        playback_->loadQueue(
            { { fake, track(QStringLiteral("t1")) }, { fake, track(QStringLiteral("t2")) },
                { fake, track(QStringLiteral("t3")) } },
            2);
        QVERIFY(playback_->isStarting());
        playback_->replaceQueue({ { fake, track(QStringLiteral("t3")) } });
        QVERIFY(!playback_->hasCurrentTrack());
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentIndex(), 0);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t3"));
    }

    void replaceQueueWhilePlaybackPlayIsInFlightKeepsTargetTrack()
    {
        start();
        const QString fake = QStringLiteral("fake");
        await(active_->activateAndPlay(fake, playlist(QStringLiteral("p1"))));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));

        // Reordered while playback.play is suspended in flight.
        QSignalSpy changed(playback_.get(), &Playback::PlaybackController::trackChanged);
        playback_->playAt(1); // t2
        QVERIFY(playback_->isStarting());
        playback_->replaceQueue({ { fake, track(QStringLiteral("t2")) }, { fake, track(QStringLiteral("t1")) } });
        QTRY_COMPARE(changed.count(), 1);
        QCOMPARE(playback_->currentIndex(), 0);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t2"));

        // Removed from refreshed entries while playback.play is suspended in flight.
        changed.clear();
        playback_->playAt(1); // t1
        QVERIFY(playback_->isStarting());
        playback_->replaceQueue({ { fake, track(QStringLiteral("t3")) }, { fake, track(QStringLiteral("t2")) } });
        QTRY_COMPARE(changed.count(), 1);
        QCOMPARE(queueIds(), (QStringList { QStringLiteral("t3"), QStringLiteral("t2"), QStringLiteral("t1") }));
        QCOMPARE(playback_->currentIndex(), 2);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));
    }

    void refreshingActiveRadioReloadsWave()
    {
        seedCached(QStringLiteral("recent:heard-2"));
        start();
        playback_->setVolume(0);
        history_.record(QStringLiteral("fake"), track(QStringLiteral("heard-1")));
        history_.record(QStringLiteral("fake"), track(QStringLiteral("heard-2")));
        settings_->setSourceRadioRepeatGap(QStringLiteral("fake"), 2);
        Playlist station = playlist(QStringLiteral("recent-check"));
        station.kind = QStringLiteral("radioStation");
        active_->activate({ QStringLiteral("fake"), station }, { }, 0);
        QTRY_COMPARE(playback_->queue().size(), 2);
        QTRY_VERIFY(playback_->isPlaying());
        QVERIFY(active_->isRadio());
        QVERIFY(active_->canRefresh());

        settings_->setSourceRadioRepeatGap(QStringLiteral("fake"), 1);
        active_->refresh();
        QTRY_COMPARE(playback_->queue().size(), 1);
        QCOMPARE(playback_->queue()[0].track.id, QStringLiteral("recent:heard-2"));
    }

    void refreshingOpenRadioPageLeavesPlaybackAlone()
    {
        start();
        const QString fake = QStringLiteral("fake");
        await(active_->activateAndPlay(fake, playlist(QStringLiteral("p1"))));
        QTRY_VERIFY(playback_->hasCurrentTrack());
        ViewModel::OpenPlaylist open(*sourceManager_, trackStates_, coverArtCache_, history_, *active_, *editing_,
            messages_, *playlistTracks_);
        Playlist station = playlist(QStringLiteral("recent-check"));
        station.kind = QStringLiteral("radioStation");
        open.open(fake, station);
        QVERIFY(!open.context().canRefresh());

        QSignalSpy contextChanged(active_.get(), &ViewModel::ActivePlaylist::contextChanged);
        QSignalSpy startingRadio(active_.get(), &ViewModel::ActivePlaylist::startingRadioChanged);
        open.refresh();
        QVERIFY(!active_->isStartingRadio());
        QCOMPARE(startingRadio.count(), 0);
        // Drain any RPCs queued on the fake backend before checking state.
        await(Rpc::catalogListPlaylists(*sourceManager_->client(fake)));
        QCOMPARE(active_->context().playlist.id, QStringLiteral("p1"));
        QCOMPARE(contextChanged.count(), 0);
        QCOMPARE(playback_->currentTrack().id, QStringLiteral("t1"));
        QVERIFY(!playback_->isRadio());
    }

    void activeRadioCanOnlyRefreshWhilePlaying()
    {
        seedCached(QStringLiteral("recent:heard-2"));
        start();
        playback_->setVolume(0);
        const QString fake = QStringLiteral("fake");
        history_.record(fake, track(QStringLiteral("heard-1")));
        history_.record(fake, track(QStringLiteral("heard-2")));
        settings_->setSourceRadioRepeatGap(fake, 2);
        Playlist station = playlist(QStringLiteral("recent-check"));
        station.kind = QStringLiteral("radioStation");

        QSignalSpy canRefreshSpy(active_.get(), &ViewModel::ActivePlaylist::canRefreshChanged);
        active_->activate({ fake, station }, { }, 0);
        QTRY_COMPARE(playback_->queue().size(), 2);
        QTRY_VERIFY(playback_->isPlaying());
        QVERIFY(active_->isRadio());
        QVERIFY(active_->canRefresh());
        QVERIFY(canRefreshSpy.count() >= 1);

        // Paused: cannot refresh, refresh() starts nothing.
        canRefreshSpy.clear();
        playback_->togglePause();
        QVERIFY(!playback_->isPlaying());
        QVERIFY(!active_->canRefresh());
        QCOMPARE(canRefreshSpy.count(), 1);

        settings_->setSourceRadioRepeatGap(fake, 1);
        QSignalSpy startingRadio(active_.get(), &ViewModel::ActivePlaylist::startingRadioChanged);
        active_->refresh();
        QVERIFY(!active_->isStartingRadio());
        QCOMPARE(startingRadio.count(), 0);
        await(Rpc::catalogListPlaylists(*sourceManager_->client(fake)));
        QCOMPARE(playback_->queue().size(), 2);

        // Resumed: canRefresh() returns to true and emits canRefreshChanged.
        canRefreshSpy.clear();
        playback_->togglePause();
        QVERIFY(playback_->isPlaying());
        QVERIFY(active_->canRefresh());
        QCOMPARE(canRefreshSpy.count(), 1);

        // Stopped: cannot refresh, refresh() starts nothing.
        canRefreshSpy.clear();
        playback_->stop();
        QVERIFY(!playback_->isPlaying());
        QVERIFY(!active_->canRefresh());
        QCOMPARE(canRefreshSpy.count(), 1);

        active_->refresh();
        QVERIFY(!active_->isStartingRadio());
        QCOMPARE(startingRadio.count(), 0);
        await(Rpc::catalogListPlaylists(*sourceManager_->client(fake)));
        QCOMPARE(playback_->queue().size(), 2);
        QVERIFY(!playback_->hasCurrentTrack());
    }

    void refreshingOpenPlaylistAndArtistKeepsContentWhileLoading()
    {
        start();
        ViewModel::OpenPlaylist open(*sourceManager_, trackStates_, coverArtCache_, history_, *active_, *editing_,
            messages_, *playlistTracks_);
        open.open(QStringLiteral("fake"), playlist(QStringLiteral("p1")));
        QTRY_COMPARE(open.rows().size(), 2);
        QTRY_VERIFY(!open.isLoading());

        QSignalSpy playlistLoading(&open, &ViewModel::OpenPlaylist::loadingChanged);
        open.refresh();
        QCOMPARE(open.rows().size(), 2);
        QTRY_VERIFY(!open.isLoading() && playlistLoading.count() >= 2);
        QCOMPARE(open.rows().size(), 2);

        ViewModel::OpenPlaylist popular(*sourceManager_, trackStates_, coverArtCache_, history_, *active_, *editing_,
            messages_, *playlistTracks_);
        ViewModel::OpenArtist artist(*sourceManager_, coverArtCache_, popular);
        artist.open(QStringLiteral("fake"), QStringLiteral("artist-1"), QStringLiteral("Track Artist"));
        QTRY_VERIFY(artist.hasDetails() && !artist.loading());
        QTRY_COMPARE(popular.rows().size(), 2);

        artist.refresh();
        QVERIFY(artist.loading());
        QVERIFY(artist.hasDetails());
        QCOMPARE(popular.rows().size(), 2);
        QTRY_VERIFY(!artist.loading());
        QCOMPARE(artist.details().name, QStringLiteral("The Artist"));
    }

    void anEditToTheActivePlaylistShowsInItsTracks()
    {
        settings_->setLastActivePlaylist({ QStringLiteral("fake"), QStringLiteral("p1"), QStringLiteral("playlist") });
        start();
        QTRY_COMPARE(active_->entries().size(), 2);
        Track added;
        added.id = QStringLiteral("t3");
        QVERIFY(
            await(editing_->setTrackInPlaylist(QStringLiteral("fake"), added, playlist(QStringLiteral("p1")), true)));
        QCOMPARE(active_->entries().size(), 3);
        QCOMPARE(active_->context().playlist.trackCount, 3);
    }

private:
    void resetApp()
    {
        if (sourceManager_) {
            for (Rpc::RpcClient* client : sourceManager_->clients())
                await(client->shutdown());
        }
        active_.reset();
        playlistTracks_.reset();
        sources_.reset();
        editing_.reset();
        session_.reset();
        playback_.reset();
        sourceManager_.reset();
        settings_.reset();
    }

    // Starts over from what is on disk: settings and the track cache.
    void restartApp()
    {
        resetApp();
        settings_ = std::make_unique<Config::Settings>(temp_->filePath(QStringLiteral("config.ini")));
        settings_->setResumePlaybackAtStartup(true);
        settings_->setWasPlaying(true);
    }

    void seedCached(const QString& trackId) const
    {
        QDir().mkpath(cacheDir());
        QFile file(cacheDir() + QLatin1Char('/') + Playback::TrackCache::keyFor(QStringLiteral("fake"), trackId));
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(FakeUpstream::silence(30));
    }

    QString cacheDir() const { return temp_->filePath(QStringLiteral("tracks")); }

    // As App::Core does: a radio with no network goes on from the disk.
    void wireOfflineRadio()
    {
        playback_->setOfflineRadioProvider(
            [this](const QString& sourceId, int count) { return active_->cachedRadioTracks(sourceId, count); });
    }

    QStringList queueIds() const
    {
        QStringList ids;
        for (const Playback::QueueEntry& entry : playback_->queue())
            ids.append(entry.track.id);
        return ids;
    }

    static Track track(const QString& id)
    {
        Track t;
        t.id = id;
        t.title = id;
        t.durationMs = 180000;
        return t;
    }

    static Playlist playlist(const QString& id)
    {
        Playlist p {};
        p.id = id;
        p.title = id;
        p.kind = QStringLiteral("playlist");
        return p;
    }

    // Everything ActivePlaylist stands on, then the source started and
    // listed.
    void start(bool startSources = true)
    {
        sourceManager_ = std::make_unique<Rpc::SourceManager>();
        playback_ = std::make_unique<Playback::PlaybackController>(*sourceManager_, nullptr, cacheDir());
        session_ = std::make_unique<App::SourceSession>(
            *sourceManager_, *playback_, authStates_, trackStates_, coverArtCache_, messages_);
        editing_ = std::make_unique<App::PlaylistEditing>(*sourceManager_, messages_);
        sources_ = std::make_unique<ViewModel::Sources>(
            *sourceManager_, *session_, authStates_, *editing_, coverArtCache_, *settings_, messages_);
        playlistTracks_ = std::make_unique<App::PlaylistTrackCache>(temp_->filePath(QStringLiteral("playlist-tracks")));
        active_ = std::make_unique<ViewModel::ActivePlaylist>(*playback_, *sourceManager_, trackStates_, coverArtCache_,
            history_, *settings_, *sources_, *editing_, messages_, *playlistTracks_);
        if (startSources) {
            QSignalSpy loaded(sources_.get(), &ViewModel::Sources::playlistsLoaded);
            sourceManager_->startAll();
            QVERIFY(loaded.wait(10000));
        }
    }

    Rpc::AuthStates authStates_;
    Library::TrackStates trackStates_;
    Covers::CoverArtCache coverArtCache_;
    History::PlaybackHistory history_;
    ViewModel::Messages messages_;
    std::unique_ptr<Config::Settings> settings_;
    std::unique_ptr<QTemporaryDir> temp_;
    std::unique_ptr<Rpc::SourceManager> sourceManager_;
    std::unique_ptr<Playback::PlaybackController> playback_;
    std::unique_ptr<App::SourceSession> session_;
    std::unique_ptr<App::PlaylistEditing> editing_;
    std::unique_ptr<ViewModel::Sources> sources_;
    std::unique_ptr<App::PlaylistTrackCache> playlistTracks_;
    std::unique_ptr<ViewModel::ActivePlaylist> active_;
};

QObject* makeActivePlaylistTest() { return new ActivePlaylistTest; }

} // namespace Tests

#include "ActivePlaylistTest.moc"
