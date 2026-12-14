#include <QSet>
#include <QTest>

#include "CoverArtCache.h"
#include "HeroPanel.h"

namespace Tests {

class HeroPanelTest : public QObject {
    Q_OBJECT

private slots:
    void eachArtistIsItsOwnLink()
    {
        Covers::CoverArtCache cache;
        Ui::HeroPanel hero(&cache);
        hero.resize(400, 600);
        // As the window says it: an artist with no id has no page.
        hero.setLinkCheck([](Ui::HeroPanel::Link, const Artist& artist) { return !artist.id.isEmpty(); });
        Track track;
        track.id = QStringLiteral("t");
        track.title = QStringLiteral("Title");
        track.artists = { Artist { QStringLiteral("a1"), QStringLiteral("First") },
            Artist { QString(), QStringLiteral("Unknown") },
            Artist { QStringLiteral("a2"), QStringLiteral("A second artist with a name long enough to wrap") } };
        hero.setNowPlaying(track);
        hero.show();

        QSet<QString> clicked;
        connect(&hero, &Ui::HeroPanel::linkClicked, this,
            [&clicked](Ui::HeroPanel::Link, const Artist& artist) { clicked.insert(artist.id); });
        for (int y = 0; y < hero.height(); y += 4) {
            for (int x = 0; x < hero.width(); x += 4)
                QTest::mouseClick(&hero, Qt::LeftButton, { }, QPoint(x, y));
        }
        QCOMPARE(clicked, (QSet<QString> { QStringLiteral("a1"), QStringLiteral("a2") }));
    }
};

QObject* makeHeroPanelTest() { return new HeroPanelTest; }

} // namespace Tests

#include "HeroPanelTest.moc"
