#pragma once

#include <QWidget>

#include "HeadedListView.h"
#include "Models.h"
#include "Search.h"

class QHBoxLayout;
class QLabel;
class QLineEdit;
class QProgressBar;
class QPushButton;
class QShortcut;
class QStackedWidget;
class QToolButton;
class QVBoxLayout;

namespace Covers {
class CoverArtCache;
}

namespace ViewModel {
class TrackFilterModel;
class TrackListModel;
struct AlbumAbout;
}

namespace Ui {

class AlbumAboutPane;
class AnimatedPresenter;
class ArtistPanel;
class EmptyStatePlaceholder;
class FlowLayout;
class HeroPanel;
class SearchPanel;
class SourcePanel;
using ViewModel::TrackListModel;
class TrackRowDelegate;

// Full-cover sheet over the main content area (hero + active playlist)
// for looking at anything that isn't the active playlist: another
// playlist, Liked, History, a radio station, or a backend's page. Slides
// in from the left while fading in, and back out the same way (see
// AnimatedPresenter). Closing it — the back button, Esc — reveals the active playlist
// again underneath; MainWindow decides what starting a track here means
// (activating this playlist).
//
// Only presentation lives here: MainWindow fills trackModel(), sets the
// header, and reacts to the signals.
class PlaylistSheet : public QWidget {
    Q_OBJECT

public:
    PlaylistSheet(Covers::CoverArtCache* coverCache, QWidget* parent);

    // Track list page (a playlist, Liked, History). `coverUrl` may be
    // empty, in which case a cover is generated from `coverSeed`, with the
    // `coverIcon` symbol (ViewModel::coverIconSymbol()) over it, if given.
    // `canPlayAll` shows the header's Play button. Clears the filter.
    void showTracks(const QString& title, const QString& subtitle, const QString& coverUrl, const QString& coverSeed,
        const QString& coverIcon, bool canPlayAll);
    // A continuous radio station: nothing to list, so the whole sheet is a
    // HeroPanel promoting it — gradient background, big cover, title,
    // description and Play (which emits playAllClicked()) — as the main
    // screen shows an idle active station. Only the back button stays.
    void showRadio(const Playlist& station);
    // The same page's header anew, the rows and the filter left as they are.
    void setTracksHeader(const QString& title, const QString& subtitle, const QString& coverUrl,
        const QString& coverSeed, const QString& coverIcon);
    // An artist's page: artistPanel(), filled by MainWindow, beside their
    // popular tracks. Then setArtistHeader() as what's known of them comes in;
    // without tracks the panel has the whole width.
    void showArtist();
    void setArtistHeader(const QString& name, const QString& facts, const QString& coverUrl, bool hasTracks);
    // What there is to read about the album, over its tracks.
    void setAlbumAbout(const ViewModel::AlbumAbout& about);
    // The start of the subtitle that can be clicked (an album's artists); empty: none.
    void setSubtitleLink(const QString& text);
    // The header's star: shown if `available`, filled if `on`.
    void setStar(bool available, bool on);
    // Under another sheet: out of the way of Escape and Tab, all it shows kept.
    void setCovered(bool covered);
    void showSearch(const QString& query);
    void setSearchText(const QString& text);
    void focusSearch(bool selectAll = false);
    // The results of another query: the list and the panel at their tops.
    void showSearchFromTop();
    // `showSources`: the results say which source they are from.
    void setSearchSources(const QList<ViewModel::Search::Source>& sources, bool showSources);
    void setSearchState(ViewModel::Search::State state, bool searching, const QStringList& failures, const QString& error);
    SearchPanel* searchPanel() const { return searchPanel_; }

    // A backend's page — sourcePanel(), filled by MainWindow. The header
    // shows the source like a playlist: a generated cover with the
    // source's own icon (`iconPath`, may be empty) — or its full-color logo
    // instead, if it has one (`logoPath`) — name and description.
    void showSource(const QString& name, const QString& description, const QString& iconPath, const QString& logoPath);
    void setSubtitle(const QString& subtitle);
    // The header's Save to Downloads button, next to Play — for a
    // playlist that can be saved (downloads on, its source downloads).
    void setDownloadAvailable(bool available);
    void setBusy(bool busy);
    // Repaints the track rows (e.g. the delegate's now-playing highlight moved).
    void updateRows();

