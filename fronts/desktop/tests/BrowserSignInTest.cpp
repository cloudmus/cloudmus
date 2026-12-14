#include <QPointer>
#include <QSignalSpy>
#include <QTcpServer>
#include <QTemporaryDir>
#include <QTest>

#include "BrowserSignIn.h"
#include "Core.h"
#include "PlatformBrowser.h"
#include "ProcessEngine.h"
#include "Session.h"
#include "Settings.h"

namespace Tests {

namespace {

struct FakeEngine : SignIn::Engine {
    void start(const SignIn::Request& r) override
    {
        request = r;
        ++starts;
    }
    void raise() override { ++raises; }
    void askCookies(const QStringList& urls) override
    {
        asked = urls;
        emit cookies({ { QStringLiteral("https://music.example.com"), header },
                         { QStringLiteral("https://else.example"), QString() } },
            QStringLiteral("Agent/1"));
    }

    SignIn::Request request;
    QStringList asked;
    QString header;
    int starts = 0;
    int raises = 0;
};

AuthMethod method()
{
    AuthMethod m;
    m.kind = QStringLiteral("browser");
    m.url = QStringLiteral("https://accounts.example.com/sign-in");
    m.cookieUrls = QStringList { QStringLiteral("https://music.example.com") };
    m.doneCookies = QStringList { QStringLiteral("sid"), QStringLiteral("key") };
    return m;
}

struct Fixture {
    explicit Fixture(const AuthMethod& m = method(), Net::Connection connection = {})
    {
        auto owned = std::make_unique<FakeEngine>();
        engine = owned.get();
        session = std::make_unique<SignIn::Session>(m, QStringLiteral("Sign in"), connection, std::move(owned));
        QObject::connect(session.get(), &SignIn::Session::finished, session.get(),
            [this](const AuthBrowserResult& r) { results.append(r); });
        QObject::connect(session.get(), &SignIn::Session::cancelled, session.get(), [this]() { ++cancelled; });
        QObject::connect(
            session.get(), &SignIn::Session::failed, session.get(), [this](const QString& e) { errors.append(e); });
        session->start();
    }

    FakeEngine* engine;
    std::unique_ptr<SignIn::Session> session;
    QList<AuthBrowserResult> results;
    int cancelled = 0;
    QStringList errors;
};

const QUrl kPage(QStringLiteral("https://music.example.com/home"));

} // namespace

class BrowserSignInTest : public QObject {
    Q_OBJECT

private slots:
    void throughOnceEveryCookieIsThere()
    {
        Fixture f;
        QCOMPARE(f.engine->request.url, QUrl(*method().url));
        f.engine->header = QStringLiteral("sid=1; mykey=2; x=key=3");
        emit f.engine->pageFinished(QUrl(QStringLiteral("https://accounts.example.com/password")));
        QVERIFY(f.results.isEmpty());
        f.engine->header = QStringLiteral("sid=1; key=a=b");
        emit f.engine->pageFinished(kPage);
        QCOMPARE(f.results.size(), 1);
        QCOMPARE(f.results[0].finalUrl, kPage.toString());
        QCOMPARE(f.results[0].userAgent, QStringLiteral("Agent/1"));
        QCOMPARE(f.results[0].cookies.size(), 1);
        QCOMPARE(f.results[0].cookies.value(QStringLiteral("https://music.example.com")), f.engine->header);
        // Over: nothing more, whatever the window does.
        emit f.engine->pageFinished(kPage);
        emit f.engine->closed();
        emit f.engine->failed(QStringLiteral("late"));
        QCOMPARE(f.results.size(), 1);
        QCOMPARE(f.cancelled, 0);
        QVERIFY(f.errors.isEmpty());
    }

    void throughAtTheAddressItEndsAt()
    {
        AuthMethod m = method();
        m.doneCookies.reset();
        m.doneUrlPrefix = QStringLiteral("http://localhost/done");
        Fixture f(m);
        QCOMPARE(f.engine->request.doneUrlPrefix, *m.doneUrlPrefix);
        emit f.engine->pageFinished(kPage);
        QVERIFY(f.results.isEmpty());
        emit f.engine->reached(QStringLiteral("http://localhost/done?code=1"));
        QCOMPARE(f.results.size(), 1);
        QCOMPARE(f.results[0].finalUrl, QStringLiteral("http://localhost/done?code=1"));
        QCOMPARE(
            f.results[0].cookies.value(QStringLiteral("https://music.example.com"), QStringLiteral("none")), QString());
    }

