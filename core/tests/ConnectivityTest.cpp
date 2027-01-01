#include <QScopeGuard>
#include <QSignalSpy>
#include <QTest>

#include "AuthStates.h"
#include "Connectivity.h"
#include "Core.h"
#include "FakeBackend.h"
#include "RpcClient.h"
#include "SidebarModel.h"
#include "SourceManager.h"
#include "Sources.h"
#include "TestSupport.h"

namespace Tests {

namespace {
using App::Connectivity;

// What each source answers to connection.check, and how often it's asked.
struct FakeService {
    QHash<QString, bool> online;
    QHash<QString, int> asked;
    // Sources without connectionCheck.
    QSet<QString> unsupported;
};

Rpc::Task<std::optional<Connectivity::CheckResult>> answer(FakeService* service, QString sourceId)
{
    ++service->asked[sourceId];
    if (service->unsupported.contains(sourceId))
        co_return std::nullopt;
    const bool online = service->online.value(sourceId, true);
    co_return Connectivity::CheckResult { online, online ? QString() : QStringLiteral("no route") };
}

std::unique_ptr<Connectivity> make(FakeService& service, int periodicMs = 20, int suspectMs = 10)
{
    auto connectivity = std::make_unique<Connectivity>(Connectivity::SystemNetwork::Ignore);
    connectivity->setIntervals(periodicMs, suspectMs);
    connectivity->setChecker([&service](QString sourceId) { return answer(&service, std::move(sourceId)); });
    connectivity->setSourcesProvider([]() { return QStringList { QStringLiteral("a"), QStringLiteral("b") }; });
    return connectivity;
}
}

class ConnectivityTest : public QObject {
    Q_OBJECT

private slots:
    void aSourceSayingSoIsOfflineUntilACheckFindsItBack()
    {
        FakeService service;
        auto connectivity = make(service);
        QSignalSpy changed(connectivity.get(), &Connectivity::offlineChanged);
        QSignalSpy online(connectivity.get(), &Connectivity::sourceOnline);

        service.online[QStringLiteral("a")] = false;
        connectivity->reportOffline(QStringLiteral("a"), QStringLiteral("DNS"));
        QVERIFY(connectivity->offline());
        QVERIFY(connectivity->isOffline(QStringLiteral("a")));
        QVERIFY(!connectivity->isOffline(QStringLiteral("b")));
        QCOMPARE(connectivity->offlineSources(), QStringList { QStringLiteral("a") });
        QVERIFY(connectivity->offlineSince(QStringLiteral("a")).isValid());
        QCOMPARE(changed.size(), 1);

        // The periodic check asks again, and finds it still gone.
        QTRY_VERIFY(service.asked.value(QStringLiteral("a")) >= 2);
        QVERIFY(connectivity->isOffline(QStringLiteral("a")));
        QCOMPARE(connectivity->offlineDetail(QStringLiteral("a")), QStringLiteral("no route"));

        service.online[QStringLiteral("a")] = true;
        QTRY_VERIFY(!connectivity->offline());
        QCOMPARE(changed.size(), 2);
        QCOMPARE(online.size(), 1);
        QCOMPARE(online.first().first().toString(), QStringLiteral("a"));
    }

    void aSwitchedOffSourceIsForgotten()
    {
        FakeService service;
        QStringList sources { QStringLiteral("a") };
        auto connectivity = make(service);
        connectivity->setSourcesProvider([&sources]() { return sources; });
        QSignalSpy changed(connectivity.get(), &Connectivity::offlineChanged);
        QSignalSpy state(connectivity.get(), &Connectivity::stateChanged);
        QSignalSpy online(connectivity.get(), &Connectivity::sourceOnline);

        service.online[QStringLiteral("a")] = false;
        connectivity->reportOffline(QStringLiteral("a"));
        sources.clear();
        connectivity->forget(QStringLiteral("a"));
        QVERIFY(!connectivity->offline());
        QCOMPARE(changed.size(), 2);
        QCOMPARE(state.size(), 2);
        QCOMPARE(online.size(), 0);

        // A check still under way for it says nothing any more.
        QVERIFY(await(connectivity->checkSource(QStringLiteral("a"))));
        QVERIFY(!connectivity->offline());
    }

    // Not signed in to: whatever fails there isn't the network's doing.
    void aSourceThatIsNotWatchedIsNeverOffline()
    {
        FakeService service;
        service.online[QStringLiteral("other")] = false;
        auto connectivity = make(service);
        QSignalSpy state(connectivity.get(), &Connectivity::stateChanged);
        connectivity->reportOffline(QStringLiteral("other"));
        connectivity->suspect(QStringLiteral("other"));
        QTRY_VERIFY(service.asked.value(QStringLiteral("a")) >= 3);
        QVERIFY(!connectivity->offline());
        QCOMPARE(state.size(), 0);
        QVERIFY(!service.asked.contains(QStringLiteral("other")));
    }

