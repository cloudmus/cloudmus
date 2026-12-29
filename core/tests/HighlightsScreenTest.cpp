#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "FakeUpstream.h"
#include "Feed.h"
#include "HighlightsScreen.h"
#include "LottieSample.h"
#include "Rules.h"
#include "Settings.h"
#include "Translator.h"
#include "UpdateChecker.h"

namespace Tests {

namespace {

using ViewModel::HighlightsScreen;

QByteArray lottieWithSeed(const QString& tag)
{
    QByteArray json = kLottieSample;
    json.replace("\"v\":\"5.7.4\"", QStringLiteral("\"v\":\"5.7.4-%1\"").arg(tag).toUtf8());
    return json;
}

QString hash8(const QByteArray& bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().left(8));
}

QJsonObject releaseJson(const FakeUpstream& upstream, const QString& tag, const QString& body)
{
    const QString name = QStringLiteral("CloudMus-%1%2").arg(tag, Update::platformAssetSuffix());
    return QJsonObject {
        { QStringLiteral("tag_name"), tag },
        { QStringLiteral("body"), body },
        { QStringLiteral("html_url"), QStringLiteral("https://example.org/releases/") + tag },
        { QStringLiteral("published_at"), QStringLiteral("2026-09-10T12:00:00Z") },
        { QStringLiteral("draft"), false },
        { QStringLiteral("prerelease"), false },
        { QStringLiteral("assets"),
            QJsonArray { QJsonObject {
                { QStringLiteral("name"), name },
                { QStringLiteral("browser_download_url"), upstream.url(QStringLiteral("/pkg/") + tag) },
                { QStringLiteral("size"), 4096 },
            } } },
    };
}

QJsonObject slideJson(const QString& id, const QString& rel, const QString& titleEn, const QString& titleRu)
{
    return QJsonObject {
        { QStringLiteral("id"), id },
        { QStringLiteral("seed"), QStringLiteral("CloudMus · ") + id },
        { QStringLiteral("art"), rel },
        { QStringLiteral("texts"),
            QJsonObject {
                { QStringLiteral("en"),
                    QJsonObject {
                        { QStringLiteral("title"), titleEn },
                        { QStringLiteral("text"), QStringLiteral("Body EN") },
                    } },
                { QStringLiteral("ru"),
                    QJsonObject {
                        { QStringLiteral("title"), titleRu },
                        { QStringLiteral("text"), QStringLiteral("Тело RU") },
                    } },
            } },
    };
}

struct ScreenFixture {
    explicit ScreenFixture(const QString& currentVersion)
    {
        settings.setHighlightsSeenVersion(QString());
        settings.setLanguage(QStringLiteral("en"));
        translator.setLanguage(QStringLiteral("en"));
        network.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
        checker.configure(currentVersion, upstream.url(QStringLiteral("/releases.json")));
        feed.setUrl(QUrl(upstream.url(QStringLiteral("/index.json"))));
        feed.setVersion(currentVersion);
        screen.setTranslator(&translator);
    }

    ~ScreenFixture()
    {
        settings.setHighlightsSeenVersion(QString());
        settings.setLanguage(QString());
    }

    void addSlide(
        QJsonArray& target, const QString& version, const QString& id, const QString& titleEn, const QString& titleRu)
    {
        const QByteArray bytes = lottieWithSeed(version + id);
        const QString rel = QStringLiteral("%1/%2-%3.json").arg(version, id, hash8(bytes));
        upstream.bodies.insert(QStringLiteral("/") + rel, bytes);
        target.append(slideJson(id, rel, titleEn, titleRu));
    }

    QTemporaryDir cacheDir;
    FakeUpstream upstream;
    QNetworkAccessManager network;
    Config::Settings settings;
    I18n::Translator translator;
    Update::UpdateChecker checker { settings, nullptr, &network };
    Highlights::Feed feed { network, Intro::Device::Computer, cacheDir.path() };
    HighlightsScreen screen { feed, checker, settings };
};

} // namespace

