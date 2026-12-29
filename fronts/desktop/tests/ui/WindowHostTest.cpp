#include <QAbstractButton>
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QImage>
#include <QLineEdit>
#include <QListView>
#include <QPointer>
#include <QPushButton>
#include <QScopeGuard>
#include <QScrollBar>
#include <QSignalSpy>
#include <QSlider>
#include <QSplitter>
#include <QTemporaryDir>
#include <QTest>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>

#include "AlbumAbout.h"
#include "AlbumAboutPane.h"
#include "ArtistPanel.h"
#include "DesktopCore.h"
#include "DownloadsPanel.h"
#include "FakeBackend.h"
#include "HeroPanel.h"
#include "MainWindow.h"
#include "NowPlayingBar.h"
#include "Paths.h"
#include "PlaylistSheet.h"
#include "PowerSaver.h"
#include "RpcClient.h"
#include "SavedItems.h"
#include "Spacing.h"
#include "TestSupport.h"
#include "Tokens.h"
#include "TrackListModel.h"
#include "WindowHost.h"

#ifdef Q_OS_LINUX
#include "MprisService.h"
#endif

namespace Tests {

class WindowHostTest : public QObject {
    Q_OBJECT

    // The page on top, of the ones open over the main area.
    static Ui::PlaylistSheet* topSheet(QWidget* window)
    {
        Ui::PlaylistSheet* top = nullptr;
        for (Ui::PlaylistSheet* sheet : window->findChildren<Ui::PlaylistSheet*>()) {
            if (sheet->isPresented())
                top = sheet;
        }
        return top;
    }

private slots:
    void initTestCase()
    {
        installFakeBackendManifest();
        QFile::remove(Config::configHome() + QStringLiteral("/cloudmus/fronts/qt/config.ini"));
    }

    void powerSaverIndicatorFollowsTheActiveMode()
    {
        auto& saver = Power::PowerSaver::instance();
        const auto mode = saver.mode();
        const int fps = saver.fps();
        const bool systemSaving = saver.systemSaving();
        const auto restore = qScopeGuard([&]() {
            saver.setMode(mode);
            saver.setFps(fps);
            saver.setSystemSaving(systemSaving);
        });
        saver.setMode(Power::PowerSaver::Mode::On);
        saver.setFps(5);
        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        auto* button = host.window()->findChild<QToolButton*>(QStringLiteral("powerSaverButton"));
        QVERIFY(button);
        QVERIFY(button->isVisible());
        QVERIFY(!button->icon().isNull());
        QCOMPARE(button->accessibleName(), QStringLiteral("Battery saver is on"));
        QVERIFY(button->toolTip().contains(QStringLiteral("Long animations run at 5 FPS.")));
        QVERIFY(button->toolTip().contains(QStringLiteral("Turned on in Settings.")));
        saver.setMode(Power::PowerSaver::Mode::Off);
        QVERIFY(button->isHidden());
        saver.setSystemSaving(false);
        saver.setMode(Power::PowerSaver::Mode::Auto);
        QVERIFY(button->isHidden());
        saver.setSystemSaving(true);
        QVERIFY(button->isVisible());
        QVERIFY(button->toolTip().contains(QStringLiteral("Your system is saving power.")));
        saver.setFps(15);
        QVERIFY(button->toolTip().contains(QStringLiteral("Long animations run at 15 FPS.")));
    }

    void aRecreatedWindowShowsWhatTheOldOneDid()
    {
        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        QSignalSpy loaded(&core.sources(), &ViewModel::Sources::playlistsLoaded);
        core.sourceManager().startAll();
        QVERIFY(loaded.wait(10000));

        // Something open in the sheet, with its tracks listed.
        const Playlist first = core.sources().playlists(QStringLiteral("fake")).first();
        core.browse().openPlaylist(QStringLiteral("fake"), first);
        QTRY_COMPARE(core.browse().rows().size(), 2);

        // (Not comparing pointers: the new window may well be allocated
        // where the old one was.)
        const QPointer<Ui::MainWindow> before = host.window();
        QSignalSpy created(&host, &Ui::WindowHost::windowCreated);
        host.recreate();
        QVERIFY(created.wait(5000));
        QVERIFY(before.isNull());
        Ui::MainWindow* after = host.window();
        QVERIFY(after->isVisible());

        // The sidebar lists the source, the sheet is open on the same
        // playlist with the same tracks.
        auto* sidebar = after->findChild<QTreeView*>(QStringLiteral("sidebarView"));
        QVERIFY(sidebar != nullptr);
        QVERIFY(sidebar->model()->rowCount() >= 2); // History + the source
        Ui::PlaylistSheet* sheet = topSheet(after);
        QVERIFY(sheet != nullptr);
        QVERIFY(sheet->isPresented());
        QCOMPARE(sheet->trackModel()->rowCount(), 2);

        for (Rpc::RpcClient* client : core.sourceManager().clients())
            await(client->shutdown());
    }

