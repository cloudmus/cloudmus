#include <QImage>
#include <QScopeGuard>
#include <QSet>
#include <QSignalSpy>
#include <QTemporaryDir>
#include <QTest>

#include "AudioPulse.h"
#include "CoverArtCache.h"
#include "HeroPanel.h"
#include "PowerSaver.h"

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

    void aClickOnTheSnowBringsItDown()
    {
        qputenv("CLOUDMUS_HOLIDAY", "1");
        const auto cleanup = qScopeGuard([]() { qputenv("CLOUDMUS_HOLIDAY", "0"); });
        QTemporaryDir dir;
        QImage picture(64, 64, QImage::Format_RGB32);
        picture.fill(Qt::darkRed);
        const QString file = dir.filePath(QStringLiteral("cover.png"));
        QVERIFY(picture.save(file));

        Covers::CoverArtCache cache;
        ViewModel::AudioPulse pulse(ViewModel::AudioPulse::Source { [](bool) { }, []() {
            return QVector<Playback::LevelReading>();
        } });
        {
            Ui::HeroPanel hero(&cache);
            hero.setFillMode(true);
            hero.resize(400, 600);
            hero.setPulse(&pulse);
            Track track;
            track.id = QStringLiteral("t");
            track.title = QStringLiteral("Title");
            track.coverUrl = QUrl::fromLocalFile(file).toString();
            hero.setNowPlaying(track);
            hero.snow().setPlaying(true);
            hero.show();
            QVERIFY(QTest::qWaitForWindowExposed(&hero));
            QVERIFY(!pulse.isActive()); // not allowed
            hero.snow().setAllowed(true);
            QVERIFY(pulse.isActive());

            // Saving power there's a drift at once, back in the open it stays.
            auto& saver = Power::PowerSaver::instance();
            saver.setMode(Power::PowerSaver::Mode::On);
            QVERIFY(!pulse.isActive());
            saver.setMode(Power::PowerSaver::Mode::Off);
            const QRect cover = hero.coverRectInPanel();
            QVERIFY(!cover.isEmpty());
            const QPoint onSnow(cover.center().x(), cover.top() - 2);
            const QPoint onSnowOverCover(cover.center().x(), cover.top());
            QVERIFY(hero.snow().hitsDrift(onSnow, 0));

            QSignalSpy opened(&hero, &Ui::HeroPanel::coverClicked);
            QTest::mouseClick(&hero, Qt::LeftButton, { }, onSnowOverCover);
            QCOMPARE(opened.count(), 0);
            QTRY_VERIFY(!hero.snow().hitsDrift(onSnow, 0));
            QTest::mouseClick(&hero, Qt::LeftButton, { }, cover.center());
            QCOMPARE(opened.count(), 1);
            QVERIFY(pulse.isActive());
            saver.setMode(Power::PowerSaver::Mode::Auto);
        }
        // Gone with the window, which can be replaced while the music plays.
        QVERIFY(!pulse.isActive());
    }
};

QObject* makeHeroPanelTest() { return new HeroPanelTest; }

} // namespace Tests

#include "HeroPanelTest.moc"
