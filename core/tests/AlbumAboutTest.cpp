#include <QTest>

#include "AlbumAbout.h"

namespace {
Playlist album()
{
    Playlist playlist {};
    playlist.id = QStringLiteral("album");
    playlist.kind = QStringLiteral("album");
    return playlist;
}
} // namespace

class AlbumAboutTest : public QObject {
    Q_OBJECT

private slots:
    void nothingToReadIsEmpty()
    {
        // A source without the fields, and one that sends them empty.
        QVERIFY(ViewModel::albumAbout(album()).isEmpty());
        Playlist blank = album();
        blank.description = QStringLiteral(" \r\n ");
        blank.links = QList<ArtistLink>();
        QVERIFY(ViewModel::albumAbout(blank).isEmpty());
    }

    void eitherOfThemIsEnough()
    {
        Playlist described = album();
        described.description = QStringLiteral("Text");
        QVERIFY(!ViewModel::albumAbout(described).isEmpty());
        Playlist linked = album();
        linked.links = { ArtistLink { QStringLiteral("Wikipedia"), QStringLiteral("https://ru.wikipedia.org/wiki/Альбом_(1988)"),
            QStringLiteral("wikipedia") } };
        QCOMPARE(ViewModel::albumAbout(linked).links.size(), 1);
        QVERIFY(ViewModel::albumAbout(linked).description.isEmpty());
    }

    void textIsTidied()
    {
        Playlist playlist = album();
        playlist.description = QStringLiteral("\n One.\r\nTwo.\r\n\r\n \r\n\r\nThree. ");
        QCOMPARE(ViewModel::albumAbout(playlist).description, QStringLiteral("One.\nTwo.\n\nThree."));
    }

    void onlyWebLinksAreKept()
    {
        Playlist playlist = album();
        const auto link = [](const QString& url) {
            return ArtistLink { QStringLiteral("Link"), url, QStringLiteral("other") };
        };
        playlist.links = { link(QStringLiteral("javascript:alert(1)")), link(QStringLiteral("file:///etc/passwd")),
            link(QStringLiteral("https://example.invalid/album")), link(QString()) };
        const auto links = ViewModel::albumAbout(playlist).links;
        QCOMPARE(links.size(), 1);
        QCOMPARE(links.first().url, QStringLiteral("https://example.invalid/album"));
    }

    void onlyAnAlbumHasIt()
    {
        Playlist playlist = album();
        playlist.kind = QStringLiteral("playlist");
        playlist.description = QStringLiteral("Text");
        QVERIFY(ViewModel::albumAbout(playlist).isEmpty());
    }
};

namespace Tests {
QObject* makeAlbumAboutTest() { return new AlbumAboutTest; }
}

#include "AlbumAboutTest.moc"
