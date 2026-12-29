#include <QCryptographicHash>
#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkProxy>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "Animation.h"
#include "FakeUpstream.h"
#include "Feed.h"
#include "LottieSample.h"

namespace Tests {

namespace {

QByteArray lottieWithSeed(const QString& seedTag)
{
    QByteArray json = kLottieSample;
    json.replace("\"v\":\"5.7.4\"", QStringLiteral("\"v\":\"5.7.4-%1\"").arg(seedTag).toUtf8());
    return json;
}

QString hash8(const QByteArray& bytes)
{
    return QString::fromLatin1(QCryptographicHash::hash(bytes, QCryptographicHash::Sha256).toHex().left(8));
}

QJsonObject makeSlideJson(const QString& id, const QJsonValue& art, const QString& titleEn = QStringLiteral("Title"),
    const QString& textEn = QStringLiteral("Body"), const QString& textPhoneEn = QString())
{
    QJsonObject en { { QStringLiteral("title"), titleEn }, { QStringLiteral("text"), textEn } };
    if (!textPhoneEn.isEmpty())
        en.insert(QStringLiteral("textPhone"), textPhoneEn);
    return QJsonObject {
        { QStringLiteral("id"), id },
        { QStringLiteral("seed"), QStringLiteral("CloudMus · ") + id },
        { QStringLiteral("art"), art },
        { QStringLiteral("texts"), QJsonObject { { QStringLiteral("en"), en } } },
    };
}

} // namespace

class HighlightsFeedTest : public QObject {
    Q_OBJECT

private slots:
    void fetchesOrdersCapsAndTranslates()
    {
        QTemporaryDir cache;
        FakeUpstream upstream;
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));

        QJsonArray slides092;
        for (int i = 0; i < 6; ++i) {
            const QByteArray body = lottieWithSeed(QStringLiteral("092-%1").arg(i));
            const QString rel = QStringLiteral("0.9.2/slide-%1-%2.json").arg(i).arg(hash8(body));
            upstream.bodies.insert(QStringLiteral("/") + rel, body);
            QJsonObject slide = makeSlideJson(QStringLiteral("s92-%1").arg(i), rel, QStringLiteral("EN %1").arg(i),
                QStringLiteral("Desktop %1").arg(i), QStringLiteral("Phone %1").arg(i));
            if (i == 0) {
                QJsonObject texts = slide.value(QStringLiteral("texts")).toObject();
                texts.insert(QStringLiteral("ru"),
                    QJsonObject {
                        { QStringLiteral("title"), QStringLiteral("RU %1").arg(i) },
                        { QStringLiteral("text"), QStringLiteral("Тело %1").arg(i) },
                    });
                slide.insert(QStringLiteral("texts"), texts);
                slide.insert(QStringLiteral("extraField"), QStringLiteral("ignored"));
            }
            slides092.append(slide);
        }

        const QByteArray phoneBody = lottieWithSeed(QStringLiteral("phone"));
        const QString phoneRel = QStringLiteral("0.9.1/phone-only-%1.json").arg(hash8(phoneBody));
        const QByteArray compBody = lottieWithSeed(QStringLiteral("comp"));
        const QString compRel = QStringLiteral("0.9.1/comp-only-%1.json").arg(hash8(compBody));
        upstream.bodies.insert(QStringLiteral("/") + phoneRel, phoneBody);
        upstream.bodies.insert(QStringLiteral("/") + compRel, compBody);

        QJsonArray slides091;
        for (int i = 0; i < 4; ++i) {
            QJsonObject slide = makeSlideJson(QStringLiteral("s91-%1").arg(i),
                QJsonObject { { QStringLiteral("computer"), compRel }, { QStringLiteral("phone"), phoneRel } });
            if (i == 1)
                slide.insert(QStringLiteral("devices"), QJsonArray { QStringLiteral("phone") });
            slides091.append(slide);
        }