    TrackListModel* trackModel() const { return trackModel_; }
    TrackRowDelegate* trackDelegate() const { return trackDelegate_; }
    SourcePanel* sourcePanel() const { return sourcePanel_; }
    ArtistPanel* artistPanel() const { return artistPanel_; }
    QListView* trackView() const { return trackView_; }

    void present();
    // In the place of `previous`, another of the sidebar's pages, going the way
    // the sidebar does: down (1) or up (-1).
    void presentInPlaceOf(PlaylistSheet* previous, int direction);
    void dismiss();
    bool isPresented() const;

signals:
    // Rows are trackModel() rows, already mapped through the filter.
    void trackActivated(int row);
    void trackContextMenuRequested(int row, const QPoint& globalPos);
    void playAllClicked();
    void downloadAllClicked();
    void starClicked();
    void subtitleLinkClicked(const QPoint& globalPos);
    // Middle click on it.
    void subtitleLinkImageRequested(const QPoint& globalPos);
    // The header's cover is clicked: to be looked at, from `rect` (in the window).
    void coverClicked(const QRect& rect);
    // present()'s animation is over.
    void presentFinished();
    // A backend's page: its menu is wanted, from this button.
    void sourceMenuRequested(QWidget* button);
    void closeRequested();
    void searchEdited(const QString& text);
    void searchSubmitted();
    void searchRetryRequested();
    void searchEverywhereRequested(const QString& text);
    void searchSourceToggled(const QString& sourceId, bool enabled);
    // The slide-out animation finished (not emitted by a no-op dismiss()).
    void dismissed();
    // present()/dismiss() called: the logical state changed, before any animation ends.
    void presentedChanged(bool presented);

protected:
    void paintEvent(QPaintEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void setHeader(const QString& title, const QString& subtitle, const QString& coverUrl, const QString& coverSeed,
        const QString& iconPath = QString(), const QString& logoPath = QString());
    void focusSearchResults();
    int sourceRow(const QModelIndex& viewIndex) const;

    class HeaderInfo;

    HeaderInfo* headerInfo_ = nullptr;
    QPushButton* playAllButton_ = nullptr;
    QToolButton* downloadAllButton_ = nullptr;
    QToolButton* starButton_ = nullptr;
    bool starred_ = false;
    QToolButton* backButton_ = nullptr;
    QToolButton* sourceMenuButton_ = nullptr;
    QLineEdit* filterEdit_ = nullptr;
    QHBoxLayout* headerRow_ = nullptr;
    QVBoxLayout* headerBlock_ = nullptr;
    QLineEdit* searchEdit_ = nullptr;
    QWidget* searchChips_ = nullptr;
    FlowLayout* searchChipLayout_ = nullptr;
    QLabel* searchFailures_ = nullptr;
    SearchPanel* searchPanel_ = nullptr;
    EmptyStatePlaceholder* searchPlaceholder_ = nullptr;
    QStackedWidget* pages_ = nullptr;
    QWidget* trackPage_ = nullptr; // artistPanel_ (an artist's page) and trackView_
    ArtistPanel* artistPanel_ = nullptr;
    QWidget* tracksBox_ = nullptr; // trackView_ under its heading
    QWidget* popularTitle_ = nullptr; // an artist's page
    AlbumAboutPane* albumAbout_ = nullptr; // an album's, heading trackView_
    // The popular tracks are there to list.
    bool hasTracks_ = true;
    void showPopular();
    HeadedListView* trackView_ = nullptr;
    HeroPanel* radioHero_ = nullptr; // over the whole sheet, under backButton_
    QProgressBar* busyIndicator_ = nullptr;
    SourcePanel* sourcePanel_ = nullptr;
    TrackListModel* trackModel_ = nullptr;
    ViewModel::TrackFilterModel* filterProxy_ = nullptr;
    TrackRowDelegate* trackDelegate_ = nullptr;
    AnimatedPresenter* presenter_ = nullptr;
    QShortcut* escapeShortcut_ = nullptr;
};

} // namespace Ui
