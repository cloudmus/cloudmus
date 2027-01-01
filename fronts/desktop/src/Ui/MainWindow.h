#pragma once

#include "ImageCaption.h"
#include <QHash>
#include <QJsonObject>
#include <QMainWindow>
#include <QPointer>
#include <QSet>

#include <functional>
#include <optional>

#include "AuthStates.h"
#include "BrowserSignIn.h"
#include "Coro.h"
#include "DesktopCore.h"
#include "PlaybackController.h"
#include "Settings.h"
#include "SourceManager.h"

class QTreeView;
class QLineEdit;
class QAbstractItemView;
class QListView;
class QModelIndex;
class QProgressBar;
class QCloseEvent;
class QSplitter;
class QMenu;
class QCheckBox;

namespace Timing {
class Debounce;
}

namespace History {
class PlaybackHistory;
}

namespace Library {
class TrackStates;
}

namespace Covers {
class CoverArtCache;
}

namespace ViewModel {
class ConnectionStatus;
class LogoSound;
class RemoteControl;
class SidebarModel;
}

namespace ViewModel {
class TrackFilterModel;
class TrackListModel;
}

namespace Ui {

class AboutDialog;
class PictureOverlay;

class NavItemDelegate;
using ViewModel::TrackListModel;
class TrackRowDelegate;
class SmoothScroller;
class NowPlayingBar;
class SourcePanel;
class ToastNotifier;
class HeroPanel;
class EmptyStatePlaceholder;
class IntroductionOverlay;
class CurrentTrackButton;
class QueueListView;
class PlaylistSheet;
class PlaylistBar;

// Sidebar + track list + persistent now-playing bar + per-source auth status
// panel + the app menu (Settings/About/Quit) — in the platform's menu bar
// where it has one (see the plan's UI/UX design), else the hamburger button.
class MainWindow : public QMainWindow {
    Q_OBJECT

public:
    // `core`: everything the window shows and acts on — it outlives the
    // window (see App::Core).
    explicit MainWindow(App::DesktopCore& core, QWidget* parent = nullptr);
    ~MainWindow() override;

    // Called by the tray's and the menu's Quit action — bypasses
    // close-to-tray.
    void quitForReal();

    // --- window visibility (tray, notification clicks, MPRIS Raise)
    // Whether the window can actually be seen: shown, and neither
    // minimized nor otherwise taken off screen by the compositor (a
    // minimized window on Wayland only shows as not exposed).
    bool isOnScreen() const;
    // Out of the tray, back from minimized (keeping it maximized if it
    // was) and in front of other windows. `activationToken` — the
    // compositor's permission to take focus on Wayland, when the caller
    // got one (a notification click).
    void bringToFront(const QString& activationToken = QString());
    // The tray's Show/Hide: hides the window only when it's on screen;
    // a minimized one is brought back instead.
    void toggleShown();

    // The About dialog is up: it tells the outcome of a check itself.
    bool aboutShown() const { return !about_.isNull(); }
    void closeAbout();

signals:
    void aboutToReallyQuit();
    // Asked for in the About dialog or macOS's menu: a check, and the update
    // already known (Ui::UpdateFlow answers both).
    void checkForUpdatesRequested();
    void updateRequested();

protected:
    void closeEvent(QCloseEvent* event) override;
    void showEvent(QShowEvent* event) override;
    void resizeEvent(QResizeEvent* event) override;
    void changeEvent(QEvent* event) override;
    void paintEvent(QPaintEvent* event) override;
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    // Status indicators beside the menu button.
    QWidget* makePowerSaverButton();
    QWidget* makeConnectionButton(ViewModel::ConnectionStatus& status);
    // Hooks the toolbar, the hero panel and the playing-row highlight up
    // to nowPlaying_, and shows its current state right away.
    void bindNowPlaying();