    void heroAndArtistPageLeadToAlbumsAndBack()
    {
        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        QSignalSpy loaded(&core.sources(), &ViewModel::Sources::playlistsLoaded);
        core.sourceManager().startAll();
        QVERIFY(loaded.wait(10000));
        const QString fake = QStringLiteral("fake");
        using Page = ViewModel::Browse::Page;
        const auto sheet = [&host]() { return topSheet(host.window()); };
        const auto back = [&sheet]() { sheet()->findChild<QToolButton*>(QStringLiteral("sheetBack"))->click(); };
        const auto tile = [&sheet](const QString& text) {
            for (QAbstractButton* button : sheet()->artistPanel()->findChildren<QAbstractButton*>()) {
                if (button->text() == text && button->isVisible())
                    return button;
            }
            return static_cast<QAbstractButton*>(nullptr);
        };

        core.browse().openArtist(fake, QStringLiteral("artist-1"), QStringLiteral("The Artist"));
        Ui::PlaylistSheet* artistSheet = sheet();
        QVERIFY(artistSheet);
        QTRY_VERIFY(artistSheet->artistPanel()->isVisible());
        QTRY_COMPARE(artistSheet->trackModel()->rowCount(), 2);
        QVERIFY(artistSheet->trackView()->isVisible());

        // What's typed is for the albums and the similar artists too.
        auto* filter = artistSheet->findChild<QLineEdit*>();
        QTRY_VERIFY(tile(QStringLiteral("The Album")));
        filter->setText(QStringLiteral("another"));
        QVERIFY(!tile(QStringLiteral("The Album")));
        QVERIFY(tile(QStringLiteral("Another Artist")));
        filter->setText(QStringLiteral("album"));
        QVERIFY(tile(QStringLiteral("The Album")));
        QVERIFY(!tile(QStringLiteral("Another Artist")));

        // Saved, and taken back.
        using Saved = Library::SavedItems::Kind;
        auto* star = artistSheet->findChild<QToolButton*>(QStringLiteral("sheetStar"));
        QVERIFY(star->isVisible());
        const bool saved = core.savedItems().isSaved(fake, Saved::Artist, QStringLiteral("artist-1"));
        star->click();
        QTRY_COMPARE(core.savedItems().isSaved(fake, Saved::Artist, QStringLiteral("artist-1")), !saved);
        star->click();
        QTRY_COMPARE(core.savedItems().isSaved(fake, Saved::Artist, QStringLiteral("artist-1")), saved);

        // Back from the album, the artist's page is as it was left.
        tile(QStringLiteral("The Album"))->click();
        QCOMPARE(core.browse().page(), Page::Playlist);
        QVERIFY(sheet() != artistSheet);
        QTRY_VERIFY(!artistSheet->isVisible());
        back();
        QCOMPARE(core.browse().page(), Page::Artist);
        QTRY_COMPARE(sheet(), artistSheet);
        QTRY_VERIFY(artistSheet->isVisible());
        QCOMPARE(filter->text(), QStringLiteral("album"));
        filter->clear();
        // One without popular tracks has no list beside them.
        tile(QStringLiteral("Another Artist"))->click();
        QTRY_VERIFY(sheet() != artistSheet && sheet()->isVisible() && !sheet()->trackView()->isVisible());
        QTest::keyClick(host.window(), Qt::Key_Escape);
        QTRY_COMPARE(sheet(), artistSheet);

        // It couldn't be loaded, then it could.
        core.browse().openArtist(fake, QStringLiteral("retry"), QStringLiteral("Retry"));
        auto* retry = sheet()->findChild<QPushButton*>(QStringLiteral("artistRetry"));
        QTRY_VERIFY(retry->isVisible());
        retry->click();
        QTRY_VERIFY(tile(QStringLiteral("The Album")));
        QVERIFY(!retry->isVisible());

        // Another from the sidebar takes the place of them all.
        core.browse().openPlaylist(fake, core.sources().playlists(fake).first());
        QTRY_COMPARE(host.window()->findChildren<Ui::PlaylistSheet*>().size(), 1);

        // Playing closes it all; from the hero the artist is a click away.
        Playlist album {};
        album.id = QStringLiteral("album-1");
        album.kind = QStringLiteral("album");
        core.browse().openAlbum(fake, album);
        QTRY_VERIFY(!core.browse().rows().isEmpty() && !core.browse().rows().first().track.artists.isEmpty());
        core.browse().playRow(0);
        QCOMPARE(core.browse().page(), Page::None);
        auto* hero = host.window()->findChild<Ui::HeroPanel*>();
        QTRY_VERIFY(core.nowPlaying().hasTrack());
        QTRY_VERIFY(host.window()->findChildren<Ui::PlaylistSheet*>().isEmpty());
        // Down its middle, where its texts are.
        for (int y = 0; y < hero->height() && core.browse().page() == Page::None; y += 4)
            QTest::mouseClick(hero, Qt::LeftButton, { }, QPoint(hero->width() / 2, y));
        QCOMPARE(core.browse().page(), Page::Artist);
        QCOMPARE(core.browse().artist().artistId(), QStringLiteral("artist-1"));
        core.browse().close();

        for (Rpc::RpcClient* client : core.sourceManager().clients())
            await(client->shutdown());
    }