    void closingTheWindowIsNoError()
    {
        Fixture f;
        emit f.engine->closed();
        QCOMPARE(f.cancelled, 1);
        QVERIFY(f.errors.isEmpty());
    }

    void onlyAnEncryptedPage()
    {
        AuthMethod m = method();
        m.url = QStringLiteral("http://accounts.example.com/");
        Fixture f(m);
        QCOMPARE(f.engine->starts, 0);
        QCOMPARE(f.errors.size(), 1);
    }

    void connectsAsTheSourceDoes()
    {
        Fixture system;
        QVERIFY(system.engine->request.route == SignIn::Request::Route::System);
        Fixture direct(method(), { Net::Connection::Mode::Direct, std::nullopt });
        QVERIFY(direct.engine->request.route == SignIn::Request::Route::Direct);
        Config::ProxyConfig proxy;
        proxy.type = Config::ProxyConfig::Type::Socks5;
        proxy.host = QStringLiteral("proxy.example");
        proxy.port = 1080;
        Fixture through(method(), { Net::Connection::Mode::Proxy, proxy });
        QVERIFY(through.engine->request.route == SignIn::Request::Route::Proxy);
        QVERIFY(through.engine->request.proxyPort != 0);
    }

    void theCommandThatInstallsABrowser()
    {
        QCOMPARE(SignIn::webKitInstallCommand(QStringLiteral("NAME=x\nID=linuxmint\nID_LIKE=\"ubuntu debian\"\n")),
            QStringLiteral("sudo apt install libwebkit2gtk-4.1-0"));
        QVERIFY(SignIn::webKitInstallCommand(QStringLiteral("ID=\"opensuse-tumbleweed\"\nID_LIKE=\"opensuse suse\""))
                    .contains(QStringLiteral("zypper")));
        QCOMPARE(SignIn::webKitInstallCommand(QStringLiteral("ID=nixos\n")), QString());
        QCOMPARE(SignIn::webKitInstallCommand(QString()), QString());
    }

    void aHostsProgramGetsNothingOfTheAppImages()
    {
        QProcessEnvironment environment;
        environment.insert(QStringLiteral("APPDIR"), QStringLiteral("/tmp/.mount_x"));
        environment.insert(QStringLiteral("HOME"), QStringLiteral("/home/u"));
        environment.insert(
            QStringLiteral("LD_LIBRARY_PATH"), QStringLiteral("/tmp/.mount_x/usr/lib:/opt/own:/tmp/.mount_xy/lib"));
        const QProcessEnvironment host = SignIn::ProcessEngine::hostEnvironment(environment);
        QVERIFY(!host.contains(QStringLiteral("APPDIR")));
        QVERIFY(host.contains(QStringLiteral("HOME")));
        QCOMPARE(host.value(QStringLiteral("LD_LIBRARY_PATH")), QStringLiteral("/opt/own:/tmp/.mount_xy/lib"));
    }

#ifndef Q_OS_WIN
    void aWindowInAProcess()
    {
        // Answers as cloudmus-signin-webkit does, with nonsense in between.
        const QString helper
            = QStringLiteral("while read -r what value; do case $what in "
                             "open) printf 'agent A B\\nnonsense\\n\\ncookies https://unasked.example\\tx=1\\n';"
                             " echo 'page https://music.example.com/home' ;; "
                             "proxy) proxy=$value ;; "
                             "cookies) printf 'cookies %s\\tsid=1; key=%s\\n' \"$value\" \"$proxy\" ;; "
                             "esac; done");
        auto engine = std::make_unique<SignIn::ProcessEngine>(
            QStringLiteral("/bin/sh"), QStringList { QStringLiteral("-c"), helper });
        SignIn::Session session(
            method(), QStringLiteral("Two\nlines"), { Net::Connection::Mode::Direct, std::nullopt }, std::move(engine));
        QList<AuthBrowserResult> results;
        connect(&session, &SignIn::Session::finished, this, [&](const AuthBrowserResult& r) { results.append(r); });
        session.start();
        QTRY_COMPARE(results.size(), 1);
        QCOMPARE(results[0].userAgent, QStringLiteral("A B"));
        QCOMPARE(results[0].finalUrl, kPage.toString());
        QCOMPARE(
            results[0].cookies.value(QStringLiteral("https://music.example.com")), QStringLiteral("sid=1; key=direct"));
    }