    // ViewModel::Sources rebuilt a source's rows: the sidebar selection
    // and the source's page follow.
    void onSourceChanged(const QString& sourceId);
    void onSidebarActivated(const QModelIndex& index);
    void onSidebarDoubleClicked(const QModelIndex& index);
    // The middle click's: the row's cover or photo, if it has one.
    void showSidebarImage(const QModelIndex& index, const QPoint& globalPos);
    QPersistentModelIndex sidebarPressed_;
    // Right-click on sidebarView_. A source header offers "Force Refresh
    // Playlists" (ViewModel::Sources::refresh()); a Wave/Liked/Playlist row
    // offers "Play" (same as double-click — see onSidebarDoubleClicked).
    // Any other row (PlaylistsHeader/History) gets no menu.
    void onSidebarContextMenuRequested(const QPoint& pos);
    // Right-click on the hero: the active playlist's Play and Save.
    void onHeroContextMenuRequested(const QPoint& pos);
    // Whether a whole playlist can be saved: downloads on, its source
    // downloads, and it's not a radio station.
    bool canDownloadPlaylist(const QString& sourceId, const Playlist& playlist) const;
    // Puts a playlist in the source's sidebar favorites or takes it out.
    void toggleFavorite(const QString& sourceId, const QString& playlistId);
    // The main track list mirrors the active playlist: the playback queue
    // once anything was queued, or its tracks before that — see
    // refreshMainList(). A double-click plays that row.
    void onTrackDoubleClicked(const QModelIndex& index);
    void onTrackContextMenuRequested(const QPoint& pos);
    // What a menu does with the queue for the track: none of those empty
    // is offered.
    struct MenuQueueActions {
        std::function<void()> playNext;
        std::function<void()> addToEnd;
        std::function<void()> remove;
    };
    // Those of a row of the main list, which is an entry of the queue: it
    // moves rather than being added again.
    MenuQueueActions queueRowActions(const QModelIndex& index);
    // Shared track context menu for the main list and the sheet: Play
    // (`play`, which differs between the two)/Play Next/Add to the end/Remove
    // from queue (the main list's, `queue`; else the track is added);
    // Like/Dislike/Start Radio/Save to Downloads only when the source
    // declares the matching capability; Open Track Page only when the track
    // has a webUrl.
    void showTrackMenu(const QString& sourceId, const Track& track, const QPoint& globalPos, std::function<void()> play,
        std::optional<MenuQueueActions> queue = std::nullopt);
    // What the hero shows of a track, the playing or the saved one; none for
    // a playlist.
    std::optional<Playback::QueueEntry> heroTrack() const;
    // To the artist's page; with several, a menu to pick from at
    // `globalPos`.
    void openArtistOf(const QString& sourceId, const QList<Artist>& artists, const QPoint& globalPos);
    void attachHoverCard(QAbstractItemView* view);
    // A menu entry to each one's page.
    void addArtistActions(QMenu* menu, const QString& sourceId, const QList<Artist>& artists);
    // --- deleting from the disk (docs/protocol.md §7.11), through
    // App::TrackDeletion; each asks first.
    void confirmDeleteTracks(const QString& sourceId, const QList<Track>& tracks);
    void confirmDeletePlaylist(const QString& sourceId, const Playlist& playlist);
    // --- editing playlists (docs/protocol.md §7.6), through
    // App::PlaylistEditing
    // Fills `menu` with the user's editable playlists on the track's
    // source, each a checkbox — checked when the track is in it; toggling
    // adds/removes it. Shows "Loading…" until membership arrives; with
    // `reopenAt`, re-pops the menu there once filled (it grew, and has to
    // stay on screen). Used by the toolbar button and the context menu.
    Rpc::Task<void> fillPlaylistsMenuAsync(
        QPointer<QMenu> menu, QString sourceId, Track track, QPointer<QWidget> reopenAt = { });
    // A playlist's check box toggled: `box` is disabled while the request
    // runs and unchecked back on failure.
    Rpc::Task<void> setTrackInPlaylistAsync(
        QString sourceId, Track track, Playlist playlist, bool add, QPointer<QCheckBox> box);
    // The toolbar button's menu for the playing track.
    void showPlaylistsMenu(QWidget* button);

    void showAboutDialog(App::DesktopCore& core);
    QPointer<AboutDialog> about_;
    // `openAt`: a Settings::Page::id() to open the dialog on.
    void showSettingsDialog(const QString& openAt = { });