class HighlightsScreenTest : public QObject {
    Q_OBJECT

private slots:
    void rulesCoverFiltersAndSeenMonotonicity()
    {
        const auto v = [](const char* s) { return *Update::parseVersion(QString::fromLatin1(s)); };

        // With S set and older than V: releases in (S, V].
        const auto withSeen = Highlights::afterUpdateFilter(v("0.9.2"), v("0.9.0"));
        QVERIFY(!withSeen(v("0.8.9")));
        QVERIFY(!withSeen(v("0.9.0")));
        QVERIFY(withSeen(v("0.9.1")));
        QVERIFY(withSeen(v("0.9.2")));
        QVERIFY(!withSeen(v("0.9.3")));

        // With S unset: V's minor series up to V.
        const auto unsetSeen = Highlights::afterUpdateFilter(v("0.9.2"), std::nullopt);
        QVERIFY(!unsetSeen(v("0.8.5")));
        QVERIFY(unsetSeen(v("0.9.0")));
        QVERIFY(unsetSeen(v("0.9.1")));
        QVERIFY(unsetSeen(v("0.9.2")));
        QVERIFY(!unsetSeen(v("0.9.3")));

        // Menu filter: dev build counts as base release.
        const auto menu = Highlights::minorSeriesFilter(v("0.9.2-5-gabc"));
        QVERIFY(!menu(v("0.8.0")));
        QVERIFY(menu(v("0.9.0")));
        QVERIFY(menu(v("0.9.2")));
        QVERIFY(!menu(v("0.9.3")));

        // Startup actions.
        using Highlights::StartupAction;
        using Highlights::startupAction;
        QCOMPARE(startupAction(v("0.9.2-3-gabc"), std::nullopt, false, false), StartupAction::Ignore);
        QCOMPARE(startupAction(v("0.9.2-3-gabc"), std::nullopt, false, true), StartupAction::Fetch);
        QCOMPARE(startupAction(v("0.9.2"), std::nullopt, true, false), StartupAction::RememberOnly);
        QCOMPARE(startupAction(v("0.9.2"), v("0.9.2"), false, false), StartupAction::Ignore);
        QCOMPARE(startupAction(v("0.9.2"), v("0.9.3"), false, false), StartupAction::Ignore);
        QCOMPARE(startupAction(v("0.9.2"), v("0.9.1"), false, false), StartupAction::Fetch);

        // S never goes back.
        Config::Settings settings;
        settings.setHighlightsSeenVersion(QString());
        Highlights::rememberSeen(settings, v("0.9.2-4-gabc"));
        QCOMPARE(settings.highlightsSeenVersion(), QStringLiteral("0.9.2"));
        Highlights::rememberSeen(settings, v("0.9.1"));
        QCOMPARE(settings.highlightsSeenVersion(), QStringLiteral("0.9.2"));
        settings.setHighlightsSeenVersion(QString());
    }

    void newInstallRemembersVersionWithoutShowing()
    {
        ScreenFixture f(QStringLiteral("0.9.2"));
        f.screen.showAfterUpdate(true);
        QCOMPARE(f.settings.highlightsSeenVersion(), QStringLiteral("0.9.2"));
        QVERIFY(!f.screen.open());
        QVERIFY(f.upstream.requests.isEmpty());
    }

    void devBuildIsIgnoredUnlessCheckDevBuildsIsOn()
    {
        ScreenFixture f(QStringLiteral("0.9.2-4-gabc"));
        QJsonArray s92;
        f.addSlide(s92, QStringLiteral("0.9.2"), QStringLiteral("s1"), QStringLiteral("New"), QStringLiteral("Новое"));
        f.upstream.bodies.insert(QStringLiteral("/index.json"),
            QJsonDocument(QJsonObject { { QStringLiteral("releases"),
                              QJsonArray { QJsonObject {
                                  { QStringLiteral("version"), QStringLiteral("0.9.2") },
                                  { QStringLiteral("slides"), s92 },
                              } } } })
                .toJson());
        f.upstream.bodies.insert(QStringLiteral("/releases.json"),
            QJsonDocument(QJsonArray { releaseJson(f.upstream, QStringLiteral("0.9.2"), QStringLiteral("- note")) })
                .toJson());

        f.screen.showAfterUpdate(false);
        QTest::qWait(80);
        QVERIFY(!f.screen.open());
        QVERIFY(f.settings.highlightsSeenVersion().isEmpty());

        bool sharedSwitch = false;
        f.screen.setCheckDevBuildsProvider([&sharedSwitch]() { return sharedSwitch; });
        sharedSwitch = true;
        f.screen.showAfterUpdate(false);
        QTRY_VERIFY(f.screen.open());
        QCOMPARE(f.screen.version(), QStringLiteral("0.9.2"));
        QCOMPARE(f.screen.slides().size(), 1);
        QVERIFY(f.screen.notes().contains(QStringLiteral("- note")));
    }