        // Listed out of order (0.9.1 before 0.9.2), plus a bad release.
        const QJsonObject index {
            { QStringLiteral("unknownTop"), 42 },
            { QStringLiteral("releases"),
                QJsonArray {
                    QJsonObject { { QStringLiteral("version"), QStringLiteral("bad-ver") },
                        { QStringLiteral("slides"), QJsonArray { } } },
                    QJsonObject { { QStringLiteral("version"), QStringLiteral("0.9.1") },
                        { QStringLiteral("slides"), slides091 } },
                    QJsonObject { { QStringLiteral("version"), QStringLiteral("0.9.2") },
                        { QStringLiteral("slides"), slides092 } },
                } },
        };
        upstream.bodies.insert(QStringLiteral("/index.json"), QJsonDocument(index).toJson());

        Highlights::Feed feed(network, Intro::Device::Computer, cache.path());
        feed.setUrl(QUrl(upstream.url(QStringLiteral("/index.json"))));
        feed.setVersion(QStringLiteral("0.9.2"));

        Highlights::Request* req = feed.fetch([](const Update::Version&) { return true; }, 5000, this);
        QSignalSpy spy(req, &Highlights::Request::finished);
        // Never emits synchronously inside fetch().
        QCOMPARE(spy.size(), 0);
        QTRY_COMPARE(spy.size(), 1);
        QVERIFY(spy.first().at(1).toBool());

        const QList<Highlights::Slide> slides = spy.first().at(0).value<QList<Highlights::Slide>>();
        QCOMPARE(slides.size(), Highlights::Feed::kMaxSlides);
        // Newest release first, slides as listed; s91-1 was phone-only so skipped.
        QCOMPARE(slides.at(0).id, QStringLiteral("s92-0"));
        QCOMPARE(slides.at(5).id, QStringLiteral("s92-5"));
        QCOMPARE(slides.at(6).id, QStringLiteral("s91-0"));
        QCOMPARE(slides.at(7).id, QStringLiteral("s91-2"));

        // Language + fallback to en + device textPhone.
        QCOMPARE(slides.at(0).title(QStringLiteral("ru")), QStringLiteral("RU 0"));
        QCOMPARE(slides.at(0).text(QStringLiteral("ru")), QStringLiteral("Тело 0"));
        QCOMPARE(slides.at(0).title(QStringLiteral("de")), QStringLiteral("EN 0"));
        QCOMPARE(slides.at(0).text(QStringLiteral("de")), QStringLiteral("Desktop 0"));
        QVERIFY(QFile::exists(slides.at(0).artFile));

        // User-Agent shared with Update::FeedFetch.
        QVERIFY(!upstream.requestHeads.isEmpty());
        // Header names are case-insensitive, and Qt 6.8+ sends them lowercase.
        QVERIFY(upstream.requestHeads.first().toLower().contains("user-agent: cloudmus/0.9.2\r\n"));

