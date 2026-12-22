#include <QDir>
#include <QFile>
#include <QJsonDocument>
#include <QLabel>
#include <QLineEdit>
#include <QListView>
#include <QPointer>
#include <QPushButton>
#include <QScrollBar>
#include <QSignalSpy>
#include <QTest>
#include <QToolButton>
#include <QTreeView>

#include <algorithm>

#include "CoverArtCache.h"
#include "DesktopCore.h"
#include "FakeBackend.h"
#include "MainWindow.h"
#include "Paths.h"
#include "PictureTile.h"
#include "PlaylistSheet.h"
#include "SearchPanel.h"
#include "TestSupport.h"
#include "TrackListModel.h"

namespace Tests {

namespace {
using Page = ViewModel::Browse::Page;
const QString kFirst = QStringLiteral("search-first");
const QString kSecond = QStringLiteral("search-second");

QModelIndex searchRow(const QTreeView& sidebar)
{
    using Sidebar = ViewModel::SidebarModel;
    for (int row = 0; row < sidebar.model()->rowCount(); ++row) {
        const auto index = sidebar.model()->index(row, 0);
        if (index.data(Sidebar::KindRole).toInt() == int(Sidebar::Kind::Search))
            return index;
    }
    return {};
}
}

class SearchPageTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        installFakeBackendManifests({
            { kFirst, QStringLiteral("First Search") },
            { kSecond, QStringLiteral("Second Search"), 40 },
        });
        const QDir dir(Config::configHome() + QStringLiteral("/cloudmus/backends.d"));
        QVERIFY(QFile::copy(QStringLiteral(":/icons/symbols/album.svg"), dir.filePath(QStringLiteral("first.svg"))));
        QVERIFY(QFile::copy(QStringLiteral(":/icons/symbols/person.svg"), dir.filePath(QStringLiteral("second.svg"))));
        setIcon(dir, kFirst, QStringLiteral("first.svg"));
        setIcon(dir, kSecond, QStringLiteral("second.svg"));