    void albumPageTellsOfTheAlbum()
    {
        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        host.window()->resize(1100, 700);
        QSignalSpy loaded(&core.sources(), &ViewModel::Sources::playlistsLoaded);
        core.sourceManager().startAll();
        QVERIFY(loaded.wait(10000));
        const QString fake = QStringLiteral("fake");
        const QString snapshots = qEnvironmentVariable("CLOUDMUS_TEST_SNAPSHOTS");
        const auto shot = [&](const char* name) {
            if (!snapshots.isEmpty()) {
                QTest::qWait(600);
                host.window()->grab().save(QDir(snapshots).filePath(QLatin1String(name) + QStringLiteral(".png")));
            }
        };
        const auto pane = [&] { return topSheet(host.window())->findChild<Ui::AlbumAboutPane*>(); };
        const auto button = [&](const QString& text) {
            for (QPushButton* found : pane()->findChildren<QPushButton*>()) {
                if (found->text() == text && found->isVisible())
                    return found;
            }
            return static_cast<QPushButton*>(nullptr);
        };
        const auto open = [&](const QString& id) {
            Playlist album {};
            album.id = id;
            album.title = id;
            album.kind = QStringLiteral("album");
            core.browse().openAlbum(fake, album);
            QTRY_COMPARE(topSheet(host.window())->trackModel()->rowCount(), 2);
        };
        const auto view = [&] { return topSheet(host.window())->trackView(); };
        const auto rowTop = [&](int row) { return view()->visualRect(view()->model()->index(row, 0)).top(); };
        // The tracks right under the whole of it.
        const auto settled = [&] {
            return pane()->height() == pane()->heightForWidth(pane()->width())
                && rowTop(0) == pane()->geometry().bottom() + 1;
        };

        // Nothing to read: the tracks start where they always did.
        open(QStringLiteral("album-1"));
        QVERIFY(pane()->isHidden());
        QTRY_COMPARE(rowTop(0), 0);
        shot("album-plain");

        open(QStringLiteral("about-long"));
        QTRY_VERIFY(pane()->isVisible());
        QVERIFY(button(QStringLiteral("Wikipedia")));
        QCOMPARE(pane()->findChildren<QPushButton*>().size(), 2); // it and "Show more"
        QTRY_VERIFY(settled());
        shot("album-folded");
        const int folded = pane()->height();

        // It opens to all of its text, and the page scrolls to the tracks.
        host.window()->resize(1100, 420);
        button(QStringLiteral("Show more"))->click();
        QTRY_VERIFY(button(QStringLiteral("Show less")) && pane()->height() > view()->viewport()->height() && settled());
        shot("album-open");
        QScrollBar* bar = view()->verticalScrollBar();
        QCOMPARE(bar->value(), 0);
        bar->setValue(bar->maximum());
        QVERIFY(settled());
        QCOMPARE(view()->visualRect(view()->model()->index(1, 0)).bottom() + 1, view()->viewport()->height());
        QCOMPARE(view()->indexAt(QPoint(100, rowTop(1) + 5)).row(), 1);
        QVERIFY(!view()->indexAt(QPoint(100, rowTop(0) - 5)).isValid());
        shot("album-open-scrolled");
        // No row left by the filter: the text alone.
        auto* filter = topSheet(host.window())->findChild<QLineEdit*>(QStringLiteral("sheetFilter"));
        filter->setText(QStringLiteral("no such track"));
        QTRY_COMPARE(bar->maximum(), pane()->height() - view()->viewport()->height());
        filter->clear();
        QTRY_VERIFY(settled());
        button(QStringLiteral("Show less"))->click();
        host.window()->resize(1100, 700);
        QTRY_VERIFY(settled() && pane()->height() == folded);

        // Come after the page was scrolled, it leaves the rows where they are.
        core.browse().openAlbum(fake, [] {
            Playlist album {};
            album.id = album.title = QStringLiteral("later-long");
            album.kind = QStringLiteral("album");
            return album;
        }());
        QTRY_COMPARE(topSheet(host.window())->trackModel()->rowCount(), 40);
        QTRY_VERIFY(pane()->isHidden() && rowTop(0) == 0 && view()->verticalScrollBar()->maximum() > 500);
        view()->verticalScrollBar()->setValue(500);
        topSheet(host.window())->setAlbumAbout({ QString(QStringLiteral("Words of it. ")).repeated(100), {} });
        QTRY_VERIFY(settled() && pane()->height() > 50);
        QCOMPARE(rowTop(0), -500);
        QCOMPARE(view()->verticalScrollBar()->value(), 500 + pane()->height());
        // And so it does going.
        topSheet(host.window())->setAlbumAbout({});
        QTRY_COMPARE(view()->verticalScrollBar()->value(), 500);
        QCOMPARE(rowTop(0), -500);
        // At the top it's in view.
        view()->verticalScrollBar()->setValue(0);
        topSheet(host.window())->setAlbumAbout({ QStringLiteral("Words of it."), {} });
        QTRY_VERIFY(settled() && pane()->height() > 20);
        QCOMPARE(pane()->y(), 0);

        // Another album: its own text, folded, and no more of it than there is.
        open(QStringLiteral("about-short"));
        QTRY_VERIFY(button(QStringLiteral("Wikipedia")));
        QVERIFY(!button(QStringLiteral("Show more")) && !button(QStringLiteral("Show less")));
        shot("album-short");
        open(QStringLiteral("about-text"));
        QTRY_VERIFY(pane()->isVisible());
        QVERIFY(!button(QStringLiteral("Wikipedia")));
        open(QStringLiteral("about-link"));
        QTRY_VERIFY(button(QStringLiteral("Wikipedia")));
        shot("album-link");

        for (Rpc::RpcClient* client : core.sourceManager().clients())
            await(client->shutdown());
    }