    void afterUpdateSkipsWhenSeenIsCurrentAndRetriesWhenUnreachable()
    {
        ScreenFixture f(QStringLiteral("0.9.2"));
        // Unreachable index: remembers nothing, next start tries again.
        f.upstream.forbidden.insert(QStringLiteral("/index.json"));
        f.screen.showAfterUpdate(false);
        QTest::qWait(80);
        QVERIFY(!f.screen.open());
        QVERIFY(f.settings.highlightsSeenVersion().isEmpty());

        // Index reached but no slides for (S, V]: remembers V, stays closed.
        f.upstream.forbidden.remove(QStringLiteral("/index.json"));
        f.upstream.bodies.insert(QStringLiteral("/index.json"),
            QJsonDocument(QJsonObject { { QStringLiteral("releases"), QJsonArray { } } }).toJson());
        f.screen.showAfterUpdate(false);
        QTRY_COMPARE(f.settings.highlightsSeenVersion(), QStringLiteral("0.9.2"));
        QVERIFY(!f.screen.open());

        // S >= V: does nothing.
        f.upstream.requests.clear();
        f.screen.showAfterUpdate(false);
        QTest::qWait(50);
        QVERIFY(f.upstream.requests.isEmpty());
    }

    // The first start after an update without network: the index cached before
    // it doesn't know the release, which says nothing about its slides.
    void aStaleIndexOrLostPicturesDontCountAsNoSlides()
    {
        ScreenFixture f(QStringLiteral("0.9.2"));
        QJsonArray slides;
        f.addSlide(
            slides, QStringLiteral("0.9.2"), QStringLiteral("s1"), QStringLiteral("New"), QStringLiteral("Новое"));
        const auto serve = [&f](const QJsonArray& releases) {
            f.upstream.bodies.insert(QStringLiteral("/index.json"),
                QJsonDocument(QJsonObject { { QStringLiteral("releases"), releases } }).toJson());
        };
        serve({ });
        f.screen.show();
        QTRY_VERIFY(!f.screen.loading());
        f.screen.close();
        QVERIFY(f.settings.highlightsSeenVersion().isEmpty());

        f.upstream.forbidden.insert(QStringLiteral("/index.json"));
        f.screen.showAfterUpdate(false);
        QTest::qWait(80);
        QVERIFY(!f.screen.open());
        QVERIFY(f.settings.highlightsSeenVersion().isEmpty());

        // The index is there, its picture isn't.
        f.upstream.forbidden.remove(QStringLiteral("/index.json"));
        serve({ QJsonObject {
            { QStringLiteral("version"), QStringLiteral("0.9.2") }, { QStringLiteral("slides"), slides } } });
        const QString art = QStringLiteral("/") + slides.first().toObject().value(QStringLiteral("art")).toString();
        f.upstream.forbidden.insert(art);
        f.screen.showAfterUpdate(false);
        QTest::qWait(80);
        QVERIFY(!f.screen.open());
        QVERIFY(f.settings.highlightsSeenVersion().isEmpty());

        f.upstream.forbidden.remove(art);
        f.screen.showAfterUpdate(false);
        QTRY_VERIFY(f.screen.open());
    }