    void aSourceIsWatchedOnlyWhileSignedIn()
    {
        installFakeBackendManifest();
        qputenv("CLOUDMUS_FAKE_AUTH", "1");
        qputenv("CLOUDMUS_FAKE_SIGNED_OUT", "1");
        const auto restore = qScopeGuard([]() {
            qunsetenv("CLOUDMUS_FAKE_AUTH");
            qunsetenv("CLOUDMUS_FAKE_SIGNED_OUT");
        });
        const QString fake = QStringLiteral("fake");
        App::Core core;
        Connectivity& connectivity = core.connectivity();
        connectivity.setSystemOffline(false);
        const auto marked = [&]() {
            const QModelIndex row = core.sources().model().indexForSource(fake);
            return row.data(ViewModel::SidebarModel::IsOfflineRole).toBool();
        };
        core.sourceManager().startAll();
        QTRY_VERIFY(core.authStates().state(fake).hasProblem);
        connectivity.reportOffline(fake);
        QVERIFY(!connectivity.offline());
        QVERIFY(!marked());

        await(core.sourceManager().client(fake)->callVoid(QStringLiteral("fake.authenticate"), { }, 5000));
        QTRY_VERIFY(core.authStates().state(fake).authenticated);
        connectivity.reportOffline(fake);
        QVERIFY(connectivity.isOffline(fake));
        QVERIFY(marked());

        // Signed out while it can't be reached: nothing is left to say of it,
        // nor while the system has no network at all.
        core.authStates().setSignedOut(fake);
        QVERIFY(!connectivity.offline());
        QVERIFY(!marked());
        connectivity.setSystemOffline(true);
        QVERIFY(!marked());
    }

    void aQuietDropShowsUpAtTheNextCheck()
    {
        FakeService service;
        auto connectivity = make(service);
        QVERIFY(!connectivity->offline());
        service.online[QStringLiteral("b")] = false;
        QTRY_VERIFY(connectivity->isOffline(QStringLiteral("b")));
    }

    void noNetworkOnTheSystemWinsAndStopsTheChecks()
    {
        FakeService service;
        auto connectivity = make(service);
        QSignalSpy online(connectivity.get(), &Connectivity::sourceOnline);
        connectivity->setSystemOffline(true);
        QVERIFY(connectivity->offline());
        QVERIFY(connectivity->isOffline(QStringLiteral("a")));
        // A source answering doesn't overrule it.
        connectivity->reportReached(QStringLiteral("a"));
        QVERIFY(connectivity->isOffline(QStringLiteral("a")));
        QCOMPARE(online.size(), 0);

        service.asked.clear();
        connectivity->checkNow();
        QTest::qWait(80);
        QCOMPARE(service.asked.size(), 0);
        QVERIFY(!await(connectivity->checkSource(QStringLiteral("a"))));

        // Back: each source is checked, and those found there come back.
        connectivity->setSystemOffline(false);
        QTRY_COMPARE(online.size(), 2);
        QVERIFY(!connectivity->offline());
    }

    void checkNowAsksEverySourceAtOnce()
    {
        FakeService service;
        auto connectivity = make(service, 60000);
        QSignalSpy checking(connectivity.get(), &Connectivity::checkingChanged);
        connectivity->checkNow();
        QTRY_COMPARE(service.asked.value(QStringLiteral("a")), 1);
        QCOMPARE(service.asked.value(QStringLiteral("b")), 1);
        QVERIFY(!connectivity->checking());
    }

    void anAwaitedCheckSaysWhetherTheSourceIsThere()
    {
        FakeService service;
        auto connectivity = make(service, 60000);
        QVERIFY(await(connectivity->checkSource(QStringLiteral("a"))));
        service.online[QStringLiteral("a")] = false;
        QVERIFY(!await(connectivity->checkSource(QStringLiteral("a"))));
        QVERIFY(connectivity->isOffline(QStringLiteral("a")));
    }

    void aSourceThatCantCheckIsAskedTheOldWay()
    {
        FakeService service;
        service.unsupported.insert(QStringLiteral("a"));
        auto connectivity = make(service, 60000);
        QSignalSpy retry(connectivity.get(), &Connectivity::retryWanted);
        connectivity->suspect(QStringLiteral("a"));
        QVERIFY(!connectivity->offline()); // not claimed
        QTRY_COMPARE(retry.size(), 1);
        QCOMPARE(retry.first().first().toString(), QStringLiteral("a"));
    }

    void pausedItChecksNothingUntilWoken()
    {
        FakeService service;
        auto connectivity = make(service);
        connectivity->setPaused(true);
        service.asked.clear();
        QTest::qWait(80);
        QCOMPARE(service.asked.size(), 0);
        connectivity->setPaused(false);
        QTRY_VERIFY(service.asked.value(QStringLiteral("a")) >= 1);
    }
};

QObject* makeConnectivityTest() { return new ConnectivityTest; }

} // namespace Tests

#include "ConnectivityTest.moc"