    // Every move would otherwise rewrite the config file mid-drag.
    void aSplitterDragIsSavedOnceItSettles()
    {
        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        auto* sidebar = host.window()->findChild<QTreeView*>(QStringLiteral("sidebarView"));
        QVERIFY(sidebar != nullptr);
        auto* splitter = qobject_cast<QSplitter*>(sidebar->parentWidget());
        QVERIFY(splitter != nullptr);
        const double saved = core.settings().sidebarFraction();
        const auto fraction = [splitter]() {
            const QList<int> sizes = splitter->sizes();
            return double(sizes.at(0)) / (sizes.at(0) + sizes.at(1));
        };

        const auto drag = [splitter](int dx) {
            QWidget* handle = splitter->handle(1);
            const QPoint from = handle->rect().center();
            QTest::mousePress(handle, Qt::LeftButton, { }, from);
            QTest::mouseMove(handle, from + QPoint(dx, 0));
            QTest::mouseRelease(handle, Qt::LeftButton, { }, from + QPoint(dx, 0));
        };
        drag(60);
        QVERIFY(!qFuzzyCompare(fraction(), saved));
        QCOMPARE(core.settings().sidebarFraction(), saved);
        QTRY_COMPARE(core.settings().sidebarFraction(), fraction());

        // A window closed before the drag settles still saves it.
        drag(-30);
        const double last = fraction();
        QVERIFY(!qFuzzyCompare(core.settings().sidebarFraction(), last));
        QSignalSpy created(&host, &Ui::WindowHost::windowCreated);
        host.recreate();
        QVERIFY(created.wait(5000));
        QCOMPARE(core.settings().sidebarFraction(), last);
    }

    void toolbarIconsFollowAThemeFlip()
    {
        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        auto* bar = host.window()->findChild<Ui::NowPlayingBar*>();
        QVERIFY(bar != nullptr);
        // The color an icon's glyph is drawn in: its most opaque pixel.
        const auto glyphColor = [](const QAbstractButton* button) {
            const QImage image = button->icon().pixmap(button->iconSize()).toImage();
            QColor best = Qt::transparent;
            for (int y = 0; y < image.height(); ++y)
                for (int x = 0; x < image.width(); ++x)
                    if (image.pixelColor(x, y).alpha() > best.alpha())
                        best = image.pixelColor(x, y);
            best.setAlpha(255);
            return best.rgb();
        };
        const auto restingIcons = [&]() {
            QList<QAbstractButton*> buttons;
            for (QAbstractButton* button : bar->findChildren<QAbstractButton*>())
                if (button->property("variant") == "icon" && !button->isChecked() && !button->icon().isNull())
                    buttons.append(button);
            return buttons;
        };
        QVERIFY(!restingIcons().isEmpty());

        for (const Theme::Mode mode : { Theme::Mode::Dark, Theme::Mode::Light }) {
            Theme::setModeOverride(mode);
            for (QAbstractButton* button : restingIcons())
                QCOMPARE(glyphColor(button), Theme::palette(mode).inkSecondary.rgb());
        }
        Theme::setModeOverride(std::nullopt);
    }

