#include <QSignalSpy>
#include <QTest>

#include "AuthStates.h"
#include "CoverArtCache.h"
#include "FakeBackend.h"
#include "Messages.h"
#include "PlaybackController.h"
#include "RpcClient.h"
#include "RpcMethods.h"
#include "SourceManager.h"
#include "SourceSession.h"
#include "TestSupport.h"
#include "TrackStates.h"

namespace Tests {

class SourceSessionTest : public QObject {
    Q_OBJECT

private slots:
    void initTestCase() { installFakeBackendManifest(); }

    void init()
    {
        sourceManager_ = std::make_unique<Rpc::SourceManager>();
        playback_ = std::make_unique<Playback::PlaybackController>(*sourceManager_);
        session_ = std::make_unique<App::SourceSession>(
            *sourceManager_, *playback_, authStates_, trackStates_, coverArtCache_, messages_);
        session_->setSignInAtStart(signInAtStart_);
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
    }

    void aSourcesErrorNotificationIsReported()
    {
        QSignalSpy errors(&messages_, &ViewModel::Messages::posted);
        await(Rpc::catalogListPlaylists(*sourceManager_->client(QStringLiteral("fake"))));
        QCOMPARE(errors.count(), 1);
        QCOMPARE(errors.first().at(1).toString(), QStringLiteral("heads up"));
    }

    void signingInAnAuthenticatedSourceReportsNothing()
    {
        QSignalSpy errors(&messages_, &ViewModel::Messages::posted);
        await(session_->signIn(QStringLiteral("fake")));
        QCOMPARE(errors.count(), 0);
    }

    void aSourceWithNoSignInHasNothingToSignOutOf() { QVERIFY(!session_->canSignOut(QStringLiteral("fake"))); }

    void signingOutLeavesTheSourceAskingToSignIn()
    {
        cleanup();
        qputenv("CLOUDMUS_FAKE_AUTH", "1");
        init();
        qunsetenv("CLOUDMUS_FAKE_AUTH");
        authStates_.setAuthenticated(QStringLiteral("fake"));
        QVERIFY(session_->canSignOut(QStringLiteral("fake")));
        QCOMPARE(await(session_->signOut(QStringLiteral("fake"))), QString());
        QVERIFY(authStates_.state(QStringLiteral("fake")).hasProblem);
        QVERIFY(!session_->canSignOut(QStringLiteral("fake")));
    }

    void aSourceSignsInAtStartOnlyIfToldTo_data()
    {
        QTest::addColumn<bool>("atStart");
        QTest::newRow("at start") << true;
        QTest::newRow("when asked") << false;
    }

    void aSourceSignsInAtStartOnlyIfToldTo()
    {
        QFETCH(bool, atStart);
        const QString fake = QStringLiteral("fake");
        cleanup();
        authStates_.remove(fake);
        qputenv("CLOUDMUS_FAKE_AUTH", "1");
        qputenv("CLOUDMUS_FAKE_SIGNED_OUT", "1");
        signInAtStart_ = atStart;
        init();
        signInAtStart_ = true;
        qunsetenv("CLOUDMUS_FAKE_AUTH");
        qunsetenv("CLOUDMUS_FAKE_SIGNED_OUT");
        QTRY_VERIFY(authStates_.state(fake).hasProblem);
        if (!atStart) {
            QTest::qWait(200);
            QVERIFY(authStates_.state(fake).methods.isEmpty());
            await(session_->signIn(fake));
        }
        QTRY_COMPARE(authStates_.state(fake).kinds(), QStringList { QStringLiteral("code") });
    }

    // A code nobody entered: no message, and nothing left to act on.
    void anExpiredSignInIsNoError()
    {
        const QString fake = QStringLiteral("fake");
        QSignalSpy errors(&messages_, &ViewModel::Messages::posted);
        AuthMethod code;
        code.kind = QStringLiteral("code");
        authStates_.setPrompt(fake, { code });
        StatusChangedParams status;
        status.status = QStringLiteral("expired");
        sourceManager_->client(fake)->notifications.onAuthStatusChanged(status);
        const Rpc::AuthStates::State state = authStates_.state(fake);
        QVERIFY(state.hasProblem && state.expired);
        QVERIFY(state.methods.isEmpty() && state.errorMessage.isEmpty());
        QCOMPARE(errors.count(), 0);
        authStates_.setPrompt(fake, { code });
        QVERIFY(!authStates_.state(fake).expired);
    }

    void aRejectedSubmitReturnsAndReportsWhy()
    {
        QSignalSpy errors(&messages_, &ViewModel::Messages::posted);
        const QString error = await(
            session_->submitForm(QStringLiteral("fake"), { { QStringLiteral("password"), QStringLiteral("nope") } }));
        QCOMPARE(error, QStringLiteral("wrong password"));
        QCOMPARE(errors.count(), 1);
        QCOMPARE(errors.first().at(1).toString(), QStringLiteral("Fake Source: wrong password"));
    }

private:
    bool signInAtStart_ = true;
    Rpc::AuthStates authStates_;
    Library::TrackStates trackStates_;
    Covers::CoverArtCache coverArtCache_;
    ViewModel::Messages messages_;
    std::unique_ptr<Rpc::SourceManager> sourceManager_;
    std::unique_ptr<Playback::PlaybackController> playback_;
    std::unique_ptr<App::SourceSession> session_;
};

QObject* makeSourceSessionTest() { return new SourceSessionTest; }

} // namespace Tests

#include "SourceSessionTest.moc"