    void aProcessThatEnds_data()
    {
        QTest::addColumn<QString>("program");
        QTest::addColumn<QString>("script");
        QTest::addColumn<bool>("closed");
        QTest::newRow("closed") << QStringLiteral("/bin/sh") << QStringLiteral("echo 'closed '") << true;
        QTest::newRow("quits") << QStringLiteral("/bin/sh") << QStringLiteral("exit 1") << false;
        QTest::newRow("crashes") << QStringLiteral("/bin/sh") << QStringLiteral("kill -SEGV $$") << false;
        QTest::newRow("missing") << QStringLiteral("/nonexistent") << QString() << false;
    }

    void aProcessThatEnds()
    {
        QFETCH(QString, program);
        QFETCH(QString, script);
        QFETCH(bool, closed);
        SignIn::ProcessEngine engine(program, { QStringLiteral("-c"), script });
        QSignalSpy closedSpy(&engine, &SignIn::Engine::closed);
        QSignalSpy failedSpy(&engine, &SignIn::Engine::failed);
        engine.start({ QUrl(*method().url), QString(), QString() });
        QTRY_COMPARE(closedSpy.count() + failedSpy.count(), 1);
        QTest::qWait(100);
        QCOMPARE(closedSpy.count(), closed ? 1 : 0);
        QCOMPARE(failedSpy.count(), closed ? 0 : 1);
    }
#endif

    // The whole of it, over a real core.
    void oneWindowASource()
    {
        QTemporaryDir dir;
        Config::Settings settings(dir.filePath(QStringLiteral("config.ini")));
        App::Core core;
        const QString id = QStringLiteral("some");
        QList<QPointer<FakeEngine>> engines;
        {
            SignIn::BrowserSignIn signIn(settings, core.authStates(), core.sourceManager(), core.sourcePage());
            QSignalSpy open(&signIn, &SignIn::BrowserSignIn::openChanged);
            QSignalSpy failed(&signIn, &SignIn::BrowserSignIn::failed);
            core.authStates().setPrompt(id, { method() });
            QVERIFY(!signIn.isAvailable(id)); // no browser
            QVERIFY(!signIn.offer(id).installable);
            signIn.setInstallable(QStringLiteral("get it"));
            QCOMPARE(signIn.offer(id).installCommand, QStringLiteral("get it"));
            QVERIFY(!signIn.offer(QStringLiteral("other")).installable);
            const auto make = [&engines]() {
                auto engine = std::make_unique<FakeEngine>();
                engines.append(engine.get());
                return engine;
            };
            signIn.setBrowser({ make, true });
            QVERIFY(signIn.isAvailable(id));
            QVERIFY(!signIn.offer(id).installable);
            QVERIFY(!signIn.isAvailable(QStringLiteral("other")));

            signIn.start(id);
            signIn.start(id);
            QCOMPARE(engines.size(), 1);
            QCOMPARE(engines[0]->raises, 1);
            QVERIFY(signIn.isOpen(id));

            // A prompt anew leaves it be; signed in some other way ends it.
            core.authStates().setPrompt(id, { method() });
            QVERIFY(signIn.isOpen(id));
            core.authStates().setAuthenticated(id);
            QVERIFY(!signIn.isOpen(id));
            QTRY_VERIFY(engines[0].isNull());

            core.authStates().setPrompt(id, { method() });
            signIn.start(id);
            emit engines[1]->failed(QStringLiteral("broken"));
            QCOMPARE(failed.count(), 1);
            QVERIFY(!signIn.isOpen(id));

            signIn.start(id);
            engines[2]->header = QStringLiteral("sid=1; key=2");
            emit engines[2]->pageFinished(kPage);
            QVERIFY(!signIn.isOpen(id));
            QCOMPARE(open.count(), 6);

            // One that takes no proxy isn't for a source with one.
            Config::ProxyConfig proxy;
            proxy.id = QStringLiteral("p");
            proxy.host = QStringLiteral("proxy.example");
            proxy.port = 1080;
            settings.setProxies({ proxy });
            settings.setSourceConnection(id, proxy.id);
            QVERIFY(signIn.isAvailable(id));
            signIn.setBrowser({ make, false });
            QVERIFY(!signIn.isAvailable(id));
            signIn.setBrowser({ make, true });
            signIn.start(id);
            QCOMPARE(engines.size(), 4);
        }
        // Gone with it.
        QVERIFY(engines[3].isNull());
    }
};

QObject* makeBrowserSignInTest() { return new BrowserSignInTest; }

} // namespace Tests

#include "BrowserSignInTest.moc"