    void theDownloadsPanelListsWhatsUnderWay()
    {
        App::DesktopCore core;
        core.settings().setDownloadsEnabled(true);
        core.settings().setDownloadDirectory(QDir::temp().filePath(QStringLiteral("cloudmus-tests-downloads")));
        Ui::WindowHost host(core);
        QSignalSpy loaded(&core.sources(), &ViewModel::Sources::playlistsLoaded);
        core.sourceManager().startAll();
        QVERIFY(loaded.wait(10000));

        // A track that hangs halfway, and a playlist queued behind it.
        Track slow;
        slow.id = QStringLiteral("slow");
        slow.title = QStringLiteral("A Track That Takes Its Time");
        core.downloads().downloadTrack(QStringLiteral("fake"), slow);
        core.downloads().downloadPlaylist(
            QStringLiteral("fake"), core.sources().playlists(QStringLiteral("fake")).first());
        QTRY_COMPARE(core.downloads().jobs().first().received, qint64(50));

        auto* panel = new Ui::DownloadsPanel(core.downloads(), core.nowPlaying());
        QWidget button;
        button.resize(36, 36);
        panel->popup(&button);
        QTRY_VERIFY(panel->isVisible());
        QVERIFY(panel->height() > 100);
        // A look at it, for whoever runs this with CLOUDMUS_TEST_SNAPSHOTS
        // set to a folder.
        const QString snapshots = qEnvironmentVariable("CLOUDMUS_TEST_SNAPSHOTS");
        if (!snapshots.isEmpty())
            panel->grab().save(QDir(snapshots).filePath(QStringLiteral("downloads-panel.png")));
        panel->close();

        core.downloads().cancel(core.downloads().jobs().first().id);
        QTRY_VERIFY(!core.downloads().isActive());
        core.settings().setDownloadsEnabled(false);
        for (Rpc::RpcClient* client : core.sourceManager().clients())
            await(client->shutdown());
    }

    void playingTrackScrollsIntoView()
    {
        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        QSignalSpy ready(&core.sourceManager(), &Rpc::SourceManager::sourceReady);
        core.sourceManager().startAll();
        QVERIFY(ready.wait(10000));

        auto* list = host.window()->findChild<QListView*>(QStringLiteral("trackListView"));
        QVERIFY(list != nullptr);
        QList<Track> tracks;
        for (int i = 0; i < 40; ++i) {
            Track track;
            track.id = QStringLiteral("t%1").arg(i);
            track.title = QStringLiteral("Track %1").arg(i);
            tracks.append(track);
        }
        core.playback().loadQueue(QStringLiteral("fake"), tracks, 30);
        QTRY_COMPARE(core.playback().currentIndex(), 30);
        QTRY_COMPARE(list->model()->rowCount(), 40);
        const auto rowRect = [list](int row) { return list->visualRect(list->model()->index(row, 0)); };
        const QRect viewport = list->viewport()->rect();
        // Where the list stops with `row` in the middle, as near as its
        // range allows.
        QScrollBar* bar = list->verticalScrollBar();
        const auto centered = [&](int row) {
            const QRect rect = rowRect(row);
            const int top = rect.top() + bar->value();
            return qBound(bar->minimum(), top + rect.height() / 2 - viewport.height() / 2, bar->maximum());
        };
        // The list glides there: wait for it to arrive.
        QTRY_VERIFY(viewport.contains(rowRect(30)));

        bar->setValue(0);
        core.playback().playAt(20);
        QTRY_COMPARE(core.playback().currentIndex(), 20);
        QTRY_COMPARE(bar->value(), centered(20));
        QVERIFY(bar->value() < bar->maximum()); // really in the middle, not just at the end

        const int scroll = list->verticalScrollBar()->value();
        core.playback().playAt(21);
        QTRY_COMPARE(core.playback().currentIndex(), 21);
        QCOMPARE(list->verticalScrollBar()->value(), scroll);

        list->verticalScrollBar()->setValue(list->verticalScrollBar()->maximum());
        core.playback().playAt(3);
        QTRY_COMPARE(core.playback().currentIndex(), 3);
        QTRY_COMPARE(bar->value(), centered(3));

        for (Rpc::RpcClient* client : core.sourceManager().clients())
            await(client->shutdown());
    }