        // Phone device picks textPhone and phone-specific art.
        QTemporaryDir phoneCache;
        Highlights::Feed phoneFeed(network, Intro::Device::Phone, phoneCache.path());
        phoneFeed.setUrl(QUrl(upstream.url(QStringLiteral("/index.json"))));
        Highlights::Request* phoneReq = phoneFeed.fetch([](const Update::Version&) { return true; }, 5000, this);
        QSignalSpy phoneSpy(phoneReq, &Highlights::Request::finished);
        QTRY_COMPARE(phoneSpy.size(), 1);
        const QList<Highlights::Slide> phoneSlides = phoneSpy.first().at(0).value<QList<Highlights::Slide>>();
        QCOMPARE(phoneSlides.at(0).text(QStringLiteral("en")), QStringLiteral("Phone 0"));
        // Russian has no textPhone -> uses Russian text, not English textPhone.
        QCOMPARE(phoneSlides.at(0).text(QStringLiteral("ru")), QStringLiteral("Тело 0"));
        QCOMPARE(phoneSlides.at(7).id, QStringLiteral("s91-1"));
        QVERIFY(phoneSlides.at(7).artFile.endsWith(phoneRel));
    }

    void rejectsBadPicturesAndPaths()
    {
        QTemporaryDir cache;
        FakeUpstream upstream;
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));

        const QByteArray good = lottieWithSeed(QStringLiteral("good"));
        const QString goodRel = QStringLiteral("0.9.0/good-%1.json").arg(hash8(good));
        const QString wrongHashRel = QStringLiteral("0.9.0/wronghash-deadbeef.json");
        const QByteArray tooBig(Lottie::Animation::kMaxBytes + 4096, ' ');
        const QString tooBigRel = QStringLiteral("0.9.0/toobig-%1.json").arg(hash8(tooBig));
        const QByteArray notLottie = QByteArrayLiteral("{}");
        const QString notLottieRel = QStringLiteral("0.9.0/notlottie-%1.json").arg(hash8(notLottie));
        const QString traversalRel = QStringLiteral("0.9.0/../secret-%1.json").arg(hash8(good));

        upstream.bodies.insert(QStringLiteral("/") + goodRel, good);
        upstream.bodies.insert(QStringLiteral("/") + wrongHashRel, good);
        upstream.bodies.insert(QStringLiteral("/") + tooBigRel, tooBig);
        upstream.bodies.insert(QStringLiteral("/") + notLottieRel, notLottie);
        upstream.bodies.insert(QStringLiteral("/secret-") + hash8(good) + QStringLiteral(".json"), good);

        const QJsonObject index {
            { QStringLiteral("releases"),
                QJsonArray { QJsonObject {
                    { QStringLiteral("version"), QStringLiteral("0.9.0") },
                    { QStringLiteral("slides"),
                        QJsonArray {
                            QStringLiteral("not-an-object"),
                            makeSlideJson(QStringLiteral("wrong-hash"), wrongHashRel),
                            makeSlideJson(QStringLiteral("too-big"), tooBigRel),
                            makeSlideJson(QStringLiteral("not-lottie"), notLottieRel),
                            makeSlideJson(QStringLiteral("traversal"), traversalRel),
                            makeSlideJson(QStringLiteral("missing"), QStringLiteral("0.9.0/missing-12345678.json")),
                            makeSlideJson(QStringLiteral("good"), goodRel),
                        } },
                } } },
        };
        upstream.bodies.insert(QStringLiteral("/index.json"), QJsonDocument(index).toJson());

        Highlights::Feed feed(network, Intro::Device::Computer, cache.path());
        feed.setUrl(QUrl(upstream.url(QStringLiteral("/index.json"))));
        Highlights::Request* req = feed.fetch([](const Update::Version&) { return true; }, 5000, this);
        QSignalSpy spy(req, &Highlights::Request::finished);
        QTRY_COMPARE(spy.size(), 1);
        QVERIFY(!spy.first().at(1).toBool());
        const QList<Highlights::Slide> slides = spy.first().at(0).value<QList<Highlights::Slide>>();
        QCOMPARE(slides.size(), 1);
        QCOMPARE(slides.first().id, QStringLiteral("good"));

        // Oversized index (> 1 MB) is rejected.
        upstream.bodies.insert(
            QStringLiteral("/big-index.json"), QByteArray(Highlights::Feed::kMaxIndexBytes + 512, ' '));
        QTemporaryDir emptyCache;
        Highlights::Feed bigFeed(network, Intro::Device::Computer, emptyCache.path());
        bigFeed.setUrl(QUrl(upstream.url(QStringLiteral("/big-index.json"))));
        Highlights::Request* bigReq = bigFeed.fetch([](const Update::Version&) { return true; }, 5000, this);
        QSignalSpy bigSpy(bigReq, &Highlights::Request::finished);
        QTRY_COMPARE(bigSpy.size(), 1);
        QCOMPARE(bigSpy.first().at(0).value<QList<Highlights::Slide>>().size(), 0);
        QVERIFY(!bigSpy.first().at(1).toBool());
    }

    void redirectPolicyBlocksOtherHostsAndHttpsDowngrade()
    {
        QVERIFY(Highlights::Feed::isRedirectAllowed(
            QUrl(QStringLiteral("https://cloudmus.app/a")), QUrl(QStringLiteral("https://cloudmus.app/b"))));
        QVERIFY(!Highlights::Feed::isRedirectAllowed(
            QUrl(QStringLiteral("https://cloudmus.app/a")), QUrl(QStringLiteral("https://evil.example/b"))));
        QVERIFY(!Highlights::Feed::isRedirectAllowed(
            QUrl(QStringLiteral("https://cloudmus.app/a")), QUrl(QStringLiteral("http://cloudmus.app/b"))));

        QTemporaryDir cache;
        FakeUpstream upstream;
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));

        const QByteArray good = lottieWithSeed(QStringLiteral("redir"));
        const QString goodRel = QStringLiteral("0.9.0/good-%1.json").arg(hash8(good));
        const QByteArray bad = lottieWithSeed(QStringLiteral("otherhost"));
        const QString badRel = QStringLiteral("0.9.0/bad-%1.json").arg(hash8(bad));

        upstream.bodies.insert(QStringLiteral("/real-") + goodRel, good);
        upstream.redirects.insert(
            QStringLiteral("/") + goodRel, upstream.url(QStringLiteral("/real-") + goodRel).toUtf8());
        // Redirect to a different host name ("localhost" vs "127.0.0.1") must be blocked.
        upstream.redirects.insert(QStringLiteral("/") + badRel, QByteArrayLiteral("http://localhost:9/blocked.json"));

        const QJsonObject index {
            { QStringLiteral("releases"),
                QJsonArray { QJsonObject {
                    { QStringLiteral("version"), QStringLiteral("0.9.0") },
                    { QStringLiteral("slides"),
                        QJsonArray {
                            makeSlideJson(QStringLiteral("bad"), badRel),
                            makeSlideJson(QStringLiteral("good"), goodRel),
                        } },
                } } },
        };
        upstream.bodies.insert(QStringLiteral("/index.json"), QJsonDocument(index).toJson());

        Highlights::Feed feed(network, Intro::Device::Computer, cache.path());
        feed.setUrl(QUrl(upstream.url(QStringLiteral("/index.json"))));
        Highlights::Request* req = feed.fetch([](const Update::Version&) { return true; }, 5000, this);
        QSignalSpy spy(req, &Highlights::Request::finished);
        QTRY_COMPARE(spy.size(), 1);
        const QList<Highlights::Slide> slides = spy.first().at(0).value<QList<Highlights::Slide>>();
        QCOMPARE(slides.size(), 1);
        QCOMPARE(slides.first().id, QStringLiteral("good"));
    }

    void stalledPictureReturnsLeadingCompleteSlides()
    {
        QTemporaryDir cache;
        FakeUpstream upstream;
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));

        const QByteArray b0 = lottieWithSeed(QStringLiteral("0"));
        const QByteArray b1 = lottieWithSeed(QStringLiteral("1"));
        const QByteArray b2 = lottieWithSeed(QStringLiteral("2"));
        const QString r0 = QStringLiteral("0.9.0/s0-%1.json").arg(hash8(b0));
        const QString r1 = QStringLiteral("0.9.0/s1-%1.json").arg(hash8(b1));
        const QString r2 = QStringLiteral("0.9.0/s2-%1.json").arg(hash8(b2));
        upstream.bodies.insert(QStringLiteral("/") + r0, b0);
        upstream.bodies.insert(QStringLiteral("/") + r1, b1);
        upstream.bodies.insert(QStringLiteral("/") + r2, b2);
        upstream.held.insert(QStringLiteral("/") + r1);

        const QJsonObject index {
            { QStringLiteral("releases"),
                QJsonArray { QJsonObject {
                    { QStringLiteral("version"), QStringLiteral("0.9.0") },
                    { QStringLiteral("slides"),
                        QJsonArray {
                            makeSlideJson(QStringLiteral("s0"), r0),
                            makeSlideJson(QStringLiteral("s1"), r1),
                            makeSlideJson(QStringLiteral("s2"), r2),
                        } },
                } } },
        };
        upstream.bodies.insert(QStringLiteral("/index.json"), QJsonDocument(index).toJson());

        Highlights::Feed feed(network, Intro::Device::Computer, cache.path());
        feed.setUrl(QUrl(upstream.url(QStringLiteral("/index.json"))));
        Highlights::Request* req = feed.fetch([](const Update::Version&) { return true; }, 120, this);
        QSignalSpy spy(req, &Highlights::Request::finished);
        QTRY_COMPARE(spy.size(), 1);
        QVERIFY(!spy.first().at(1).toBool());
        const QList<Highlights::Slide> slides = spy.first().at(0).value<QList<Highlights::Slide>>();
        // s2 finished, but s1 stalled before it -> only leading run [s0].
        QCOMPARE(slides.size(), 1);
        QCOMPARE(slides.first().id, QStringLiteral("s0"));
    }

    void cacheFallbackReverificationAndStaleCleanup()
    {
        QTemporaryDir cache;
        FakeUpstream upstream;
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));

        const QByteArray b0 = lottieWithSeed(QStringLiteral("c0"));
        const QString r0 = QStringLiteral("0.9.0/s0-%1.json").arg(hash8(b0));
        upstream.bodies.insert(QStringLiteral("/") + r0, b0);
        const QJsonObject index0 {
            { QStringLiteral("releases"),
                QJsonArray { QJsonObject {
                    { QStringLiteral("version"), QStringLiteral("0.9.0") },
                    { QStringLiteral("slides"), QJsonArray { makeSlideJson(QStringLiteral("s0"), r0) } },
                } } },
        };
        upstream.bodies.insert(QStringLiteral("/index.json"), QJsonDocument(index0).toJson());

        Highlights::Feed feed(network, Intro::Device::Computer, cache.path());
        feed.setUrl(QUrl(upstream.url(QStringLiteral("/index.json"))));

        // First fetch populates cache.
        {
            Highlights::Request* req = feed.fetch([](const Update::Version&) { return true; }, 5000, this);
            QSignalSpy spy(req, &Highlights::Request::finished);
            QTRY_COMPARE(spy.size(), 1);
            QCOMPARE(spy.first().at(0).value<QList<Highlights::Slide>>().size(), 1);
        }

        // Second fetch does not request picture again when valid in cache.
        upstream.requests.clear();
        {
            Highlights::Request* req = feed.fetch([](const Update::Version&) { return true; }, 5000, this);
            QSignalSpy spy(req, &Highlights::Request::finished);
            QTRY_COMPARE(spy.size(), 1);
            QCOMPARE(spy.first().at(0).value<QList<Highlights::Slide>>().size(), 1);
            QVERIFY(!upstream.requests.contains(QStringLiteral("/") + r0 + QStringLiteral("@0")));
        }

        // Without network the cached index and picture do, but it isn't the site's answer.
        upstream.forbidden.insert(QStringLiteral("/index.json"));
        {
            Highlights::Request* req = feed.fetch([](const Update::Version&) { return true; }, 5000, this);
            QSignalSpy spy(req, &Highlights::Request::finished);
            QTRY_COMPARE(spy.size(), 1);
            QVERIFY(!spy.first().at(1).toBool());
            QCOMPARE(spy.first().at(0).value<QList<Highlights::Slide>>().size(), 1);
        }
        upstream.forbidden.remove(QStringLiteral("/index.json"));

        // Corrupt cached picture is detected on read and re-fetched.
        {
            QFile cachedPic(cache.filePath(r0));
            QVERIFY(cachedPic.open(QIODevice::WriteOnly | QIODevice::Truncate));
            cachedPic.write("corrupted");
        }
        upstream.requests.clear();
        {
            Highlights::Request* req = feed.fetch([](const Update::Version&) { return true; }, 5000, this);
            QSignalSpy spy(req, &Highlights::Request::finished);
            QTRY_COMPARE(spy.size(), 1);
            QCOMPARE(spy.first().at(0).value<QList<Highlights::Slide>>().size(), 1);
            QVERIFY(upstream.requests.contains(QStringLiteral("/") + r0 + QStringLiteral("@0")));
        }

        // Fresh index removes stale cached pictures no longer named.
        const QByteArray b1 = lottieWithSeed(QStringLiteral("c1"));
        const QString r1 = QStringLiteral("0.9.1/s1-%1.json").arg(hash8(b1));
        upstream.bodies.insert(QStringLiteral("/") + r1, b1);
        const QJsonObject index1 {
            { QStringLiteral("releases"),
                QJsonArray { QJsonObject {
                    { QStringLiteral("version"), QStringLiteral("0.9.1") },
                    { QStringLiteral("slides"), QJsonArray { makeSlideJson(QStringLiteral("s1"), r1) } },
                } } },
        };
        upstream.bodies.insert(QStringLiteral("/index.json"), QJsonDocument(index1).toJson());
        {
            Highlights::Request* req = feed.fetch([](const Update::Version&) { return true; }, 5000, this);
            QSignalSpy spy(req, &Highlights::Request::finished);
            QTRY_COMPARE(spy.size(), 1);
            QCOMPARE(spy.first().at(0).value<QList<Highlights::Slide>>().size(), 1);
            QVERIFY(!QFile::exists(cache.filePath(r0)));
            QVERIFY(QFile::exists(cache.filePath(r1)));
        }
    }

    void unwritableCacheAndDeletionMidRequest()
    {
        QTemporaryDir parent;
        // Put a regular file at cacheDir path so mkpath/writing fails.
        const QString blockedCache = parent.filePath(QStringLiteral("not-a-dir"));
        {
            QFile f(blockedCache);
            QVERIFY(f.open(QIODevice::WriteOnly));
            f.write("x");
        }
        FakeUpstream upstream;
        QNetworkAccessManager network;
        network.setProxy(QNetworkProxy(QNetworkProxy::NoProxy));
        const QByteArray b0 = lottieWithSeed(QStringLiteral("u0"));
        const QString r0 = QStringLiteral("0.9.0/s0-%1.json").arg(hash8(b0));
        upstream.bodies.insert(QStringLiteral("/") + r0, b0);
        const QJsonObject index {
            { QStringLiteral("releases"),
                QJsonArray { QJsonObject {
                    { QStringLiteral("version"), QStringLiteral("0.9.0") },
                    { QStringLiteral("slides"), QJsonArray { makeSlideJson(QStringLiteral("s0"), r0) } },
                } } },
        };
        upstream.bodies.insert(QStringLiteral("/index.json"), QJsonDocument(index).toJson());

        Highlights::Feed unwritableFeed(network, Intro::Device::Computer, blockedCache);
        unwritableFeed.setUrl(QUrl(upstream.url(QStringLiteral("/index.json"))));
        Highlights::Request* req1 = unwritableFeed.fetch([](const Update::Version&) { return true; }, 5000, this);
        QSignalSpy spy1(req1, &Highlights::Request::finished);
        QTRY_COMPARE(spy1.size(), 1);
        QCOMPARE(spy1.first().at(0).value<QList<Highlights::Slide>>().size(), 0);

        // Deletion mid-request cancels cleanly.
        QTemporaryDir cache2;
        upstream.held.insert(QStringLiteral("/index.json"));
        Highlights::Feed feed2(network, Intro::Device::Computer, cache2.path());
        feed2.setUrl(QUrl(upstream.url(QStringLiteral("/index.json"))));
        Highlights::Request* req2 = feed2.fetch([](const Update::Version&) { return true; }, 5000, this);
        QSignalSpy spy2(req2, &Highlights::Request::finished);
        QTest::qWait(30);
        delete req2;
        upstream.release(QStringLiteral("/index.json"));
        QTest::qWait(50);
        QCOMPARE(spy2.size(), 0);
    }
};

QObject* makeHighlightsFeedTest() { return new HighlightsFeedTest; }

} // namespace Tests

#include "HighlightsFeedTest.moc"