    void afterUpdateShowsOnlyUnseenReleasesAndOpenChangedIsLast()
    {
        ScreenFixture f(QStringLiteral("0.9.2"));
        f.settings.setHighlightsSeenVersion(QStringLiteral("0.9.0"));

        QJsonArray s92, s91, s90;
        f.addSlide(s92, QStringLiteral("0.9.2"), QStringLiteral("a"), QStringLiteral("Two"), QStringLiteral("Два"));
        f.addSlide(s91, QStringLiteral("0.9.1"), QStringLiteral("b"), QStringLiteral("One"), QStringLiteral("Один"));
        f.addSlide(s90, QStringLiteral("0.9.0"), QStringLiteral("c"), QStringLiteral("Zero"), QStringLiteral("Ноль"));
        f.upstream.bodies.insert(QStringLiteral("/index.json"),
            QJsonDocument(QJsonObject { { QStringLiteral("releases"),
                              QJsonArray {
                                  QJsonObject { { QStringLiteral("version"), QStringLiteral("0.9.2") },
                                      { QStringLiteral("slides"), s92 } },
                                  QJsonObject { { QStringLiteral("version"), QStringLiteral("0.9.1") },
                                      { QStringLiteral("slides"), s91 } },
                                  QJsonObject { { QStringLiteral("version"), QStringLiteral("0.9.0") },
                                      { QStringLiteral("slides"), s90 } },
                              } } })
                .toJson());
        f.upstream.bodies.insert(QStringLiteral("/releases.json"),
            QJsonDocument(QJsonArray {
                              releaseJson(f.upstream, QStringLiteral("0.9.2"), QStringLiteral("- n2")),
                              releaseJson(f.upstream, QStringLiteral("0.9.1"), QStringLiteral("- n1")),
                              releaseJson(f.upstream, QStringLiteral("0.9.0"), QStringLiteral("- n0")),
                          })
                .toJson());

        QString versionAtOpen;
        int slidesAtOpen = 0;
        QString notesAtOpen;
        connect(&f.screen, &HighlightsScreen::openChanged, this, [&]() {
            if (f.screen.open()) {
                versionAtOpen = f.screen.version();
                slidesAtOpen = f.screen.slides().size();
                notesAtOpen = f.screen.notes();
            }
        });
        QSignalSpy steps(&f.screen, &HighlightsScreen::stepTaken);

        f.screen.showAfterUpdate(false);
        QTRY_VERIFY(f.screen.open());
        QCOMPARE(versionAtOpen, QStringLiteral("0.9.2"));
        QCOMPARE(slidesAtOpen, 2);
        QVERIFY(notesAtOpen.contains(QStringLiteral("- n2")));
        QVERIFY(notesAtOpen.contains(QStringLiteral("- n1")));
        QVERIFY(!notesAtOpen.contains(QStringLiteral("- n0")));
        QCOMPARE(steps.size(), 1);
        QCOMPARE(steps.first().first().toString(), QStringLiteral("shown"));

        // Language changed while shown retranslates slides.
        f.translator.setLanguage(QStringLiteral("ru"));
        QCOMPARE(f.screen.slides().first().toMap().value(QStringLiteral("title")).toString(), QStringLiteral("Два"));

        // slidesSeen remembers version and emits "seen" once.
        f.screen.slidesSeen();
        f.screen.slidesSeen();
        QCOMPARE(f.settings.highlightsSeenVersion(), QStringLiteral("0.9.2"));
        QCOMPARE(steps.size(), 2);
        QCOMPARE(steps.last().first().toString(), QStringLiteral("seen"));

        f.screen.close();
        QVERIFY(!f.screen.open());
    }

    void menuShowOpensImmediatelyWithLoadingAndReportsErrorWhenNeitherExists()
    {
        ScreenFixture f(QStringLiteral("0.9.2-1-gabc"));
        f.screen.setSlidesWaitMs(100);
        f.upstream.held.insert(QStringLiteral("/index.json"));
        f.upstream.held.insert(QStringLiteral("/releases.json"));

        QSignalSpy steps(&f.screen, &HighlightsScreen::stepTaken);
        f.screen.show();
        QVERIFY(f.screen.open());
        QVERIFY(f.screen.loading());
        QCOMPARE(f.screen.version(), QStringLiteral("0.9.2"));

        // Closing while loading cancels fetches and does NOT remember seen.
        f.screen.close();
        QVERIFY(!f.screen.open());
        QVERIFY(!f.screen.loading());
        QVERIFY(f.settings.highlightsSeenVersion().isEmpty());
        f.upstream.release(QStringLiteral("/index.json"));
        f.upstream.release(QStringLiteral("/releases.json"));
        QTest::qWait(50);

        // Neither slides nor notes -> error text, not seen when closed.
        f.upstream.forbidden.insert(QStringLiteral("/index.json"));
        f.upstream.forbidden.insert(QStringLiteral("/releases.json"));
        f.screen.show();
        QVERIFY(f.screen.open());
        QTRY_VERIFY(!f.screen.loading());
        QVERIFY(!f.screen.error().isEmpty());
        QCOMPARE(steps.size(), 0);
        f.screen.close();
        QVERIFY(f.settings.highlightsSeenVersion().isEmpty());

        // Notes only (no slides) succeeds and remembers seen on close.
        f.upstream.forbidden.remove(QStringLiteral("/releases.json"));
        f.upstream.bodies.insert(QStringLiteral("/releases.json"),
            QJsonDocument(
                QJsonArray { releaseJson(f.upstream, QStringLiteral("0.9.2"), QStringLiteral("- only notes")) })
                .toJson());
        f.screen.show();
        QTRY_VERIFY(!f.screen.loading());
        QVERIFY(f.screen.error().isEmpty());
        QVERIFY(f.screen.slides().isEmpty());
        QVERIFY(f.screen.notes().contains(QStringLiteral("- only notes")));
        QCOMPARE(steps.size(), 1);
        QCOMPARE(steps.first().first().toString(), QStringLiteral("shown"));
        f.screen.close();
        QCOMPARE(f.settings.highlightsSeenVersion(), QStringLiteral("0.9.2"));
    }
};

QObject* makeHighlightsScreenTest() { return new HighlightsScreenTest; }

} // namespace Tests

#include "HighlightsScreenTest.moc"