    void savedTrackScrollsIntoViewWhenWindowOpens()
    {
        App::DesktopCore core;
        Playlist playlist;
        playlist.id = QStringLiteral("saved-scroll");
        playlist.title = QStringLiteral("Saved playlist");
        playlist.kind = QStringLiteral("playlist");
        QVector<Playback::QueueEntry> entries;
        for (int i = 0; i < 40; ++i) {
            Track track;
            track.id = QStringLiteral("saved-%1").arg(i);
            track.title = QStringLiteral("Saved track %1").arg(i);
            if (i == 35) {
                track.liked = true;
                core.trackStates().observe(QStringLiteral("fake"), track);
            }
            entries.append({ QStringLiteral("fake"), track });
        }
        core.activePlaylist().activate({ QStringLiteral("fake"), playlist }, entries, 35);
        core.settings().setLastActiveTrack(QStringLiteral("saved-35"), 35);
        core.activePlaylist().setContext({ QStringLiteral("fake"), playlist });

        Ui::WindowHost host(core);
        host.show();
        auto* list = host.window()->findChild<QListView*>(QStringLiteral("trackListView"));
        QVERIFY(list != nullptr);
        QTRY_COMPARE(list->model()->rowCount(), 40);
        const QModelIndex saved = list->model()->index(35, 0);
        QTRY_VERIFY(list->viewport()->rect().contains(list->visualRect(saved)));
        QVERIFY(!core.playback().hasCurrentTrack());
        auto* hero = host.window()->findChild<Ui::HeroPanel*>();
        QVERIFY(hero != nullptr);
        QCOMPARE(hero->accessibleName(), QStringLiteral("Saved track 35"));
        auto* play = hero->findChild<QPushButton*>(QStringLiteral("heroPlayButton"));
        QVERIFY(play != nullptr);
        QVERIFY(play->isVisible());
        auto* like = host.window()->findChild<QPushButton*>(QStringLiteral("likeButton"));
        QVERIFY(like != nullptr);
        QVERIFY(like->isChecked());
        Track refreshed = entries[35].track;
        refreshed.liked = false;
        core.trackStates().observe(QStringLiteral("fake"), refreshed);
        QVERIFY(!like->isChecked());
        refreshed.liked = true;
        core.trackStates().observe(QStringLiteral("fake"), refreshed);
        QVERIFY(like->isChecked());
    }

    void filterNarrowsTheActivePlaylist()
    {
        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        QSignalSpy ready(&core.sourceManager(), &Rpc::SourceManager::sourceReady);
        core.sourceManager().startAll();
        QVERIFY(ready.wait(10000));

        Playlist playlist;
        playlist.id = QStringLiteral("filtered");
        playlist.title = QStringLiteral("Filtered playlist");
        playlist.kind = QStringLiteral("playlist");
        QVector<Playback::QueueEntry> entries;
        for (int i = 0; i < 40; ++i) {
            Track track;
            track.id = QStringLiteral("t%1").arg(i);
            track.title = QStringLiteral("Track %1").arg(i);
            entries.append({ QStringLiteral("fake"), track });
        }
        core.activePlaylist().activate({ QStringLiteral("fake"), playlist }, entries, 0);

        auto* list = host.window()->findChild<QListView*>(QStringLiteral("trackListView"));
        auto* filter = host.window()->findChild<QLineEdit*>(QStringLiteral("trackListFilter"));
        QVERIFY(list != nullptr);
        QVERIFY(filter != nullptr);
        QTRY_COMPARE(list->model()->rowCount(), 40);

        // Ctrl+F goes to it; what's typed leaves the matching rows.
        host.window()->activateWindow();
        QVERIFY(QTest::qWaitForWindowActive(host.window()));
        QTest::keySequence(host.window(), QKeySequence::Find);
        QTRY_VERIFY(filter->hasFocus());
        QTest::keyClicks(filter, QStringLiteral("track 3"));
        QCOMPARE(list->model()->rowCount(), 11); // 3, 30..39
        const QString snapshots = qEnvironmentVariable("CLOUDMUS_TEST_SNAPSHOTS");
        if (!snapshots.isEmpty())
            host.window()->grab().save(QDir(snapshots).filePath(QStringLiteral("active-playlist-filter.png")));

        // A filtered row plays its own track of the playlist.
        QTest::keyClick(filter, Qt::Key_Down);
        QVERIFY(list->hasFocus());
        QTest::keyClick(list, Qt::Key_Down);
        QTest::keyClick(list, Qt::Key_Return);
        QTRY_COMPARE(core.playback().currentIndex(), 30);

        // Escape empties it; another closes it, back to the list.
        filter->setFocus();
        QTest::keyClick(filter, Qt::Key_Escape);
        QVERIFY(filter->text().isEmpty());
        QCOMPARE(list->model()->rowCount(), 40);
        QTest::keyClick(filter, Qt::Key_Escape);
        QVERIFY(list->hasFocus());
        QTRY_VERIFY(!filter->isVisible());

        // The search button opens and closes it, closing empties it.
        auto* search = host.window()->findChild<QToolButton*>(QStringLiteral("trackListSearch"));
        QVERIFY(search != nullptr);
        search->click();
        QVERIFY(filter->isVisible());
        QVERIFY(filter->hasFocus());
        filter->setText(QStringLiteral("track 3"));
        search->click();
        QVERIFY(filter->text().isEmpty());
        QTRY_VERIFY(!filter->isVisible());
        // Reopened while still on its way out, it stays.
        search->click();
        search->click();
        search->click();
        QTest::qWait(400);
        QVERIFY(filter->isVisible());
        QCOMPARE(filter->x(), Theme::Spacing::space3);
        QVERIFY(filter->geometry().right() < search->mapTo(search->parentWidget(), QPoint()).x());

        // A name too long for the bar is in its tooltip, a station's too.
        Playlist station = playlist;
        station.id = QStringLiteral("t1");
        station.kind = QStringLiteral("radioStation");
        station.title = QStringLiteral("Radio: ") + QStringLiteral("a very long track name ").repeated(20);
        core.activePlaylist().setContext({ QStringLiteral("fake"), station });
        QTRY_VERIFY(!filter->isVisible());
        QTRY_COMPARE(filter->parentWidget()->toolTip(), station.title);
        if (!snapshots.isEmpty())
            host.window()->grab().save(QDir(snapshots).filePath(QStringLiteral("active-playlist-title.png")));
        search->click();
        QVERIFY(filter->parentWidget()->toolTip().isEmpty());
        if (!snapshots.isEmpty()) {
            QTest::qWait(60);
            host.window()->grab().save(QDir(snapshots).filePath(QStringLiteral("active-playlist-moving.png")));
        }

        // Another playlist doesn't keep what was typed for this one.
        filter->setText(QStringLiteral("track 3"));
        Playlist other = playlist;
        other.id = QStringLiteral("other");
        core.activePlaylist().activate({ QStringLiteral("fake"), other }, entries, 0);
        QVERIFY(filter->text().isEmpty());
        QTRY_COMPARE(list->model()->rowCount(), 40);

        // The hero's title, cut off after its two lines, is in a tooltip too.
        auto* heroHint = host.window()->findChild<QWidget*>(QStringLiteral("heroTitleHint"));
        QVERIFY(heroHint != nullptr);
        QVERIFY(heroHint->isHidden());
        Track longTrack;
        longTrack.id = QStringLiteral("long");
        longTrack.title = QStringLiteral("An endless track name ").repeated(30);
        core.playback().loadQueue(QStringLiteral("fake"), { longTrack }, 0);
        QTRY_VERIFY(!heroHint->isHidden());
        QCOMPARE(heroHint->toolTip(), longTrack.title);

        for (Rpc::RpcClient* client : core.sourceManager().clients())
            await(client->shutdown());
    }