        Config::Settings settings;
        settings.setIntroductionSeen(true);
        settings.setSidebarSelection({});
        settings.setDisabledSearchSources({});
        settings.setResumePlaybackAtStartup(false);
    }

    void cleanup() { installFakeBackendManifest(); }

    void opensFromSidebarAndShortcutAndEscapeClearsBeforeClosing()
    {
        App::DesktopCore core;
        Ui::MainWindow window(core);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        auto* sidebar = window.findChild<QTreeView*>(QStringLiteral("sidebarView"));
        const QModelIndex index = searchRow(*sidebar);
        QVERIFY(index.isValid());
        QTest::mouseClick(sidebar->viewport(), Qt::LeftButton, {}, sidebar->visualRect(index).center());
        QTRY_COMPARE(core.browse().page(), Page::Search);
        auto* field = searchEdit(window);
        QVERIFY(field);
        QTRY_VERIFY(field->hasFocus());
        QCOMPARE(sidebar->currentIndex(), index);
        QCOMPARE(core.browse().selectionKey(), QStringLiteral("search"));
        QTest::keyClicks(field, "sea");
        QCOMPARE(core.search().query(), QStringLiteral("sea"));

        field->deselect();
        QTest::keyClick(field, Qt::Key_K, Qt::ControlModifier);
        QTRY_COMPARE(field->selectedText(), QStringLiteral("sea"));
        QCOMPARE(core.browse().entries().size(), 1);
        QTest::keyClick(field, Qt::Key_Escape);
        QTRY_VERIFY(field->text().isEmpty());
        QCOMPARE(core.search().query(), QString());
        QCOMPARE(core.browse().page(), Page::Search);
        QTest::keyClick(field, Qt::Key_Escape);
        QTRY_COMPARE(core.browse().page(), Page::None);

        sidebar->setCurrentIndex(index);
        sidebar->setFocus();
        QTest::keyClick(sidebar, Qt::Key_Return);
        QTRY_COMPARE(core.browse().page(), Page::Search);
        core.browse().close();
        QTest::keyClick(sidebar, Qt::Key_K, Qt::ControlModifier);
        QTRY_COMPARE(core.browse().page(), Page::Search);
    }

    void resultsKeepTheirSheetAndPlayTracksAndReflectChipChoices()
    {
        App::DesktopCore core;
        Ui::MainWindow window(core);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        core.sourceManager().startAll();
        QTRY_COMPARE(core.search().sources().size(), 2);
        QTest::keyClick(&window, Qt::Key_K, Qt::ControlModifier);
        QTRY_COMPARE(core.browse().page(), Page::Search);
        auto* sheet = window.findChild<Ui::PlaylistSheet*>(QStringLiteral("searchSheet"));
        QVERIFY(sheet);
        auto* field = searchEdit(window);
        QTRY_VERIFY(field->hasFocus());
        QTest::keyClicks(field, "sea");
        // The normal debounced route is enough to show the results.
        QTRY_VERIFY(hasSource(sheet, kFirst) && hasSource(sheet, kSecond));
        QVERIFY(!sheet->trackModel()->index(0, 0).data(ViewModel::TrackListModel::SourceIconPathRole).toString().isEmpty());
        auto* artist = sheet->searchPanel()->findChild<Ui::PictureTile*>(QStringLiteral("searchArtistTile"));
        auto* album = sheet->searchPanel()->findChild<Ui::PictureTile*>(QStringLiteral("searchAlbumTile"));
        QVERIFY(artist);
        QVERIFY(album);
        QVERIFY(!artist->badgeIconPath().isEmpty());
        QVERIFY(!album->badgeIconPath().isEmpty());

        QTest::keyClick(field, Qt::Key_Down);
        QTRY_VERIFY(sheet->trackView()->hasFocus());
        const QModelIndex selected = sheet->trackView()->model()->index(sheet->trackView()->model()->rowCount() - 1, 0);
        sheet->trackView()->setCurrentIndex(selected);
        sheet->trackView()->scrollTo(selected);
        const int scroll = sheet->trackView()->verticalScrollBar()->value();
        const auto trackId = selected.data(ViewModel::TrackListModel::TrackIdRole).toString();
        QTest::mouseClick(artist, Qt::LeftButton);
        QTRY_COMPARE(core.browse().page(), Page::Artist);
        auto* sidebar = window.findChild<QTreeView*>(QStringLiteral("sidebarView"));
        QCOMPARE(sidebar->currentIndex(), searchRow(*sidebar));
        auto* artistSheet = findVisibleArtist(window);
        QTRY_VERIFY((artistSheet = findVisibleArtist(window)));
        artistSheet->findChild<QToolButton*>(QStringLiteral("sheetBack"))->click();
        QTRY_COMPARE(core.browse().page(), Page::Search);
        // The same sheet, including its current row, remains below the artist.
        QTRY_VERIFY(sheet->isVisible());
        QCOMPARE(sheet->trackView()->currentIndex().data(ViewModel::TrackListModel::TrackIdRole).toString(), trackId);
        QCOMPARE(sheet->trackView()->verticalScrollBar()->value(), scroll);
        QTest::mouseClick(artist, Qt::LeftButton);
        QTRY_COMPARE(core.browse().page(), Page::Artist);
        QTest::keyClick(&window, Qt::Key_K, Qt::ControlModifier);
        QTRY_COMPARE(core.browse().page(), Page::Search);
        QTRY_VERIFY(field->hasFocus());
        QCOMPARE(field->selectedText(), QStringLiteral("sea"));
        QCOMPARE(core.browse().entries().size(), 1);

        auto* first = chip(sheet, kFirst);
        auto* second = chip(sheet, kSecond);
        QVERIFY(first && second);
        first->setFocus();
        QTest::keyClick(first, Qt::Key_Space);
        QTRY_VERIFY(!first->isChecked());
        QTRY_VERIFY(!hasSource(sheet, kFirst) && hasSource(sheet, kSecond));
        second->setFocus();
        QTest::keyClick(second, Qt::Key_Return);
        QVERIFY(second->isChecked());
        QVERIFY(sheet->trackModel()->index(0, 0).data(ViewModel::TrackListModel::SourceIconPathRole).toString().isEmpty());
        for (const auto* tile : sheet->searchPanel()->findChildren<Ui::PictureTile*>()) {
            if (tile->isVisible())
                QVERIFY(tile->badgeIconPath().isEmpty());
        }

        auto* view = sheet->trackView();
        view->scrollToTop();
        const auto row = view->model()->index(0, 0);
        const auto hit = view->visualRect(row).center();
        const auto chosen = row.data(ViewModel::TrackListModel::TrackIdRole).toString();
        const auto active = core.activePlaylist().context();
        QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, hit);
        QTest::mouseDClick(view->viewport(), Qt::LeftButton, {}, hit);
        QTRY_COMPARE(core.browse().page(), Page::None);
        QVERIFY(core.activePlaylist().context().sameAs(active));
        QTRY_VERIFY(core.playback().hasCurrentTrack());
        QCOMPARE(core.playback().currentSourceId(), kSecond);
        QCOMPARE(core.playback().currentTrack().id, chosen);
        for (Rpc::RpcClient* client : core.sourceManager().clients())
            await(client->shutdown());
    }

    void searchesEverywhereFromTrackFilters()
    {
        App::DesktopCore core;
        Ui::MainWindow window(core);
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        core.sourceManager().startAll();
        QTRY_COMPARE(core.search().sources().size(), 2);
        QTRY_VERIFY(!core.sources().playlists(kFirst).isEmpty());

        core.browse().openPlaylist(kFirst, core.sources().playlists(kFirst).first());
        QTRY_COMPARE(core.browse().page(), Page::Playlist);
        auto* filter = window.findChild<QLineEdit*>(QStringLiteral("sheetFilter"));
        QVERIFY(filter);
        auto* button = searchEverywhereButton(filter);
        QVERIFY(button);
        QVERIFY(!button->isVisible());
        QTest::keyClicks(filter, "sea");
        QTRY_VERIFY(button->isVisible());
        const auto buttons = filter->findChildren<QToolButton*>();
        const auto clear = std::find_if(buttons.cbegin(), buttons.cend(), [button](const QToolButton* candidate) {
            return candidate->isVisible() && candidate->x() > button->x();
        });
        QVERIFY(clear != buttons.cend());
        QTest::mouseClick(*clear, Qt::LeftButton);
        QVERIFY(filter->text().isEmpty());
        QVERIFY(!button->isVisible());
        QTest::keyClicks(filter, "sea");
        QTest::mouseClick(button, Qt::LeftButton);
        QCOMPARE(core.browse().page(), Page::Search);
        QCOMPARE(core.search().query(), QStringLiteral("sea"));
        auto* field = searchEdit(window);
        QVERIFY(field);
        QCOMPARE(field->text(), QStringLiteral("sea"));
        QCOMPARE(field->cursorPosition(), field->text().size());
        QTRY_VERIFY(field->hasFocus());
        auto* sheet = window.findChild<Ui::PlaylistSheet*>(QStringLiteral("searchSheet"));
        QVERIFY(sheet);
        QTRY_VERIFY(hasSource(sheet, kFirst) && hasSource(sheet, kSecond));

        auto* artist = sheet->searchPanel()->findChild<Ui::PictureTile*>(QStringLiteral("searchArtistTile"));
        QVERIFY(artist);
        QTest::mouseClick(artist, Qt::LeftButton);
        QTRY_COMPARE(core.browse().page(), Page::Artist);
        const auto visibleArtistFilter = [&]() -> QLineEdit* {
            for (auto* candidate : window.findChildren<QLineEdit*>(QStringLiteral("sheetFilter"))) {
                if (candidate != filter && candidate->isVisible())
                    return candidate;
            }
            return nullptr;
        };
        QLineEdit* artistFilter = nullptr;
        QTRY_VERIFY((artistFilter = visibleArtistFilter()));
        QTest::keyClicks(artistFilter, "ocean");
        auto* artistButton = searchEverywhereButton(artistFilter);
        QVERIFY(artistButton);
        QTRY_VERIFY(artistButton->isVisible());
        QTest::mouseClick(artistButton, Qt::LeftButton);
        QCOMPARE(core.browse().page(), Page::Search);
        QCOMPARE(searchEdit(window), field);
        QCOMPARE(field->text(), QStringLiteral("ocean"));
        QCOMPARE(core.search().query(), field->text());
        QCOMPARE(field->cursorPosition(), field->text().size());
        QTRY_VERIFY(field->hasFocus());

        const QPointer<QLineEdit> leavingField(field);
        core.browse().back();
        QTRY_VERIFY(filter->isVisible());
        QCOMPARE(filter->text(), QString());
        QTRY_VERIFY(leavingField.isNull());
        core.browse().close();
        Playlist active;
        active.id = QStringLiteral("active-filter");
        active.title = QStringLiteral("Active playlist");
        active.kind = QStringLiteral("playlist");
        Track track;
        track.id = QStringLiteral("track-1");
        track.title = QStringLiteral("Sea");
        core.activePlaylist().activate({ kFirst, active }, { { kFirst, track } }, 0);
        auto* activeFilter = window.findChild<QLineEdit*>(QStringLiteral("trackListFilter"));
        QVERIFY(activeFilter);
        QTest::keySequence(&window, QKeySequence::Find);
        QTRY_VERIFY(activeFilter->hasFocus());
        auto* activeButton = searchEverywhereButton(activeFilter);
        QVERIFY(activeButton);
        QVERIFY(!activeButton->isVisible());
        QTest::keyClicks(activeFilter, "sea");
        QTRY_VERIFY(activeButton->isVisible());
        QTest::mouseClick(activeButton, Qt::LeftButton);
        QCOMPARE(core.browse().page(), Page::Search);
        QCOMPARE(core.search().query(), QStringLiteral("sea"));
        QCOMPARE(searchEdit(window)->text(), QStringLiteral("sea"));
        QCOMPARE(activeFilter->text(), QString());
        QTRY_VERIFY(!activeFilter->isVisible());
        auto* activeSearch = window.findChild<Ui::PlaylistSheet*>(QStringLiteral("searchSheet"));
        QVERIFY(activeSearch);
        QTRY_VERIFY(hasSource(activeSearch, kFirst) && hasSource(activeSearch, kSecond));
        for (Rpc::RpcClient* client : core.sourceManager().clients())
            await(client->shutdown());
    }

    // More tiles than fit in the first rows wait behind "Show all"; what was
    // shown and still is keeps its tile, so its picture doesn't blink.
    void middleClickAsksForATilesPictureOnly()
    {
        Covers::CoverArtCache covers;
        QWidget window;
        Ui::PictureTile with(
            &covers, QStringLiteral("A"), { }, QStringLiteral("file:///no/such/cover"), { }, false, &window);
        Ui::PictureTile without(&covers, QStringLiteral("B"), { }, { }, { }, false, &window);
        with.resize(with.sizeHint());
        without.resize(without.sizeHint());
        QSignalSpy clicked(&with, &QAbstractButton::clicked);
        QSignalSpy wanted(&with, &Ui::PictureTile::imageRequested);
        QSignalSpy none(&without, &Ui::PictureTile::imageRequested);
        QTest::mouseClick(&with, Qt::MiddleButton);
        QTest::mouseClick(&without, Qt::MiddleButton);
        QCOMPARE(wanted.size(), 1);
        QCOMPARE(none.size(), 0);
        QCOMPARE(clicked.size(), 0);
    }

    void manyResultsAreFoldedAndKeepTheirTiles()
    {
        Covers::CoverArtCache covers;
        Ui::SearchPanel panel(&covers);
        panel.resize(420, 600);
        panel.show();
        QVERIFY(QTest::qWaitForWindowExposed(&panel));
        const auto rows = [](int from, int count) {
            QList<ViewModel::Search::ArtistRow> artists;
            for (int i = from; i < from + count; ++i) {
                ViewModel::Search::ArtistRow row;
                row.sourceId = kFirst;
                row.artist.id = QString::number(i);
                row.artist.name = QStringLiteral("Artist %1").arg(i);
                artists.append(row);
            }
            return artists;
        };
        const auto shown = [&panel] {
            int count = 0;
            for (const auto* tile : panel.findChildren<Ui::PictureTile*>(QStringLiteral("searchArtistTile")))
                count += tile->isVisible() ? 1 : 0;
            return count;
        };
        panel.setResults(rows(0, 12), { });
        QPushButton* more = nullptr;
        for (auto* button : panel.findChildren<QPushButton*>()) {
            if (button->isVisible())
                more = button;
        }
        QVERIFY(more);
        const int narrow = shown();
        QVERIFY(narrow > 0 && narrow < 12);
        panel.resize(720, 600);
        QTRY_VERIFY(shown() > narrow);
        QVERIFY(shown() < 12);

        more->click();
        QCOMPARE(shown(), 12);
        panel.resize(420, 600);
        QTest::qWait(50);
        QCOMPARE(shown(), 12);

        // A late source's row comes first: the others stay, and stay unfolded.
        const auto before = panel.findChildren<Ui::PictureTile*>(QStringLiteral("searchArtistTile"));
        panel.setResults(rows(100, 1) + rows(0, 12), { });
        const auto after = panel.findChildren<Ui::PictureTile*>(QStringLiteral("searchArtistTile"));
        QCOMPARE(after.size(), 13);
        for (auto* tile : before)
            QVERIFY(after.contains(tile));
        QCOMPARE(shown(), 13);

        panel.showFromTop();
        QCOMPARE(shown(), narrow);
        panel.setResults(rows(0, 1), { });
        QCOMPARE(shown(), 1);
        QVERIFY(!more->isVisible());
    }