    // --- active playlist: ViewModel::ActivePlaylist; the sheet's open
    // playlist is one of these too.
    using ActiveContext = ViewModel::PlaylistContext;
    // Hooks the main list, the hero's playlist mode and the busy states up
    // to activePlaylist_, and shows what it has right away.
    void bindActivePlaylist();
    // What goes around the main list's rows: whether there's a list at all,
    // and the saved place in it.
    void refreshMainList();
    void restoreSavedTrackPosition();
    // Hero shows the playing track (trackChanged) or, with nothing
    // playing, the active playlist's promo card.
    void refreshHero();
    // Sidebar selection follows what is on screen: the sheet's page while
    // it's open, the active playlist otherwise.
    void syncSidebarSelection();
    // The sidebar's row of what's on screen; invalid if it has none.
    QModelIndex sidebarTarget() const;
    // An album's or an artist's menu: open, play, in or out of the favorites.
    // `fromSidebar`: opening takes the place of what's open, not over it.
    void showAlbumMenu(
        const QString& sourceId, const Playlist& album, const QPoint& globalPos, bool fromSidebar = false);
    void showArtistMenu(
        const QString& sourceId, const SavedArtist& artist, const QPoint& globalPos, bool fromSidebar = false);
    // A playlist of a source's page.
    void showPlaylistMenu(const QString& sourceId, const Playlist& playlist, const QPoint& globalPos);
    // `viewImage` (empty: no such item) looks at the item's picture.
    void addItemMenu(const QPoint& globalPos, std::function<void()> open, std::function<void()> play, bool canSave,
        bool saved, std::function<void(bool)> setSaved, std::function<void()> viewImage = { });
    // The captions of what a picture shown large is of.
    // And the album (a track's, or the album itself) a click on its line opens.
    struct ImageSubject {
        Covers::ImageCaption caption;
        std::optional<Playlist> album;
    };
    ImageSubject trackSubject(const QString& sourceId, const Track& track) const;
    ImageSubject albumSubject(const QString& sourceId, const Playlist& album) const;
    ImageSubject artistSubject(const QString& sourceId, const SavedArtist& artist) const;
    // What the hero shows; none if it's no picture.
    std::optional<ImageSubject> heroSubject() const;
    // The picture grown out of `from` (in the window) over the window, with its
    // caption. A click on a line of that closes it and goes there.
    // `followPlaying`: the picture is the playing track's, and changes with it.
    void showImageViewer(const ImageSubject& subject, const QRect& from, bool followPlaying = false);
    // As showImageViewer(), for an artist known only by id (a link): asks its
    // source for the photo first. Nothing if it has none.
    Rpc::Task<void> showArtistImage(QString sourceId, QString artistId, QRect from);
    quint64 artistImageRequest_ = 0;
    // What `overlay` shows: the caption and, as far as it's at hand, the picture.
    void setViewerSubject(PictureOverlay* overlay, const ImageSubject& subject, const QRect& origin);
    // `globalPos`: where a menu was asked; the picture grows from there.
    QRect imageViewerOrigin(const QPoint& globalPos) const;
    QRect heroCoverRect() const;
    // A track the album page is to show once its rows are in, scrolled to and selected.
    void applyReveal(ViewModel::BrowseEntry* entry, PlaylistSheet* sheet);
    std::optional<std::pair<QString, QString>> pendingReveal_;
    // Expands the rows just inserted (and their children), except the ones
    // the user collapsed — see ViewModel::Sources::isCollapsed().
    void restoreExpansion(const QModelIndex& parent, int first, int last);

    // --- the sheet: ViewModel::Browse (what's open) and
    // ViewModel::SourcePage (signing in from a source's page)
    // Hooks the sheet up to them, and shows what's open right away.
    void bindBrowse();
    // A sheet for a page just opened, over the one under it, and back off it:
    // each page has its own, so the one under is as it was left.
    using BrowseEntry = ViewModel::BrowseEntry;
    void pushSheet(BrowseEntry* entry);
    void popSheet(BrowseEntry* entry);
    // Once browse_ has made up its mind: pages popped go back where they came
    // from — or, if another has taken their place, just go once it's there.
    void settleSheets();
    PlaylistSheet* makeSheet(BrowseEntry* entry);
    void openSearch(QString query = {});
    void bindSearch(PlaylistSheet* sheet);
    void showPage(BrowseEntry* entry, PlaylistSheet* sheet);
    // The open playlist's rows and their count.
    void showBrowseRows(BrowseEntry* entry, PlaylistSheet* sheet);
    // Fills the open artist's page, and the header of it or of a playlist,
    // as more of them becomes known.
    void showArtist(BrowseEntry* entry, PlaylistSheet* sheet);
    void showBrowseHeader(BrowseEntry* entry, PlaylistSheet* sheet);
    // Whether the page's artist or album is saved: its sheet's star.
    void showStar(BrowseEntry* entry, PlaylistSheet* sheet);
    void toggleSaved(BrowseEntry* entry);
    static void copyText(const QString& text);
    static QString playlistSubtitle(const Playlist& playlist, int count);

    // Per-source sign-in state, shared with the Settings dialog's source
    // pages — see Rpc::AuthStates. Feeds both the sidebar's warning icon
    // (always) and sourcePanel_'s auth section (when it's showing that
    // source), via updateSourceAuthIndicator() on its changed(). Owned by
    // App::Core, like the other services below.
    Rpc::AuthStates* authStates_ = nullptr;