    void playButtonStartsAnAvailablePlaylist()
    {
        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        QSignalSpy ready(&core.sourceManager(), &Rpc::SourceManager::sourceReady);
        core.sourceManager().startAll();
        QVERIFY(ready.wait(10000));

        Track track;
        track.id = QStringLiteral("t1");
        track.title = QStringLiteral("Track 1");
        Playlist playlist;
        playlist.id = QStringLiteral("p1");
        playlist.title = QStringLiteral("First");
        playlist.kind = QStringLiteral("playlist");
        core.activePlaylist().setContext({ QStringLiteral("fake"), playlist });
        core.playback().loadQueue(QStringLiteral("fake"), { track }, 0);
        QTRY_VERIFY(core.playback().hasCurrentTrack());
        core.playback().stop();
        QVERIFY(!core.playback().hasCurrentTrack());

        auto* play = host.window()->findChild<QPushButton*>(QStringLiteral("playPauseButton"));
        QVERIFY(play != nullptr);
        QVERIFY(play->isEnabled());
        QTest::mouseClick(play, Qt::LeftButton);
        QTRY_VERIFY(core.playback().hasCurrentTrack());

        for (Rpc::RpcClient* client : core.sourceManager().clients())
            await(client->shutdown());
    }

#ifdef Q_OS_LINUX
    void mprisSeekAndVolumeFollowThePlayer()
    {
        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        QSignalSpy ready(&core.sourceManager(), &Rpc::SourceManager::sourceReady);
        core.sourceManager().startAll();
        QVERIFY(ready.wait(10000));

        QObject adaptorHost;
        Integration::MprisPlayerAdaptor adaptor(core.playback(), core.nowPlaying(), core.coverArtCache(), &adaptorHost);
        QSignalSpy seeked(&adaptor, &Integration::MprisPlayerAdaptor::Seeked);
        auto* slider = host.window()->findChild<QSlider*>(QStringLiteral("volumeSlider"));
        QVERIFY(slider != nullptr);
        adaptor.setVolume(0.42);
        QCOMPARE(core.nowPlaying().volume(), 42);
        QCOMPARE(core.settings().volume(), 42);
        QCOMPARE(slider->value(), 42);
        QCOMPARE(adaptor.volume(), 0.42);

        Track track;
        track.id = QStringLiteral("t1");
        track.title = QStringLiteral("Track 1");
        track.durationMs = 180000;
        core.playback().loadQueue(QStringLiteral("fake"), { track }, 0);
        QTRY_VERIFY(core.playback().hasCurrentTrack());
        QVERIFY(adaptor.canSeek());
        const auto trackId = adaptor.metadata().value(QStringLiteral("mpris:trackid")).value<QDBusObjectPath>();
        adaptor.SetPosition(QDBusObjectPath(QStringLiteral("/org/cloudmus/Track/stale")), 20000000);
        QCOMPARE(adaptor.position(), 0);
        adaptor.SetPosition(trackId, 20000000);
        QCOMPARE(adaptor.position(), 20000000);
        QCOMPARE(seeked.count(), 1);
        adaptor.Seek(-5000000);
        QCOMPARE(adaptor.position(), 15000000);
        QCOMPARE(seeked.count(), 2);
        adaptor.SetPosition(trackId, 181000000);
        QCOMPARE(adaptor.position(), 15000000);

        // A cover goes out as a file of ours, not as the URL the desktop
        // would have to fetch itself — here the album's, the track has none.
        QTemporaryDir coverDir;
        QImage image(64, 64, QImage::Format_RGB32);
        image.fill(Qt::darkCyan);
        const QString coverPath = coverDir.filePath(QStringLiteral("album.jpg"));
        QVERIFY(image.save(coverPath));
        Track withCover = track;
        withCover.id = QStringLiteral("t2");
        withCover.album
            = Album { QStringLiteral("a1"), QStringLiteral("Album"), QUrl::fromLocalFile(coverPath).toString() };
        core.playback().loadQueue(QStringLiteral("fake"), { withCover }, 0);
        QTRY_COMPARE(adaptor.metadata().value(QStringLiteral("mpris:artUrl")).toString(),
            QUrl::fromLocalFile(coverPath).toString());

        core.playback().stop();
        QVERIFY(!adaptor.canSeek());
        QCOMPARE(adaptor.position(), 0);
        QVERIFY(adaptor.metadata().isEmpty());
        for (Rpc::RpcClient* client : core.sourceManager().clients())
            await(client->shutdown());
    }
#endif

