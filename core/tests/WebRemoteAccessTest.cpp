#include <QRegularExpression>
#include <QSet>
#include <QTest>

#include "Addresses.h"
#include "Guests.h"
#include "Handles.h"
#include "Key.h"

namespace Tests {

using namespace WebRemote;

namespace {

QHostAddress ip(const char* text) { return QHostAddress(QString::fromLatin1(text)); }

} // namespace

class WebRemoteAccessTest : public QObject {
    Q_OBJECT

private slots:
    void ranksPrivateAddressesInInterfaceOrder()
    {
        using Kind = Interface::Kind;
        const QList<Interface> devices {
            { "docker0", Kind::Virtual, true, false, { { ip("172.17.0.1"), 16 }, { ip("10.42.0.1"), 8 } } },
            { "other", Kind::Other, true, false, { { ip("172.31.0.3"), 16 }, { ip("169.254.0.1"), 16 } } },
            { "eth", Kind::Ethernet, true, false, { { ip("10.42.0.1"), 8 }, { ip("172.32.0.1"), 16 } } },
            { "wifi", Kind::Wifi, true, false,
                { { ip("192.168.1.8"), 24 }, { ip("192.168.1.9"), 24 }, { ip("127.0.0.1"), 8 }, { ip("8.8.8.8"), 24 },
                    { ip("::ffff:192.168.1.10"), 120 }, { ip("fc00::1"), 64 } } },
            { "down", Kind::Wifi, false, false, { { ip("192.168.2.1"), 24 } } },
            { "lo", Kind::Other, true, true, { { ip("192.168.3.1"), 24 } } },
        };
        const QStringList ranked { "10.42.0.1", "192.168.1.8", "192.168.1.9", "172.31.0.3", "172.17.0.1" };
        QCOMPARE(rank(devices), ranked);
        QCOMPARE(withWorkedFirst(ranked, "172.31.0.3"),
            (QStringList { "172.31.0.3", "10.42.0.1", "192.168.1.8", "192.168.1.9", "172.17.0.1" }));
        QCOMPARE(withWorkedFirst(ranked, "192.168.2.1"), ranked);
        QCOMPARE(withWorkedFirst(ranked, "10.42.0.1"), ranked);
    }

    void checksPeersAndInterfacePrefixes()
    {
        const QList<Interface> devices {
            { "eth", Interface::Kind::Ethernet, true, false,
                { { ip("8.8.8.10"), 24 }, { ip("9.9.9.9"), 0 }, { ip("4.4.4.4"), -1 }, { ip("2001:4860:1234::1"), 48 },
                    { ip("::ffff:1.1.1.8"), 120 } } },
            { "down", Interface::Kind::Ethernet, false, false, { { ip("11.0.0.1"), 24 } } },
        };
        for (const char* local : { "127.0.0.1", "::1", "169.254.22.1", "fe80::2", "fd00::3", "172.16.1.2",
                 "192.168.0.1", "::ffff:10.0.0.1", "8.8.8.20", "::ffff:8.8.8.20", "2001:4860:1234::2", "1.1.1.9" }) {
            QVERIFY2(isLocalPeer(ip(local), devices), local);
        }
        for (const char* remote : { "8.8.4.4", "11.0.0.2", "::ffff:9.9.9.9", "4.4.4.4", "2001:4860:1235::2",
                 "100.64.0.1", "0.0.0.0", "::", "239.1.1.1", "255.255.255.255" }) {
            QVERIFY2(!isLocalPeer(ip(remote), devices), remote);
        }
        QVERIFY(!isLocalPeer({ }, devices));
    }

    void bearerKeys()
    {
        const QString key = newKey();
        const auto decoded = QByteArray::fromBase64(key.toLatin1(), QByteArray::Base64UrlEncoding);
        QCOMPARE(decoded.size(), 16);
        QVERIFY(QRegularExpression("^[A-Za-z0-9_-]{22}$").match(key).hasMatch());
        QVERIFY(newKey() != key);
        const QByteArray bytes = key.toLatin1();
        QVERIFY(authorizes("Bearer " + bytes, key));
        QVERIFY(authorizes("bEaReR " + bytes, key));
        for (qsizetype i = 0; i < bytes.size(); ++i) {
            QByteArray wrong = bytes;
            wrong[i] = bytes[i] == 'a' ? 'b' : 'a';
            QVERIFY(!authorizes("Bearer " + wrong, key));
        }
        QVERIFY(!authorizes("Bearer " + bytes + " ", key));
        QVERIFY(!authorizes("Basic " + bytes, key));
        QVERIFY(!authorizes(bytes, key));
        QVERIFY(!authorizes("Bearer ", { }));
    }

