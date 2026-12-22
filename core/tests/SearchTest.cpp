#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonObject>
#include <QSignalSpy>
#include <QTest>

#include "Core.h"
#include "FakeBackend.h"
#include "TestSupport.h"

namespace Tests {

namespace {
using Search = ViewModel::Search;
const QString kFirst = QStringLiteral("search-first");
const QString kSecond = QStringLiteral("search-second");
const QString kThird = QStringLiteral("search-third");
}

class SearchTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        Config::Settings settings;
        oldDisabled_ = settings.disabledSearchSources();
        oldContext_ = settings.lastActivePlaylist();
        oldTrack_ = settings.lastActiveTrackId();
        oldRow_ = settings.lastActiveTrackIndex();
        oldPosition_ = settings.lastActivePositionMs();
        oldResume_ = settings.resumePlaybackAtStartup();
        oldPlaying_ = settings.wasPlaying();
        settings.setDisabledSearchSources({});
        settings.setLastActivePlaylist({});
        settings.setResumePlaybackAtStartup(false);
        snapshotPath_ = QFileInfo(settings.filePath()).absolutePath() + QStringLiteral("/active-playlist.json");
        QFile snapshot(snapshotPath_);
        oldSnapshot_ = snapshot.open(QIODevice::ReadOnly) ? snapshot.readAll() : QByteArray();
    }

    void cleanup()
    {
        stop();
        Config::Settings settings;
        settings.setDisabledSearchSources(oldDisabled_);
        settings.setLastActivePlaylist(oldContext_);
        settings.setLastActiveTrack(oldTrack_, oldRow_);
        settings.setLastActivePositionMs(oldPosition_);
        settings.setResumePlaybackAtStartup(oldResume_);
        settings.setWasPlaying(oldPlaying_);
        QFile snapshot(snapshotPath_);
        if (oldSnapshot_.isNull())
            snapshot.remove();
        else if (snapshot.open(QIODevice::WriteOnly))
            snapshot.write(oldSnapshot_);
        installFakeBackendManifest();
    }

    void debouncesAndMergesWithPlayingSourceFirst()
    {
        install(100);
        start();
        QTRY_COMPARE(search().sources().size(), 2);
        using Kind = ViewModel::SidebarModel::Kind;
        const auto& sidebar = core_->sources().model();
        QCOMPARE(sidebar.index(0, 0).data(ViewModel::SidebarModel::KindRole).toInt(), int(Kind::Search));
        QCOMPARE(sidebar.indexForPlaylist({}, QStringLiteral("history")).row(), 1);
        await(core_->activePlaylist().activateAndPlay(kSecond, playlist()));
        QSignalSpy results(&search(), &Search::resultsChanged);
        search().setQuery(QStringLiteral("s"));
        search().setQuery(QStringLiteral("se"));
        search().setQuery(QStringLiteral(" sea "));
        QCOMPARE(search().state(), Search::State::Searching);
        QTRY_COMPARE(search().tracks().size(), 6);
        QCOMPARE(search().query(), QStringLiteral("sea"));
        QCOMPARE(queries(kFirst), QStringList { QStringLiteral("sea") });
        QCOMPARE(queries(kSecond), queries(kFirst));
        const QStringList roundRobin { kSecond, kFirst, kSecond, kFirst, kSecond, kFirst };
        QCOMPARE(trackSources(), roundRobin);
        QCOMPARE(search().artists().size(), 4);
        QCOMPARE(search().artists()[0].sourceId, kSecond);
        QCOMPARE(search().artists()[0].artist.id, search().artists()[1].artist.id);
        QCOMPARE(search().albums().size(), 2);
        QCOMPARE(search().albums()[0].sourceId, kSecond);
        search().setQuery(QStringLiteral("sea"));
        search().submit();
        QCOMPARE(queries(kFirst).size(), 1);
        QCOMPARE(queries(kSecond).size(), 1);
        QCOMPARE(results.size(), 1);
        submit(QStringLiteral("duplicates"));
        QTRY_VERIFY(!search().searching());
        QCOMPARE(search().artists().size(), 4);
        QCOMPARE(search().albums().size(), 2);
        QCOMPARE(search().tracks().size(), 6);
        const auto ids = trackIds();
        QCOMPARE(QSet<QString>(ids.cbegin(), ids.cend()).size(), 6);
    }

    void appendsALateSourceWithoutMovingRows()
    {
        install(1400);
        start();
        QTRY_COMPARE(search().sources().size(), 2);
        submit(QStringLiteral("sea"));
        QTRY_COMPARE(search().tracks().size(), 3);
        QVERIFY(search().searching());
        const auto first = trackIds();
        QTRY_COMPARE(search().tracks().size(), 6);
        QCOMPARE(trackIds().mid(0, 3), first);
        QCOMPARE(search().tracks()[3].sourceId, kSecond);
        QVERIFY(!search().searching());
    }

    void keepsRowsWhileWaitingAndDropsHeldReply()
    {
        install(20);
        start();
        QTRY_COMPARE(search().sources().size(), 2);
        submit(QStringLiteral("old"));
        QTRY_COMPARE(search().tracks().size(), 6);
        const auto previous = trackIds();
        submit(QStringLiteral("held"));
        QCOMPARE(trackIds(), previous);
        QVERIFY(search().searching());
        QCOMPARE(queries(kFirst).last(), QStringLiteral("held"));
        QCOMPARE(queries(kSecond).last(), QStringLiteral("held"));
        submit(QStringLiteral("new"));
        QTRY_VERIFY(!trackIds().isEmpty() && trackIds().first().contains(QStringLiteral("-new-")));
        QVERIFY(!search().searching());
        QCOMPARE(queries(kFirst).last(), QStringLiteral("new"));
        QCOMPARE(queries(kSecond).last(), QStringLiteral("new"));
        for (const auto& id : trackIds())
            QVERIFY(id.contains(QStringLiteral("-new-")));

        // A slot can change the query while rows are announced.
        connect(&search(), &Search::resultsChanged, this, [this] {
            if (search().query() == QStringLiteral("clear-me"))
                search().setQuery(QStringLiteral("  "));
        });
        submit(QStringLiteral("clear-me"));
        QTRY_COMPARE(search().state(), Search::State::NoQuery);
        QVERIFY(search().tracks().isEmpty());
        QVERIFY(search().artists().isEmpty());
        QVERIFY(search().albums().isEmpty());
    }

    void aSearchOfItsOwnDropsAnotherQuerysRows()
    {
        install(20);
        start();
        QTRY_COMPARE(search().sources().size(), 2);
        submit(QStringLiteral("old"));
        QTRY_COMPARE(search().tracks().size(), 6);
        QTRY_VERIFY(!search().searching());
        search().searchFor(QStringLiteral(" new "));
        QCOMPARE(search().state(), Search::State::Searching);
        QVERIFY(search().tracks().isEmpty());
        QVERIFY(search().artists().isEmpty());
        QVERIFY(search().albums().isEmpty());
        QTRY_COMPARE(search().tracks().size(), 6);
        QTRY_VERIFY(!search().searching());
        for (const auto& id : trackIds())
            QVERIFY(id.contains(QStringLiteral("-new-")));

        // The same query again: its rows are the answer already.
        search().searchFor(QStringLiteral("new"));
        QCOMPARE(search().tracks().size(), 6);
        QVERIFY(!search().searching());
        QCOMPARE(queries(kFirst).count(QStringLiteral("new")), 1);
    }

    void retriesFailuresOnly()
    {
        install(40, true);
        start();
        QTRY_COMPARE(search().sources().size(), 2);
        submit(QStringLiteral("sea"));
        QTRY_VERIFY(!search().searching());
        QCOMPARE(search().tracks().size(), 3);
        QCOMPARE(search().failures(), QStringList { QStringLiteral("Second Search") });
        QVERIFY(!search().failed());
        search().retry();
        QTRY_VERIFY(!search().searching());
        QCOMPARE(queries(kFirst).size(), 1);
        QCOMPARE(queries(kSecond).size(), 2);

        submit(QStringLiteral("fail"));
        QTRY_VERIFY(search().failed());
        QCOMPARE(search().failures().size(), 2);
        QVERIFY(!search().error().isEmpty());
        search().submit();
        QTRY_VERIFY(search().failed());
        QCOMPARE(queries(kFirst).size(), 3);
        QCOMPARE(queries(kSecond).size(), 4);

        submit(QStringLiteral("nothing"));
        QTRY_COMPARE(search().state(), Search::State::Empty);
        QVERIFY(search().failures().isEmpty());
    }

    void switchesSourcesWithoutReissuingSuccessfulRequests()
    {
        install(20);
        start();
        QTRY_COMPARE(search().sources().size(), 2);
        submit(QStringLiteral("one"));
        QTRY_COMPARE(search().tracks().size(), 6);
        QVERIFY(search().showSources());
        search().setSourceEnabled(kFirst, false);
        QVERIFY(!search().showSources());
        QCOMPARE(trackSources(), QStringList({ kSecond, kSecond, kSecond }));
        search().setSourceEnabled(kSecond, false);
        QVERIFY(enabled(kSecond));
        QCOMPARE(queries(kFirst).size(), 1);
        QCOMPARE(queries(kSecond).size(), 1);

        search().setSourceEnabled(kFirst, true);
        QCOMPARE(trackSources(), QStringList({ kSecond, kSecond, kSecond, kFirst, kFirst, kFirst }));
        QCOMPARE(queries(kFirst).size(), 1);
        QCOMPARE(queries(kSecond).size(), 1);
        search().setSourceEnabled(kFirst, false);
        submit(QStringLiteral("two"));
        QTRY_VERIFY(!search().searching());
        QCOMPARE(queries(kFirst).size(), 1);
        QCOMPARE(queries(kSecond).size(), 2);
        search().setSourceEnabled(kFirst, true);
        QTRY_COMPARE(search().tracks().size(), 6);
        QCOMPARE(queries(kFirst).last(), QStringLiteral("two"));
        QCOMPARE(queries(kSecond).size(), 2);

        search().setSourceEnabled(kFirst, false);
        stop();
        installFakeBackendManifests({ { kFirst, QStringLiteral("First Search") },
            { kSecond, QStringLiteral("Second Search") }, { kThird, QStringLiteral("Third Search") } });
        start();
        QTRY_COMPARE(search().sources().size(), 3);
        QVERIFY(!enabled(kFirst));
        QVERIFY(enabled(kThird));
        core_->sourceManager().setEnabled(kThird, false);
        core_->sourceManager().setEnabled(kSecond, false);
        QVERIFY(enabled(kFirst)); // the stored exclusions would otherwise disable every listed source
    }

    void signsInAndRemovesSourceAndTracks()
    {
        install(20);
        start(true);
        QTRY_VERIFY(core_->authStates().state(kSecond).hasProblem);
        QCOMPARE(search().sources().size(), 1);
        submit(QStringLiteral("sea"));
        QTRY_COMPARE(search().tracks().size(), 3);
        QVERIFY(queries(kSecond).isEmpty());

        await(client(kSecond)->callVoid(QStringLiteral("fake.authenticate"), {}, 2000));
        QTRY_COMPARE(search().tracks().size(), 6);
        QCOMPARE(search().tracks()[3].sourceId, kSecond);
        QCOMPARE(queries(kSecond), QStringList { QStringLiteral("sea") });
        const QString deleted = search().tracks().first().track.id;
        emit core_->trackDeletion().deleted(kFirst, { deleted });
        QVERIFY(!trackIds().contains(deleted));
        core_->authStates().setSignedOut(kSecond);
        QCOMPARE(search().tracks().size(), 2);
        QCOMPARE(search().sources().size(), 1);
        await(client(kSecond)->callVoid(QStringLiteral("fake.authenticate"), {}, 2000));
        QTRY_COMPARE(search().tracks().size(), 5);
        core_->sourceManager().setEnabled(kSecond, false);
        QCOMPARE(search().sources().size(), 1);
        QCOMPARE(search().tracks().size(), 2);
        core_->sourceManager().setEnabled(kFirst, false);
        QCOMPARE(search().state(), Search::State::NoSources);
        QVERIFY(search().tracks().isEmpty());
    }

    void playingAResultKeepsTheActivePlaylist()
    {
        install(20);
        start();
        QTRY_COMPARE(search().sources().size(), 2);
        submit(QStringLiteral(" sea "));
        QTRY_COMPARE(search().tracks().size(), 6);
        const auto first = search().tracks()[0];
        const auto selected = search().tracks()[3];
        const ViewModel::PlaylistContext context { kFirst,
            Playlist { QStringLiteral("p1"), QStringLiteral("My playlist"), std::nullopt, std::nullopt, 2,
                QStringLiteral("playlist") } };
        core_->activePlaylist().activate(context,
            { { kFirst, first.track }, { kFirst, search().tracks()[2].track } }, 0);
        QTRY_VERIFY(core_->playback().hasCurrentTrack());
        search().playTrack(3);
        QCOMPARE(core_->activePlaylist().context().playlist.id, context.playlist.id);
        QCOMPARE(core_->activePlaylist().title(), context.playlist.title);
        const auto& queue = core_->playback().queue();
        QCOMPARE(queue.size(), 3);
        QCOMPARE(queue[0].track.id, first.track.id);
        QCOMPARE(queue[1].sourceId, selected.sourceId);
        QVERIFY(queue[1].userQueued);
        QTRY_COMPARE(core_->playback().currentTrack().id, selected.track.id);
    }

    void restoresAPlaylistCreatedByOlderSearch()
    {
        install(20);
        start();
        QTRY_COMPARE(search().sources().size(), 2);
        submit(QStringLiteral("sea"));
        QTRY_COMPARE(search().tracks().size(), 6);
        const auto selected = search().tracks()[3];
        const ViewModel::PlaylistContext legacy { kSecond,
            Playlist { QStringLiteral("search:sea"), QStringLiteral("Search: sea"), std::nullopt, std::nullopt, 1,
                QStringLiteral("search") } };
        core_->activePlaylist().activate(legacy, { { kSecond, selected.track } }, 0);
        QTRY_VERIFY(core_->playback().hasCurrentTrack());
        core_->settings().setResumePlaybackAtStartup(true);
        core_->settings().setWasPlaying(true);
        stop();

        start();
        QCOMPARE(core_->activePlaylist().context().playlist.id, legacy.playlist.id);
        QCOMPARE(core_->activePlaylist().title(), legacy.playlist.title);
        QCOMPARE(core_->activePlaylist().entries().size(), 1);
        QTRY_VERIFY(core_->playback().hasCurrentTrack());
        QCOMPARE(core_->playback().currentTrack().id, selected.track.id);
        for (const auto& value : calls(kSecond))
            QVERIFY(value.toObject().value(QStringLiteral("method")).toString() != QStringLiteral("catalog.listTracks"));
    }

    void refreshRequeriesAllEnabledSourcesKeepingResultsVisible()
    {
        install(20);
        start();
        QTRY_COMPARE(search().sources().size(), 2);
        submit(QStringLiteral("sea"));
        QTRY_COMPARE(search().tracks().size(), 6);
        QTRY_VERIFY(!search().searching());
        QCOMPARE(queries(kFirst).size(), 1);
        QCOMPARE(queries(kSecond).size(), 1);

        search().refresh();
        QVERIFY(search().searching());
        QCOMPARE(search().tracks().size(), 6);
        QTRY_VERIFY(!search().searching());
        QCOMPARE(search().tracks().size(), 6);
        QCOMPARE(queries(kFirst).size(), 2);
        QCOMPARE(queries(kSecond).size(), 2);
    }

    void refreshKeepsRowsOfFailingSources()
    {
        install(20);
        start();
        QTRY_COMPARE(search().sources().size(), 2);
        submit(QStringLiteral("sea"));
        QTRY_COMPARE(search().tracks().size(), 6);
        QTRY_VERIFY(!search().searching());

        // One source fails on refresh, the other answers with new rows:
        // the failing source's rows stay while the succeeding one's are replaced.
        await(client(kFirst)->callVoid(
            QStringLiteral("fake.searchControl"), QJsonObject { { QStringLiteral("tag"), QStringLiteral("v2") } }, 2000));
        await(client(kSecond)->callVoid(
            QStringLiteral("fake.searchControl"), QJsonObject { { QStringLiteral("fail"), true } }, 2000));
        search().refresh();
        QVERIFY(search().searching());
        QTRY_VERIFY(!search().searching());

        QCOMPARE(search().state(), Search::State::Results);
        QVERIFY(!search().failed());
        QCOMPARE(search().failures(), QStringList { QStringLiteral("Second Search") });
        QCOMPARE(search().tracks().size(), 6);
        QCOMPARE(trackIds(),
            (QStringList {
                QStringLiteral("search-first-sea-v2-1"),
                QStringLiteral("search-second-sea-1"),
                QStringLiteral("search-first-sea-v2-2"),
                QStringLiteral("search-second-sea-2"),
                QStringLiteral("search-first-sea-v2-3"),
                QStringLiteral("search-second-sea-3"),
            }));
        QCOMPARE(search().artists().size(), 4);
        QCOMPARE(search().artists()[0].artist.id, QStringLiteral("artist-1-v2"));
        QCOMPARE(search().artists()[1].artist.id, QStringLiteral("artist-1"));
        QCOMPARE(search().albums().size(), 2);
        QCOMPARE(search().albums()[0].album.id, QStringLiteral("album-1-v2"));
        QCOMPARE(search().albums()[1].album.id, QStringLiteral("album-1"));
        QCOMPARE(queries(kFirst).size(), 2);
        QCOMPARE(queries(kSecond).size(), 2);

        // Now every source fails on refresh: every row stays as it was,
        // state() stays Results, and failures() names all of them.
        const QStringList beforeAllFail = trackIds();
        await(client(kFirst)->callVoid(
            QStringLiteral("fake.searchControl"), QJsonObject { { QStringLiteral("fail"), true } }, 2000));
        search().refresh();
        QVERIFY(search().searching());
        QTRY_VERIFY(!search().searching());

        QCOMPARE(search().state(), Search::State::Results);
        QVERIFY(!search().failed());
        QCOMPARE(search().failures(),
            (QStringList { QStringLiteral("First Search"), QStringLiteral("Second Search") }));
        QCOMPARE(trackIds(), beforeAllFail);
        QCOMPARE(search().artists().size(), 4);
        QCOMPARE(search().albums().size(), 2);
        QCOMPARE(queries(kFirst).size(), 3);
        QCOMPARE(queries(kSecond).size(), 3);
    }