    // A termination the platform starts (macOS's Dock Quit, a log-out)
    // arrives as a QEvent::Quit on the application object: vetoed there
    // and turned into the same graceful quit as the Quit menu item. The
    // one the app itself sends last (main.cpp, once the backends are
    // down) is the same event — that one must pass the filter through to
    // Qt, whose default handling ends the app; catching it again would
    // never let the app end. Here it is intercepted just short of that
    // handling: letting it run would exit() the event loop mid-test, and
    // quitNow then sticks for the rest of the binary (QEventLoop::exec
    // refuses to run), breaking every later QSignalSpy::wait.
    void quitEventStartsAGracefulQuitAndLetsTheFinalOneThrough()
    {
        QuitEventSink sink;
        qApp->installEventFilter(&sink);

        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        QSignalSpy quitting(&host, &Ui::WindowHost::aboutToReallyQuit);

        QEvent platformQuit(QEvent::Quit);
        QVERIFY(QApplication::sendEvent(qApp, &platformQuit));
        QVERIFY(!platformQuit.isAccepted()); // the termination is vetoed, not run
        QCOMPARE(sink.seen, 0);
        QCOMPARE(quitting.count(), 1);
        QVERIFY(!host.window()->isVisible()); // closed as the Quit menu item closes it

        QEvent ownQuit(QEvent::Quit);
        QApplication::sendEvent(qApp, &ownQuit);
        QCOMPARE(sink.seen, 1); // passed the guard, on its way to ending the app
        QCOMPARE(quitting.count(), 1); // nothing started anew
    }

    // The window quitting on its own, not through WindowHost::quit() — its
    // menu's Quit item, or its close button with closing to the tray off:
    // the final Quit event must pass the filter all the same.
    void quitFromTheWindowLetsTheFinalQuitThrough()
    {
        QuitEventSink sink;
        qApp->installEventFilter(&sink);

        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        QSignalSpy quitting(&host, &Ui::WindowHost::aboutToReallyQuit);

        host.window()->quitForReal();
        QCOMPARE(quitting.count(), 1);

        QEvent ownQuit(QEvent::Quit);
        QApplication::sendEvent(qApp, &ownQuit);
        QCOMPARE(sink.seen, 1);
        QCOMPARE(quitting.count(), 1);
    }

    // The Quit item picked again while the quit it started is still
    // shutting the backends down (the tray's item stays clickable):
    // aboutToReallyQuit fires once, not once per pick — see
    // MainWindow::closeEvent.
    void quittingTwiceAnnouncesOnce()
    {
        App::DesktopCore core;
        Ui::WindowHost host(core);
        host.show();
        QSignalSpy quitting(&host, &Ui::WindowHost::aboutToReallyQuit);
        host.quit();
        host.quit();
        QCOMPARE(quitting.count(), 1);
        QVERIFY(!host.window()->isVisible());
    }

private:
    // Install before the host, so that it runs after the host's filter
    // (event filters run last-installed-first): the host decides on
    // each Quit event; only one it passed through reaches the sink.
    struct QuitEventSink : QObject {
        int seen = 0;
        bool eventFilter(QObject* watched, QEvent* event) override
        {
            if (watched == qApp && event->type() == QEvent::Quit) {
                ++seen;
                return true; // consumed in Qt default handling's stead
            }
            return false;
        }
    };
};

QObject* makeWindowHostTest() { return new WindowHostTest; }

} // namespace Tests

#include "WindowHostTest.moc"