    // If sourcePanel_ is showing exactly this source, refreshes its auth
    // section, so a prompt/status update arriving while the page is open
    // shows live instead of needing a re-click.
    void updateSourceAuthIndicator(const QString& sourceId);
    // The sheet's page for a source (every source gets one, not just ones
    // with an auth problem — see SourcePanel's class doc).
    void showSourcePage(const QString& sourceId, PlaylistSheet* sheet);
    // The source with a page open, on top or under others; empty if none.
    QString shownSource() const;
    // Its page's playlists, and the artists and albums saved there.
    void showSourceLists();
    // Shared by showSourcePage() and updateSourceAuthIndicator()'s
    // live-refresh path: paints just sourcePanel_'s auth section (prompt /
    // error+Retry / hidden) from the given state — never touches the
    // hero/capabilities, which setSource() already established once and
    // don't change afterward.
    // The menu in the header of a source's page.
    void showSourceMenu(QWidget* button);
    // `opened`: the user has just come to the page.
    void refreshAuthSection(const QString& sourceId, const Rpc::AuthStates::State& state, bool opened = false);

    Rpc::SourceManager& sourceManager_;
    App::Analytics& analytics_;
    Playback::PlaybackController& playback_;
    ViewModel::AudioPulse& audioPulse_;
    ViewModel::LogoSound& logoSound_;
    Config::Settings& settings_;
    I18n::Translator& translator_;
    App::SourceSession& sourceSession_;
    // What to tell the user goes here; posted() shows it as a toast on
    // toastNotifier_ (redirected while the Settings dialog is up).
    ViewModel::Messages& messages_;
    SignIn::BrowserSignIn& browserSignIn_;
    // The signed-out sources whose ways to sign in have been asked for.
    QSet<QString> askedForSignIn_;
    // What's playing — the toolbar, the hero panel and the playing-row
    // highlight follow it (bindNowPlaying()).
    ViewModel::NowPlaying& nowPlaying_;
    // Saving tracks and playlists (the toolbar's button, its panel, menus).
    ViewModel::Downloads& downloads_;
    ViewModel::Preload& preload_;
    // The caches' settings (the Settings dialog's Caching page).
    ViewModel::Caching& caching_;
    // The keyboard shortcuts' settings (the Settings dialog's page).
    Hotkeys::Registry& hotkeys_;
    // The web remote's settings (the Settings dialog's page).
    ViewModel::RemoteControl& remoteControl_;
    App::PlaylistEditing& playlistEditing_;
    // The sources and their playlists; owns sidebarModel_.
    ViewModel::Sources& sources_;
    // What the main area has active.
    ViewModel::ActivePlaylist& activePlaylist_;
    // What's open in the sheet, and signing in from a source's page.
    ViewModel::Browse& browse_;
    ViewModel::Search& search_;
    ViewModel::TrackActions& trackActions_;
    App::TrackDeletion& trackDeletion_;
    Library::SavedItems& savedItems_;
    ViewModel::SourcePage& sourcePage_;

    void repositionTrackListBusyIndicator();
    // Shows/hides trackListPane_ and, together with it, collapses/restores
    // contentSplitter_'s sizes so heroPanel_ claims the freed width — a
    // radioStation (My Wave) selection hides the list entirely, and without
    // this heroPanel_ would just stay pinned at its persisted width instead
    // of using the freed-up space (see HeroPanel::setFillMode() — it stays
    // true regardless, this is purely about the splitter's own sizes now).
    void setTrackListVisible(bool visible);
    // Recomputes and repaints NavItemDelegate's hover state for the sidebar
    // — called from real mouse-move/leave on sidebarView_'s viewport (via
    // eventFilter()) and from its scrollbar's valueChanged, since Qt's own
    // per-row hover tracking doesn't survive a scroll (see NavItemDelegate's
    // class doc). A no-op if `index` is already the current hovered one.
    void updateSidebarHover(const QModelIndex& index);