private:
    void install(int delay, bool fails = false)
    {
        installFakeBackendManifests({ { kFirst, QStringLiteral("First Search") },
            { kSecond, QStringLiteral("Second Search"), delay, fails } });
    }

    void start(bool signIn = false)
    {
        core_ = std::make_unique<App::Core>();
        if (signIn) {
            core_->sourceSession().setSignInAtStart(false);
            core_->sourceManager().setEnvironmentProvider([](const QString& sourceId) {
                auto env = QProcessEnvironment::systemEnvironment();
                if (sourceId == kSecond) {
                    env.insert(QStringLiteral("CLOUDMUS_FAKE_AUTH"), QStringLiteral("1"));
                    env.insert(QStringLiteral("CLOUDMUS_FAKE_SIGNED_OUT"), QStringLiteral("1"));
                }
                return env;
            });
        }
        core_->sourceManager().startAll();
    }

    void stop()
    {
        if (!core_)
            return;
        for (auto* client : core_->sourceManager().clients())
            await(client->shutdown());
        core_.reset();
    }

    Search& search() const { return core_->search(); }
    Rpc::RpcClient* client(const QString& id) { return core_->sourceManager().client(id); }

    QJsonArray calls(const QString& id)
    {
        return await(client(id)->callRaw(QStringLiteral("fake.catalogRequests"), {}, 2000))
            .value(QStringLiteral("calls")).toArray();
    }

    QStringList queries(const QString& id)
    {
        QStringList values;
        for (const auto& call : calls(id)) {
            const auto request = call.toObject();
            if (request.value(QStringLiteral("method")).toString() == QStringLiteral("catalog.search"))
                values.append(request.value(QStringLiteral("params")).toObject().value(QStringLiteral("query")).toString());
        }
        return values;
    }

    QStringList trackSources() const
    {
        QStringList values;
        for (const auto& row : search().tracks())
            values.append(row.sourceId);
        return values;
    }

    QStringList trackIds() const
    {
        QStringList values;
        for (const auto& row : search().tracks())
            values.append(row.track.id);
        return values;
    }

    bool enabled(const QString& sourceId) const
    {
        for (const auto& source : search().sources()) {
            if (source.id == sourceId)
                return source.enabled;
        }
        return false;
    }

    void submit(const QString& query)
    {
        search().setQuery(query);
        search().submit();
    }

    static Playlist playlist()
    {
        Playlist result {};
        result.id = QStringLiteral("p1");
        result.title = QStringLiteral("First");
        result.kind = QStringLiteral("playlist");
        return result;
    }

    std::unique_ptr<App::Core> core_;
    QStringList oldDisabled_;
    Config::Settings::ActivePlaylistRef oldContext_;
    QString oldTrack_;
    int oldRow_ = 0;
    qint64 oldPosition_ = 0;
    bool oldResume_ = false;
    bool oldPlaying_ = false;
    QString snapshotPath_;
    QByteArray oldSnapshot_;
};

QObject* makeSearchTest() { return new SearchTest; }

} // namespace Tests

#include "SearchTest.moc"