private:
    static void setIcon(const QDir& dir, const QString& id, const QString& icon)
    {
        QFile file(dir.filePath(id + QStringLiteral(".json")));
        QVERIFY(file.open(QIODevice::ReadWrite));
        auto manifest = QJsonDocument::fromJson(file.readAll()).object();
        manifest.insert(QStringLiteral("icon"), icon);
        QVERIFY(file.resize(0));
        QVERIFY(file.seek(0));
        QVERIFY(file.write(QJsonDocument(manifest).toJson()) > 0);
    }

    static QToolButton* searchEverywhereButton(QLineEdit* field)
    {
        for (auto* button : field->findChildren<QToolButton*>()) {
            if (button->accessibleName() == QStringLiteral("Search everywhere"))
                return button;
        }
        return nullptr;
    }

    static QLineEdit* searchEdit(QWidget& window)
    {
        return window.findChild<QLineEdit*>(QStringLiteral("searchEdit"));
    }

    static Ui::PlaylistSheet* findVisibleArtist(QWidget& window)
    {
        for (auto* sheet : window.findChildren<Ui::PlaylistSheet*>()) {
            if (sheet->isVisible() && sheet->objectName() != QStringLiteral("searchSheet") && sheet->isPresented())
                return sheet;
        }
        return nullptr;
    }

    static QPushButton* chip(Ui::PlaylistSheet* sheet, const QString& id)
    {
        for (auto* button : sheet->findChildren<QPushButton*>(QStringLiteral("searchSourceChip"))) {
            if (button->property("sourceId").toString() == id)
                return button;
        }
        return nullptr;
    }

    static bool hasSource(Ui::PlaylistSheet* sheet, const QString& id)
    {
        for (int row = 0; row < sheet->trackModel()->rowCount(); ++row) {
            if (sheet->trackModel()->sourceIdAt(row) == id)
                return true;
        }
        return false;
    }
};

QObject* makeSearchPageTest() { return new SearchPageTest; }

} // namespace Tests

#include "SearchPageTest.moc"