    ViewModel::SidebarModel* sidebarModel_ = nullptr;
    QTreeView* sidebarView_ = nullptr;
    NavItemDelegate* sidebarDelegate_ = nullptr;
    HeroPanel* heroPanel_ = nullptr;
    // The core's ViewModel::ActiveTracks: the queue, or the active
    // playlist's tracks until there is one.
    TrackListModel* trackListModel_ = nullptr;
    QueueListView* trackListView_ = nullptr;
    CurrentTrackButton* currentTrackButton_ = nullptr;
    // The main list's scroll, kept while its model is reset.
    int trackListScroll_ = 0;
    SmoothScroller* trackListScroller_ = nullptr;
    // Glides the playing row to the middle of the main list when it's out
    // of view.
    void glideTrackListTo(const QModelIndex& index);
    // The active playlist's rows that match what's typed in trackListFilterEdit_.
    // trackListView_ shows these, so a view row isn't a playlist row:
    // trackListRow() / trackListIndex() map between them.
    ViewModel::TrackFilterModel* trackListFilter_ = nullptr;
    PlaylistBar* playlistBar_ = nullptr;
    QLineEdit* trackListFilterEdit_ = nullptr; // playlistBar_'s
    // The playlist the filter was typed for: another one empties it.
    ActiveContext trackListFilterContext_;
    int trackListRow(const QModelIndex& viewIndex) const;
    QModelIndex trackListIndex(int playlistRow) const;
    QSplitter* contentSplitter_ = nullptr;
    // Where a splitter drag has left each split, until the drag settles:
    // writing the setting on every move rewrites and fsyncs the config
    // file once per frame, which stalls the drag whenever the disk is busy.
    std::optional<double> pendingSidebarFraction_;
    std::optional<double> pendingHeroPanelFraction_;
    Timing::Debounce* splitSave_ = nullptr;
    void saveSplitFractions();
    // Thin wrapper around just trackListView_ — its own immediate parent,
    // needed so trackListBusyIndicator_'s x()/y()-based positioning (same
    // parent as trackListView_) and the resize event filter both keep
    // working when contentSplitter_ resizes this pane independently of
    // trackListContainer as a whole (see the .cpp).
    QWidget* trackListPane_ = nullptr;
    QProgressBar* trackListBusyIndicator_ = nullptr;
    Covers::CoverArtCache* coverArtCache_ = nullptr;
    TrackRowDelegate* trackRowDelegate_ = nullptr;
    NowPlayingBar* nowPlayingBar_ = nullptr;
    // Of the sheet of a source's page; null while there's none.
    QPointer<SourcePanel> sourcePanel_;
    // Shown instead of contentSplitter_ while there's no active playlist
    // at all (first run) — see refreshMainList().
    EmptyStatePlaceholder* emptyStatePlaceholder_ = nullptr;
    QWidget* trackListContainer_ = nullptr;
    // browse_'s pages', the one on top last.
    QList<QPair<BrowseEntry*, PlaylistSheet*>> sheets_;
    // Of pages gone from browse_, the topmost first, until settleSheets().
    QList<PlaylistSheet*> leavingSheets_;
    // A page was opened since the first of leavingSheets_ was left.
    bool sheetsReplaced_ = false;
    ToastNotifier* toastNotifier_ = nullptr;
    // The introduction's slides, over the whole window.
    IntroductionOverlay* introductionOverlay_ = nullptr;
    History::PlaybackHistory* playbackHistory_ = nullptr;
    // Like/dislike/last-played per track, shared by every view — see
    // Library::TrackStates.
    Library::TrackStates* trackStates_ = nullptr;
    // Into the tray, remembering where the window was for bringToFront().
    void hideToTray();

    bool reallyQuitting_ = false;
    // aboutToReallyQuit() has been emitted for this window's quit: a close
    // arriving while that quit is still under way (Qt's own Quit-event
    // handling closes every window on the way out) must not start it over
    // again.
    bool reallyQuitAnnounced_ = false;
    bool restoreTrackPositionPending_ = true;
    // saveGeometry() taken by hideToTray(); empty while the window is shown.
    QByteArray trayHiddenGeometry_;
    // The size to unmaximize to, tracked here because Qt's own
    // normalGeometry() goes wrong on Wayland: maximizing from the title bar
    // delivers the new size before the new state, so Qt records the
    // maximized size as the normal one. While the window stays mapped the
    // compositor remembers the real size, but a window shown again from the
    // tray (or at startup) is new to it and unmaximizes to Qt's value.
    // previousNormalSize_ is the size before the latest normal-state
    // resize — what normalSize_ goes back to when that resize turns out to
    // have been the maximize.
    QSize normalSize_;
    QSize previousNormalSize_;
    bool applyingNormalSize_ = false;
    // Gives a hidden maximized/fullscreen window normalSize_ to unmaximize
    // to, before it's shown.
    void applyNormalSize();
};

} // namespace Ui