    void handlesAreStableAndEvictByUse()
    {
        using Kind = Handles::Item::Kind;
        Handles handles(2);
        Handles::Item artist { .kind = Kind::Artist, .sourceId = "source", .id = "id", .name = "Original" };
        const QString first = handles.add(artist);
        artist.name = "Renamed";
        QCOMPARE(handles.add(artist), first);
        QCOMPARE(handles.find(first, Kind::Artist)->name, QString("Renamed"));
        QVERIFY(!handles.find(first, Kind::Track));

        Handles::Item track { .kind = Kind::Track, .sourceId = "source" };
        track.track.id = "id";
        const QString second = handles.add(track);
        QVERIFY(first != second);
        QCOMPARE(handles.find(first, Kind::Artist)->id, QString("id"));
        track.sourceId = "elsewhere";
        const QString third = handles.add(track);
        QVERIFY(!handles.find(second, Kind::Track));
        QVERIFY(handles.find(third, Kind::Track));
        QVERIFY(handles.find(first, Kind::Artist));

        track.sourceId = "source";
        QVERIFY(handles.add(track) != second);
        QVERIFY(!handles.find(third, Kind::Track));

        Handles::Item album { .kind = Kind::Album, .sourceId = "source" };
        album.album.id = "album-id";
        const QString albumHandle = handles.add(album);
        album.album.title = "Latest";
        QCOMPARE(handles.add(album), albumHandle);
        QCOMPARE(handles.find(albumHandle, Kind::Album)->album.title, QString("Latest"));
    }

    void sourceHandlesAreOpaqueAndTyped()
    {
        using Kind = Handles::Item::Kind;
        Handles handles;
        const Handles::Item source { .kind = Kind::Source, .sourceId = "private-source" };
        const QString handle = handles.add(source);
        QVERIFY(handle != source.sourceId);
        QCOMPARE(handles.add(source), handle);
        QCOMPARE(handles.find(handle, Kind::Source)->sourceId, source.sourceId);
        QVERIFY(!handles.find(handle, Kind::Track));
        QVERIFY(!handles.find(source.sourceId, Kind::Source));
        QVERIFY(handles.add({ .kind = Kind::Source, .sourceId = "another-source" }) != handle);
    }

    void reverseIndexStaysBounded()
    {
        using Kind = Handles::Item::Kind;
        Handles handles(1);
        QSet<QString> used;
        const QRegularExpression token("^[A-Za-z0-9_-]{16,}$");
        for (int i = 0; i < 100; ++i) {
            Handles::Item cover { .kind = Kind::Cover, .sourceId = "source", .id = QString::number(i) };
            const QString handle = handles.add(cover);
            QVERIFY(token.match(handle).hasMatch());
            QVERIFY(!used.contains(handle));
            used.insert(handle);
            QCOMPARE(handles.add(cover), handle);
            QCOMPARE(handles.find(handle, Kind::Cover)->id, cover.id);
            QCOMPARE(handles.byKey_.size(), 1);
            QCOMPARE(handles.items_.size(), 1);
        }

        Handles disabled(0);
        Handles::Item artist { .kind = Kind::Artist, .id = "id" };
        QVERIFY(!disabled.find(disabled.add(artist), Kind::Artist));
        QVERIFY(disabled.byKey_.isEmpty());
    }

    void validatesGuestAnimalsClientIdsAndPeerIps()
    {
        const QStringList& animals = animalEmojis();
        QVERIFY(animals.size() >= 20);
        QCOMPARE(QSet<QString>(animals.cbegin(), animals.cend()).size(), animals.size());
        QVERIFY(isAllowedAnimal(animals.first()));
        QVERIFY(!isAllowedAnimal(QString()));
        QVERIFY(!isAllowedAnimal(QStringLiteral("<script>")));
        QVERIFY(isAllowedAnimal(fallbackAnimal(QStringLiteral("guest-1"))));
        QCOMPARE(fallbackAnimal(QStringLiteral("guest-1")), fallbackAnimal(QStringLiteral("guest-1")));

        QVERIFY(isValidClientId("abcdefgh"));
        QVERIFY(isValidClientId("Guest_01-abcdef123456"));
        QVERIFY(!isValidClientId("short"));
        QVERIFY(!isValidClientId("bad space here"));
        QVERIFY(!isValidClientId(QByteArray(65, 'a')));

        QCOMPARE(normalizePeerIp(ip("192.168.1.42")), QStringLiteral("192.168.1.42"));
        QCOMPARE(normalizePeerIp(ip("::ffff:192.168.1.42")), QStringLiteral("192.168.1.42"));
        QVERIFY(normalizePeerIp(ip("127.0.0.1")).isEmpty());
        QVERIFY(normalizePeerIp(ip("::1")).isEmpty());
        QVERIFY(normalizePeerIp({ }).isEmpty());
    }
};

QObject* makeWebRemoteAccessTest() { return new WebRemoteAccessTest; }

} // namespace Tests

#include "WebRemoteAccessTest.moc"
