#include "MainWindow.h"

#include <memory>

#include <QAction>
#include <QCheckBox>
#include <QCloseEvent>
#include <QCursor>
#include <QDesktopServices>
#include <QDir>
#include <QEvent>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QLineEdit>
#include <QListView>
#include <QLoggingCategory>
#include <QAbstractProxyModel>
#include <QMenu>
#include <QMenuBar>
#include <QPointer>
#include <QClipboard>
#include <QGuiApplication>
#include <QMouseEvent>
#include <QPaintEvent>
#include <QPainter>
#include <QProgressBar>
#include <QPushButton>
#include <QResizeEvent>
#include <QScrollBar>
#include <QShortcut>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTimer>
#include <QToolBar>
#include <QToolButton>
#include <QTreeView>
#include <QUrl>
#include <QVBoxLayout>
#include <QWidgetAction>
#include <QWindow>

#include <algorithm>
#include <functional>
#include <optional>

#include "AboutDialog.h"
#include "ActiveTracks.h"
#include "CircularLoader.h"
#include "ConnectionStatus.h"
#include "CoverArtCache.h"
#include "CurrentTrackButton.h"
#include "PictureOverlay.h"
#include "QueueListView.h"
#include "Radius.h"
#include "Debounce.h"
#include "DownloadPaths.h"
#include "DownloadsPanel.h"
#include "SpeakersPanel.h"
#include "EmptyStatePlaceholder.h"
#include "HeroPanel.h"
#include "Icons.h"
#include "InfoDialog.h"
#include "IntroductionOverlay.h"
#include "KeyActivation.h"
#include "MenuCheckRow.h"
#include "Metrics.h"
#include "NavItemDelegate.h"
#include "NowPlayingBar.h"
#include "OverlayScrollBar.h"
#include "PlaybackHistory.h"
#include "PlaybackSampler.h"
#include "PlaylistBar.h"
#include "PlaylistSheet.h"
#include "SearchPanel.h"
#include "PowerSaver.h"
#include "RpcMethods.h"
#include "ScrollEdgeFade.h"
#include "SettingsDialog.h"
#include "SidebarModel.h"
#include "SidebarTreeView.h"
#include "SmoothScroller.h"
#include "SourcePanel.h"
#include "Spacing.h"
#include "Style.h"
#include "TabOrder.h"
#include "ToastNotifier.h"
#include "Tokens.h"
#include "TrackFetch.h"
#include "TrackFilterField.h"
#include "TrackFilterModel.h"
#include "TrackHoverCard.h"
#include "AlbumAbout.h"
#include "ArtistPanel.h"
#include "TrackListModel.h"
#include "TrackRowDelegate.h"
#include "TrackStates.h"
#include "Typography.h"
#include "WindowGlass.h"

namespace Ui {

using ViewModel::playlistSizeText;
using ViewModel::trackCountText;
using ViewModel::TrackListModel;

namespace {
// Warning-level, so it always shows regardless of --debug/CLOUDMUS_QT_DEBUG
// (see Logging.cpp's messageHandler) — every RPC/async failure this window
// surfaces to the user via a toast also gets logged here, so a report like
// "I clicked X and nothing happened" has something to look at in the
// console even if the toast was missed.
Q_LOGGING_CATEGORY(lcMainWindow, "cloudmus.ui.mainwindow")

// The narrowest the splitter panes go — below these the sidebar's rows,
// the hero panel and the track rows start to overlap and clip.
constexpr int kSidebarMinWidth = 134;
constexpr int kHeroMinWidth = 260;
constexpr int kTrackListMinWidth = 214;

// The splitters keep QSplitter's default of scaling both panes with the
// window, so the split is saved as the first pane's share. setSizes() takes
// sizes that don't add up to the splitter's width (or come before it's laid
// out) as a ratio, so any total works to restore it.
QList<int> splitSizes(double fraction)
{
    constexpr int kTotal = 10000;
    const int first = qRound(fraction * kTotal);
    return { first, kTotal - first };
}

double firstPaneFraction(const QSplitter* splitter)
{
    const QList<int> sizes = splitter->sizes();
    const int total = sizes.value(0) + sizes.value(1);
    return total > 0 ? double(sizes.value(0)) / total : 0.5;
}

// A station as a HeroPanel promotes it (the sheet's radio page, and the
// main screen before it starts): one without a description of its own
// (YouTube's "My Supermix") says what it is, instead of a bare title.
Playlist radioPromo(Playlist station)
{
    if (station.description.value_or(QString()).isEmpty())
        station.description = MainWindow::tr("A continuous radio station");
    return station;
}
} // namespace

MainWindow::MainWindow(App::DesktopCore& core, QWidget* parent)
    : QMainWindow(parent)
    , authStates_(&core.authStates())
    , sourceManager_(core.sourceManager())
    , analytics_(core.analytics())
    , playback_(core.playback())
    , audioPulse_(core.audioPulse())
    , logoSound_(core.logoSound())
    , settings_(core.settings())
    , translator_(core.translator())
    , sourceSession_(core.sourceSession())
    , messages_(core.messages())
    , browserSignIn_(core.browserSignIn())
    , nowPlaying_(core.nowPlaying())
    , downloads_(core.downloads())
    , preload_(core.preload())
    , caching_(core.caching())
    , hotkeys_(core.hotkeys())
    , remoteControl_(core.remoteControl())
    , playlistEditing_(core.playlistEditing())
    , sources_(core.sources())
    , activePlaylist_(core.activePlaylist())
    , browse_(core.browse())
    , search_(core.search())
    , trackActions_(core.trackActions())
    , trackDeletion_(core.trackDeletion())
    , savedItems_(core.savedItems())
    , sourcePage_(core.sourcePage())
    , coverArtCache_(&core.coverArtCache())
    , playbackHistory_(&core.playbackHistory())
    , trackStates_(&core.trackStates())
{
    setWindowTitle(QStringLiteral("CloudMus"));
    // Before the native window exists — it's created with an alpha channel
    // or not at all (switching glass takes a new window, see
    // Ui::WindowHost). paintEvent() paints the glass tint; showEvent() asks
    // for the blur behind it.
    setAttribute(Qt::WA_TranslucentBackground, Theme::glassEnabled());
    resize(960, 640);
    restoreGeometry(settings_.windowGeometry());
    normalSize_ = settings_.windowNormalSize();
    applyNormalSize();
    // QMainWindow's default behavior: right-clicking a toolbar/dock area
    // pops up a menu of toggle-visibility checkboxes for every toolbar
    // (createPopupMenu()). With only one toolbar here (the transport bar —
    // play/pause, like/dislike, downloads, the hamburger menu itself) and
    // nothing that could bring it back — the menu bar, where there is one,
    // carries the app actions, not the toolbar's visibility — an
    // accidental click there would hide the only way to control playback
    // at all. Disabling it entirely is Qt's own documented fix
    // (QMainWindow::setContextMenuPolicy docs).
    setContextMenuPolicy(Qt::NoContextMenu);

    // --- now-playing controls, merged into the bottom toolbar alongside
    // the hamburger menu. No cover art here — HeroPanel (below) shows
    // whatever's playing instead, so it isn't duplicated. ---
    nowPlayingBar_ = new NowPlayingBar(this);
    nowPlayingBar_->setHotkeys(hotkeys_);
    nowPlayingBar_->setPreload(preload_);

    auto* toolbar = new QToolBar(this);
    toolbar->setObjectName(QStringLiteral("transportToolBar")); // see StyleSheet.cpp's toolBarBlock()
    toolbar->setMovable(false);
    toolbar->setFloatable(false);
    toolbar->setAllowedAreas(Qt::BottomToolBarArea);
    toolbar->addWidget(nowPlayingBar_);
    // --- the app actions: Settings, an update, About, Quit. One set, placed
    // wherever this desktop takes it — the native menu bar when the
    // platform claims one (macOS always; a Linux desktop with a global
    // menu), else the hamburger menu button in NowPlayingBar's transport
    // row. ---
    auto* settingsAction = new QAction(tr("Settings"), this);
    // Cmd+, on macOS, where the role hoists the item into the standard
    // application menu (the platform moves it there — that's what
    // menuRole is for).
    settingsAction->setMenuRole(QAction::PreferencesRole);
    connect(settingsAction, &QAction::triggered, this, [this]() { showSettingsDialog(); });
#ifdef Q_OS_MACOS
    // Where macOS's users look for it. Elsewhere it's in the About dialog, with
    // What's New and the introduction.
    auto* updatesAction = new QAction(tr("Check for updates"), this);
    updatesAction->setMenuRole(QAction::ApplicationSpecificRole);
    connect(updatesAction, &QAction::triggered, this, &MainWindow::checkForUpdatesRequested);
#else
    // There while an update is known.
    auto* updatesAction = new QAction(this);
    connect(updatesAction, &QAction::triggered, this, &MainWindow::updateRequested);
    const auto showUpdate = [updatesAction, &updates = core.updateScreen()]() {
        updatesAction->setText(tr("Update to %1").arg(updates.version()));
        updatesAction->setVisible(updates.available());
    };
    connect(&core.updateScreen(), &ViewModel::UpdateScreen::availableChanged, updatesAction, showUpdate);
    showUpdate();
#endif
    updatesAction->setObjectName(QStringLiteral("updatesAction"));
    auto* aboutAction = new QAction(tr("About CloudMus"), this);
    aboutAction->setMenuRole(QAction::AboutRole);
    connect(aboutAction, &QAction::triggered, this, [this, &core]() { showAboutDialog(core); });
    // The application menu's Quit item is titled with the app's name
    // (Apple HIG); the hamburger and Linux menus stop at "Quit".
#ifdef Q_OS_MACOS
    auto* quitAction = new QAction(tr("Quit CloudMus"), this);
    // Shown as ⌘Q in the menu; the key itself is held to quit
    // (Integration::QuitKeyMac). Not elsewhere: Ctrl+Q was never bound
    // there, and a hotkey of the user's may use it.
    quitAction->setShortcut(QKeySequence::Quit);
#else
    auto* quitAction = new QAction(tr("Quit"), this);
#endif
    quitAction->setMenuRole(QAction::QuitRole);
    connect(quitAction, &QAction::triggered, this, &MainWindow::quitForReal);
    Theme::followTheme(this, [=]() {
        const auto glyph
            = [](const char* name) { return Theme::icon(QString::fromLatin1(name), Theme::IconColor::Ink, 16); };
        settingsAction->setIcon(glyph("tune"));
        updatesAction->setIcon(glyph("upgrade"));
        aboutAction->setIcon(glyph("cloudmus"));
        quitAction->setIcon(glyph("logout"));
    });

    // Built detached on purpose: QMenuBar decides in its constructor —
    // before it's attached to anything — whether the platform takes it
    // over, so isNativeMenuBar() is settled right here. When it is, the
    // bar is kept; when it isn't (Windows, a Linux desktop without a
    // global menu), it's dropped at once and the hamburger menu serves
    // instead — a non-native bar would only duplicate that.
    auto* nativeBar = new QMenuBar(nullptr);
    QToolButton* menuButton = nullptr; // the hamburger, when there's no native menu bar
    if (nativeBar->isNativeMenuBar()) {
#ifdef Q_OS_MACOS
        // The role actions above end up in the standard application menu,
        // leaving this menu's own item the HIG's File-menu close. It
        // closes exactly as the window's close button does (see
        // closeEvent()): into the tray, or out of the app.
        auto* appMenu = nativeBar->addMenu(tr("File"));
        appMenu->addAction(settingsAction);
        appMenu->addAction(updatesAction);
        appMenu->addAction(aboutAction);
        appMenu->addSeparator();
        appMenu->addAction(quitAction);
        appMenu->addSeparator();
        auto* closeAction = appMenu->addAction(tr("Close Window"));
        closeAction->setShortcut(QKeySequence::Close);
        connect(closeAction, &QAction::triggered, this, [this]() { close(); });
#else
        // No application menu to hoist into here (the global menu shows
        // the bar's own menus): the app actions get one of their own,
        // named for the app the way macOS names its application menu.
        auto* appMenu = nativeBar->addMenu(QStringLiteral("CloudMus"));
        appMenu->addAction(settingsAction);
        appMenu->addAction(updatesAction);
        appMenu->addAction(aboutAction);
        appMenu->addSeparator();
        appMenu->addAction(quitAction);
#endif
        setMenuBar(nativeBar);
    } else {
        delete nativeBar;

        // Into NowPlayingBar's own transport-button row (top row, right
        // end), not a separate toolbar item — see setTrailingWidget()'s
        // comment for why the menu itself is still built here rather than
        // in that class.
        menuButton = new QToolButton(nowPlayingBar_);
        // Theme::Metrics::iconButtonSize/iconGlyphSize to match
        // NowPlayingBar's IconHoverButton transport controls beside it —
        // same Icon Button treatment (surface-200 circle at rest,
        // surface-300/400 hover/pressed) via Theme::StyleSheet's
        // QPushButton[variant="icon"] rule, which also matches
        // QToolButton, so it doesn't stand out as a native square button
        // next to the round transport row.
        Theme::followTheme(menuButton, [menuButton]() {
            menuButton->setIcon(
                Theme::icon(QStringLiteral("menu"), Theme::IconColor::InkSecondary, Theme::Metrics::iconGlyphSize));
        });
        menuButton->setProperty("variant", "icon");
        menuButton->setFixedSize(Theme::Metrics::iconButtonSize, Theme::Metrics::iconButtonSize);
        menuButton->setIconSize(QSize(Theme::Metrics::iconGlyphSize, Theme::Metrics::iconGlyphSize));
        menuButton->setPopupMode(QToolButton::InstantPopup);
        auto* menu = new QMenu(menuButton);
        menu->addAction(settingsAction);
        menu->addAction(updatesAction);
        menu->addAction(aboutAction);
        menu->addSeparator();
        menu->addAction(quitAction);
        menuButton->setMenu(menu);
    }
    nowPlayingBar_->setTrailingWidget(makePowerSaverButton());
    nowPlayingBar_->setTrailingWidget(makeConnectionButton(core.connectionStatus()));
    if (menuButton)
        nowPlayingBar_->setTrailingWidget(menuButton);
    addToolBar(Qt::BottomToolBarArea, toolbar);

    // --- sidebar + track list ---
    // Owned by ViewModel::Sources, which keeps it filled.
    sidebarModel_ = &sources_.model();
    sidebarView_ = new SidebarTreeView(this);
    sidebarView_->setObjectName(QStringLiteral("sidebarView")); // see StyleSheet.cpp's sidebarTreeBlock()
    sidebarView_->setModel(sidebarModel_);
    sidebarDelegate_ = new NavItemDelegate(sidebarView_);
    sidebarView_->setItemDelegate(sidebarDelegate_);
    sidebarView_->setHeaderHidden(true);
    // Items are QStandardItems, editable by default — without this, the
    // double-click wired below to start playback also opens a rename
    // editor on the row.
    sidebarView_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    // Indent step per nesting level (source -> section -> playlist), per
    // the design system's NavItem spec. Theme::CloudMusStyle paints the
    // branch chevrons and animates the rows opening and closing.
    sidebarView_->setIndentation(Theme::Spacing::space5);
    sidebarView_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    SmoothScroller::attach(sidebarView_);
    // Before OverlayScrollBar::attach — see ScrollEdgeFade's class doc.
    ScrollEdgeFade::attach(sidebarView_, [] { return Theme::chromeGlass(); });
    OverlayScrollBar::attach(sidebarView_);
    // Real mouse-move events over the viewport drive NavItemDelegate's hover
    // via eventFilter() below — needs mouse tracking on to get them without
    // a button held. Qt's own per-row State_MouseOver isn't used at all
    // (see NavItemDelegate's class doc) specifically because it doesn't
    // survive a scroll: dragging the scrollbar slides row content under a
    // stationary cursor without producing a move event, so the scrollbar's
    // valueChanged below recomputes hover the same way, straight from
    // indexAt() against the cursor's current position — not by trying to
    // synthesize whatever event Qt would otherwise have delivered.
    sidebarView_->viewport()->setMouseTracking(true);
    sidebarView_->viewport()->installEventFilter(this);
    connect(sidebarView_->verticalScrollBar(), &QScrollBar::valueChanged, sidebarView_, [this]() {
        const QPoint viewportPos = sidebarView_->viewport()->mapFromGlobal(QCursor::pos());
        const bool inside = sidebarView_->viewport()->rect().contains(viewportPos);
        updateSidebarHover(inside ? sidebarView_->indexAt(viewportPos) : QModelIndex());
    });
    // Rows are expanded as they come in — setSource() rebuilds a source's
    // rows on every refresh — except the ones the user collapsed, which
    // stay collapsed across refreshes and restarts (ViewModel::Sources
    // keeps which).
    connect(sidebarModel_, &QStandardItemModel::rowsInserted, this, &MainWindow::restoreExpansion);
    // Rows already there (a window created while the app runs) too.
    if (sidebarModel_->rowCount() > 0)
        restoreExpansion(QModelIndex(), 0, sidebarModel_->rowCount() - 1);
    // Sources keeps the rows not as they start (SidebarModel::
    // expandedByDefault()): the groups the user closed, the folders opened.
    const auto remember = [this](const QModelIndex& index, bool expanded) {
        const QString key = ViewModel::SidebarModel::nodeKey(index);
        sources_.setCollapsed(key, expanded != ViewModel::SidebarModel::expandedByDefault(key));
    };
    connect(sidebarView_, &QTreeView::expanded, this, [remember](const QModelIndex& index) { remember(index, true); });
    connect(
        sidebarView_, &QTreeView::collapsed, this, [remember](const QModelIndex& index) { remember(index, false); });
    connect(sidebarView_, &QTreeView::clicked, this, &MainWindow::onSidebarActivated);
    connect(sidebarView_, &QTreeView::doubleClicked, this, &MainWindow::onSidebarDoubleClicked);
    // A playlist has two actions: Enter opens its page, Space plays it. A
    // source header has only one (open), so both keys do that.
    activateCurrentOnKey(sidebarView_, [this](const QModelIndex& index, Qt::Key key) {
        const auto kind
            = static_cast<ViewModel::SidebarModel::Kind>(index.data(ViewModel::SidebarModel::KindRole).toInt());
        if (key == Qt::Key_Space && kind != ViewModel::SidebarModel::Kind::SourceHeader)
            onSidebarDoubleClicked(index);
        else
            onSidebarActivated(index);
    });
    sidebarView_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(sidebarView_, &QTreeView::customContextMenuRequested, this, &MainWindow::onSidebarContextMenuRequested);

    heroPanel_ = new HeroPanel(coverArtCache_, this);
    // Always the tall full-height splitter pane below, regardless of
    // whether trackListPane_ is currently visible — unlike the old
    // PlaylistHeader, this is never toggled again after construction (see
    // setTrackListVisible()).
    heroPanel_->setFillMode(true);
    heroPanel_->setRemoteControl(&remoteControl_);
    heroPanel_->setPulse(&audioPulse_);
    heroPanel_->snow().setAllowed(settings_.holidayMood());
    heroPanel_->snow().setPlaying(nowPlaying_.playing());
    connect(&nowPlaying_, &ViewModel::NowPlaying::playingChanged, &heroPanel_->snow(), &Holiday::Snow::setPlaying);
    connect(heroPanel_, &HeroPanel::playClicked, &activePlaylist_, &ViewModel::ActivePlaylist::play);
    heroPanel_->setContextMenuPolicy(Qt::CustomContextMenu);
    connect(heroPanel_, &HeroPanel::customContextMenuRequested, this, &MainWindow::onHeroContextMenuRequested);

    trackListModel_ = &core.activeTracks();
    trackListFilter_ = new ViewModel::TrackFilterModel(this);
    trackListFilter_->setSourceModel(trackListModel_);
    trackRowDelegate_ = new TrackRowDelegate(coverArtCache_, this);
    trackRowDelegate_->setQueueList(true);
    connect(
        coverArtCache_, &Covers::CoverArtCache::pixmapReady, this, [this]() { trackListView_->viewport()->update(); });
    trackListView_ = new QueueListView(activePlaylist_, trackRowDelegate_, this);
    trackListView_->setObjectName(QStringLiteral("trackListView")); // see StyleSheet.cpp's trackListBlock()
    trackListView_->setModel(trackListFilter_);
    // Needed for State_MouseOver to be set at all — see the delegate's
    // hover-only play button drawn over the cover thumbnail.
    trackListView_->setMouseTracking(true);
    trackListView_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    trackListScroller_ = SmoothScroller::attach(trackListView_);
    trackListView_->enableWheelSwipe(); // after the scroller: see WheelSwipe
    ScrollEdgeFade::attach(trackListView_, [] {
        const Theme::Palette& pal = Theme::palette();
        if (!Theme::glassEnabled())
            return pal.surface0;
        // What's actually behind the rows: the list's own light layer over
        // the window's chrome glass (see the stylesheet's trackListBlock()).
        QColor layer = pal.surface0;
        layer.setAlphaF(Theme::kContentGlassLayer);
        return Theme::over(layer, Theme::chromeGlass());
    });
    OverlayScrollBar::attach(trackListView_);
    currentTrackButton_ = new CurrentTrackButton(trackListView_, trackListScroller_);
    connect(trackListView_, &QueueListView::draggingChanged, currentTrackButton_, &CurrentTrackButton::setSuppressed);
    // Another list in the old one's place (shuffle toggled, another
    // playlist): the scroll stays where it was.
    connect(trackListFilter_, &QAbstractItemModel::modelAboutToBeReset, this,
        [this]() { trackListScroll_ = trackListView_->verticalScrollBar()->value(); });
    connect(trackListFilter_, &QAbstractItemModel::modelReset, this,
        [this]() { trackListView_->verticalScrollBar()->setValue(trackListScroll_); });
    connect(trackListView_, &QListView::doubleClicked, this, &MainWindow::onTrackDoubleClicked);
    activateCurrentOnKey(trackListView_, [this](const QModelIndex& index, Qt::Key) { onTrackDoubleClicked(index); });
    connect(trackRowDelegate_, &TrackRowDelegate::playRequested, this, &MainWindow::onTrackDoubleClicked);
    trackListView_->setContextMenuPolicy(Qt::CustomContextMenu);
    // Several at once with Ctrl or Shift, to delete them together.
    trackListView_->setSelectionMode(QAbstractItemView::ExtendedSelection);
    connect(trackListView_, &QListView::customContextMenuRequested, this, &MainWindow::onTrackContextMenuRequested);

    auto* trackListContainer = new QWidget(this);
    trackListContainer_ = trackListContainer;
    auto* trackListContainerLayout = new QVBoxLayout(trackListContainer);
    trackListContainerLayout->setContentsMargins(0, 0, 0, 0);
    trackListContainerLayout->setSpacing(0);

    // trackListPane_ is trackListView_'s own immediate parent (rather than
    // adding trackListView_ straight into contentSplitter_) purely so
    // trackListBusyIndicator_ below keeps a same-parent x()/y() to position
    // itself against.
    trackListPane_ = new QWidget(this);
    auto* trackListPaneLayout = new QVBoxLayout(trackListPane_);
    trackListPaneLayout->setContentsMargins(0, 0, 0, 0);
    trackListPaneLayout->setSpacing(0);

    // The playlist's name, and behind the search button the same filter as
    // the sheet's, over its rows.
    playlistBar_ = new PlaylistBar(trackListPane_);
    trackListFilterEdit_ = playlistBar_->filterEdit();
    connect(playlistBar_, &PlaylistBar::focusReleased, this, [this]() { trackListView_->setFocus(); });
    trackListFilterEdit_->setObjectName(QStringLiteral("trackListFilter"));
    trackListFilterEdit_->setProperty("variant", "filter"); // see StyleSheet.cpp's inputsBlock()
    trackListFilterEdit_->setPlaceholderText(tr("Filter by title, artist or album"));
    trackListFilterEdit_->setFont(Theme::font(Theme::TextStyle::Body));
    configureTrackFilterField(trackListFilterEdit_, [this](const QString& text) {
        // The words go on to the search; the list is whole again.
        playlistBar_->closeFilter();
        openSearch(text);
    });
    connect(trackListFilterEdit_, &QLineEdit::textChanged, trackListFilter_, &ViewModel::TrackFilterModel::setNeedle);
    // Filtered rows' neighbors aren't the queue's.
    connect(trackListFilterEdit_, &QLineEdit::textChanged, this,
        [this](const QString& text) { trackListView_->setMovingEnabled(text.isEmpty()); });
    // What was found starts at the top, not wherever the whole list was scrolled.
    connect(trackListFilterEdit_, &QLineEdit::textChanged, trackListView_, &QAbstractItemView::scrollToTop);
    // Escape empties the filter; an empty one it closes, going back to the list.
    auto* filterEscape = new QShortcut(QKeySequence(Qt::Key_Escape), trackListFilterEdit_);
    filterEscape->setContext(Qt::WidgetShortcut);
    connect(filterEscape, &QShortcut::activated, this, [this]() {
        if (trackListFilterEdit_->text().isEmpty())
            playlistBar_->closeFilter();
        else
            trackListFilterEdit_->clear();
    });
    // Down from the filter into what it found.
    auto* filterDown = new QShortcut(QKeySequence(Qt::Key_Down), trackListFilterEdit_);
    filterDown->setContext(Qt::WidgetShortcut);
    connect(filterDown, &QShortcut::activated, this, [this]() {
        trackListView_->setFocus();
        if (!trackListView_->currentIndex().isValid() && trackListFilter_->rowCount() > 0)
            trackListView_->setCurrentIndex(trackListFilter_->index(0, 0));
    });
    trackListPaneLayout->addWidget(playlistBar_);
    trackListPaneLayout->addWidget(trackListView_, 1);

    contentSplitter_ = new QSplitter(Qt::Horizontal, trackListContainer);
    contentSplitter_->setProperty("themed", true); // 1px line handle — see Theme::CloudMusStyle
    contentSplitter_->addWidget(heroPanel_);
    contentSplitter_->addWidget(trackListPane_);
    // Neither pane can be dragged shut or squeezed so far that the track
    // rows' and the hero's layouts break (setTrackListVisible() hides the
    // list outright instead).
    contentSplitter_->setChildrenCollapsible(false);
    heroPanel_->setMinimumWidth(kHeroMinWidth);
    trackListPane_->setMinimumWidth(kTrackListMinWidth);
    contentSplitter_->setSizes(splitSizes(settings_.heroPanelFraction()));
    splitSave_ = new Timing::Debounce(500, [this]() { saveSplitFractions(); }, this);
    connect(contentSplitter_, &QSplitter::splitterMoved, this, [this]() {
        pendingHeroPanelFraction_ = firstPaneFraction(contentSplitter_);
        splitSave_->trigger();
    });
    trackListContainerLayout->addWidget(contentSplitter_, 1);

    // Shown instead of contentSplitter_ until there's an active playlist
    // (restored or first played) — see refreshMainList().
    emptyStatePlaceholder_ = new EmptyStatePlaceholder(trackListContainer);
    trackListContainerLayout->addWidget(emptyStatePlaceholder_, 1);
    contentSplitter_->hide();

    attachHoverCard(trackListView_);
    heroPanel_->setLinkCheck([this](HeroPanel::Link link, const Artist& artist) {
        const std::optional<Playback::QueueEntry> entry = heroTrack();
        if (!entry)
            return false;
        if (link == HeroPanel::Link::Album)
            return trackActions_.album(entry->sourceId, entry->track).has_value();
        return !artist.id.isEmpty() && !trackActions_.artists(entry->sourceId, entry->track).isEmpty();
    });
    connect(heroPanel_, &HeroPanel::coverClicked, this, [this]() {
        if (const std::optional<ImageSubject> subject = heroSubject())
            showImageViewer(*subject, heroCoverRect(), /*followPlaying=*/true);
    });
    connect(heroPanel_, &HeroPanel::linkImageRequested, this,
        [this](HeroPanel::Link link, const Artist& artist, const QRect& rect) {
            const std::optional<Playback::QueueEntry> entry = heroTrack();
            if (!entry)
                return;
            const QRect from = rect.translated(heroPanel_->mapTo(this, QPoint()));
            if (link == HeroPanel::Link::Artist) {
                showArtistImage(entry->sourceId, artist.id, from).detach();
                return;
            }
            std::optional<Playlist> album = trackActions_.album(entry->sourceId, entry->track);
            if (!album)
                return;
            // The track's cover is the album's, where the source gives none of its own.
            if (album->coverUrl.value_or(QString()).isEmpty())
                album->coverUrl = entry->track.coverUrl;
            showImageViewer(albumSubject(entry->sourceId, *album), from);
        });
    connect(heroPanel_, &HeroPanel::linkClicked, this, [this](HeroPanel::Link link, const Artist& artist) {
        const std::optional<Playback::QueueEntry> entry = heroTrack();
        if (!entry)
            return;
        if (link == HeroPanel::Link::Artist)
            browse_.openArtist(entry->sourceId, artist.id, artist.name);
        else if (const std::optional<Playlist> album = trackActions_.album(entry->sourceId, entry->track))
            browse_.openAlbum(entry->sourceId, *album);
    });
    trackListContainer->installEventFilter(this);
    connect(&browserSignIn_, &SignIn::BrowserSignIn::openChanged, this, &MainWindow::updateSourceAuthIndicator);
    connect(&browserSignIn_, &SignIn::BrowserSignIn::availableChanged, this, [this]() {
        if (const QString sourceId = shownSource(); !sourceId.isEmpty())
            updateSourceAuthIndicator(sourceId);
    });

    // Not part of trackListPaneLayout: a layout-managed progress bar would
    // shrink the list by its own height whenever it's shown/hidden,
    // shoving the whole view down. It's a free-floating child positioned
    // absolutely over trackListView_'s top edge instead — see
    // eventFilter()/repositionTrackListBusyIndicator(). Parented (and
    // event-filtered) on trackListPane_, not trackListContainer: dragging
    // contentSplitter_'s handle resizes trackListPane_ directly without
    // necessarily resizing trackListContainer, so watching the outer
    // container would silently stop tracking this indicator's position
    // during a splitter drag.
    trackListBusyIndicator_ = new QProgressBar(trackListPane_);
    trackListBusyIndicator_->setProperty("themed", true); // see StyleSheet.cpp's progressBarBlock()
    trackListBusyIndicator_->setRange(0, 0);
    trackListBusyIndicator_->setMaximumHeight(4);
    trackListBusyIndicator_->setTextVisible(false);
    trackListBusyIndicator_->hide();
    trackListPane_->installEventFilter(this);

    auto* splitter = new QSplitter(this);
    splitter->setProperty("themed", true);
    splitter->addWidget(sidebarView_);
    splitter->addWidget(trackListContainer);
    // Same for the sidebar: never dragged shut, never narrower than its
    // rows' icon + title + status icon need.
    splitter->setChildrenCollapsible(false);
    sidebarView_->setMinimumWidth(kSidebarMinWidth);
    splitter->setSizes(splitSizes(settings_.sidebarFraction()));
    connect(splitter, &QSplitter::splitterMoved, this, [this, splitter]() {
        pendingSidebarFraction_ = firstPaneFraction(splitter);
        splitSave_->trigger();
    });

    toastNotifier_ = new ToastNotifier(this);
    // Whatever the core has to tell the user shows as a toast — on
    // whichever notifier is current (the Settings dialog's while it's up).
    connect(&messages_, &ViewModel::Messages::posted, this,
        [this](ViewModel::Messages::Kind kind, const QString& text, const QString& details) {
            switch (kind) {
                case ViewModel::Messages::Kind::Info:
                    toastNotifier_->showInfo(text, details);
                    break;
                case ViewModel::Messages::Kind::Success:
                    toastNotifier_->showSuccess(text, details);
                    break;
                case ViewModel::Messages::Kind::Error:
                    toastNotifier_->showError(text, details);
                    break;
            }
        });

    auto* central = new QWidget(this);
    auto* centralLayout = new QVBoxLayout(central);
    centralLayout->setContentsMargins(0, 0, 0, 0);
    centralLayout->setSpacing(0);
    centralLayout->addWidget(splitter, 1);
    setCentralWidget(central);

    // ViewModel::Sources follows the sources and what they list; the window
    // keeps its own views of them in step.
    connect(&sources_, &ViewModel::Sources::sourceChanged, this, &MainWindow::onSourceChanged);
    connect(&sources_, &ViewModel::Sources::playlistsLoaded, this, &MainWindow::syncSidebarSelection);
    connect(&sources_, &ViewModel::Sources::sourceRemoved, this, &MainWindow::syncSidebarSelection);
    connect(authStates_, &Rpc::AuthStates::changed, this, &MainWindow::updateSourceAuthIndicator);

    // Ctrl+F: to the active playlist's filter (the sheet, while open, has
    // its own field focused already).
    auto* findShortcut = new QShortcut(QKeySequence::Find, this);
    connect(findShortcut, &QShortcut::activated, this, [this]() {
        if (introductionOverlay_->isPresented() || !sheets_.isEmpty() || !trackListPane_->isVisible())
            return;
        playlistBar_->openFilter();
    });

    auto* searchShortcut = new QShortcut(QKeySequence(Qt::CTRL | Qt::Key_K), this);
    connect(searchShortcut, &QShortcut::activated, this, [this]() {
        if (!introductionOverlay_->isPresented())
            openSearch();
    });

    // Sidebar, hero, list, sheet, then the transport bar at the bottom — the
    // bar is created first, which would put it first in the chain. The bar's
    // own widgets (menu button included) follow its layout.
    QWidget* last = sidebarView_;
    if (auto* heroPlay = heroPanel_->findChild<QPushButton*>()) {
        setTabOrder(last, heroPlay);
        last = heroPlay;
    }
    setTabOrder(last, playlistBar_->searchButton());
    setTabOrder(playlistBar_->searchButton(), trackListFilterEdit_);
    setTabOrder(trackListFilterEdit_, trackListView_);
    chainTabOrderAfter(trackListView_, nowPlayingBar_);

    bindNowPlaying();
    bindActivePlaylist();
    bindBrowse();

    introductionOverlay_ = new IntroductionOverlay(core.introduction(), this);
    // On to the sources: the sidebar, with nothing of an open page over the rest.
    connect(introductionOverlay_, &IntroductionOverlay::started, &browse_, &ViewModel::Browse::close);
    connect(introductionOverlay_, &IntroductionOverlay::dismissed, sidebarView_, qOverload<>(&QWidget::setFocus));
}

QWidget* MainWindow::makePowerSaverButton()
{
    auto* button = new QToolButton(nowPlayingBar_);
    button->setObjectName(QStringLiteral("powerSaverButton"));
    button->setProperty("variant", "icon");
    // Square like the connection and transport buttons beside it.
    button->setFixedSize(Theme::Metrics::iconButtonSize, Theme::Metrics::iconButtonSize);
    button->setIconSize(QSize(Theme::Metrics::iconGlyphSize, Theme::Metrics::iconGlyphSize));
    auto& saver = Power::PowerSaver::instance();
    const auto refresh = [button, &saver]() {
        button->setVisible(saver.active());
        button->setIcon(Theme::icon(
            QStringLiteral("battery_saver"), Theme::IconColor::InkSecondary, Theme::Metrics::iconGlyphSize));
        const QString heading = tr("Battery saver is on");
        const QString detail = tr("Long animations run at %1 FPS.").arg(saver.fps())
            + (saver.mode() == Power::PowerSaver::Mode::Auto ? tr(" Your system is saving power.")
                                                             : tr(" Turned on in Settings."));
        const QString color = Theme::palette().inkSecondary.name();
        button->setToolTip(QStringLiteral("<b>%1</b><br><span style=\"color:%2\">%3</span>"
                                          "<hr><i><span style=\"color:%2\">%4</span></i>")
                .arg(heading.toHtmlEscaped(), color, detail.toHtmlEscaped(),
                    tr("Click to open its settings").toHtmlEscaped()));
        button->setAccessibleName(heading);
    };
    Theme::followTheme(button, refresh);
    connect(&saver, &Power::PowerSaver::changed, button, refresh);
    connect(button, &QToolButton::clicked, this, [this]() { showSettingsDialog(QStringLiteral("battery")); });
    refresh();
    return button;
}

QWidget* MainWindow::makeConnectionButton(ViewModel::ConnectionStatus& status)
{
    // Only while not all is online: no network, or a service that can't be
    // reached. A click checks every service now; the tooltip says which and
    // since when, and what waits to be sent.
    auto* button = new QToolButton(nowPlayingBar_);
    button->setObjectName(QStringLiteral("connectionButton"));
    button->setProperty("variant", "icon");
    // Square like the transport buttons beside it (see the menu button).
    button->setFixedSize(Theme::Metrics::iconButtonSize, Theme::Metrics::iconButtonSize);
    button->setIconSize(QSize(Theme::Metrics::iconGlyphSize, Theme::Metrics::iconGlyphSize));
    auto* loader = new CircularLoader(button);
    loader->attachTo(button);
    const auto refresh = [button, loader, &status]() {
        button->setVisible(status.visible());
        // At rest like the transport buttons beside it: a state, not an alarm.
        button->setIcon(Theme::icon(
            QStringLiteral("cloud_off"), Theme::IconColor::InkSecondary, Theme::Metrics::iconGlyphSize));
        loader->setActive(status.checking());
        // A heading, a line per service (and for what waits to be sent), and
        // the click's hint apart under a rule, quieter.
        const Theme::Palette& pal = Theme::palette();
        QString html = QStringLiteral("<b>%1</b>").arg(status.text().toHtmlEscaped());
        for (const QString& line : status.details().split(QLatin1Char('\n'), Qt::SkipEmptyParts))
            html += QStringLiteral("<br><span style=\"color:%1\">%2</span>")
                        .arg(pal.inkSecondary.name(), line.toHtmlEscaped());
        if (status.state() != ViewModel::ConnectionStatus::NoNetwork)
            html += QStringLiteral("<hr><i><span style=\"color:%1\">%2</span></i>")
                        .arg(pal.inkSecondary.name(), tr("Click to check now").toHtmlEscaped());
        button->setToolTip(html);
        button->setAccessibleName(status.text());
    };
    Theme::followTheme(button, refresh);
    connect(&status, &ViewModel::ConnectionStatus::changed, button, refresh);
    connect(&status, &ViewModel::ConnectionStatus::checkingChanged, button, refresh);
    connect(button, &QToolButton::clicked, &status, &ViewModel::ConnectionStatus::checkNow);
    refresh();
    return button;
}

void MainWindow::bindNowPlaying()
{
    // What the user does with the toolbar goes to the view model...
    using ViewModel::NowPlaying;
    connect(nowPlayingBar_, &NowPlayingBar::playPauseClicked, &nowPlaying_, &NowPlaying::togglePause);
    connect(nowPlayingBar_, &NowPlayingBar::nextClicked, &nowPlaying_, &NowPlaying::next);
    connect(nowPlayingBar_, &NowPlayingBar::previousClicked, &nowPlaying_, &NowPlaying::previous);
    connect(nowPlayingBar_, &NowPlayingBar::stopClicked, &nowPlaying_, &NowPlaying::stop);
    connect(nowPlayingBar_, &NowPlayingBar::seekRequested, &nowPlaying_, &NowPlaying::seek);
    connect(nowPlayingBar_, &NowPlayingBar::volumeChanged, &nowPlaying_, &NowPlaying::setVolume);
    connect(nowPlayingBar_, &NowPlayingBar::quietToggled, &nowPlaying_, &NowPlaying::setQuiet);
    connect(nowPlayingBar_, &NowPlayingBar::shuffleClicked, &nowPlaying_, &NowPlaying::setShuffle);
    connect(nowPlayingBar_, &NowPlayingBar::restartRadioClicked, &activePlaylist_,
        &ViewModel::ActivePlaylist::restartRadio);
    connect(nowPlayingBar_, &NowPlayingBar::repeatClicked, &nowPlaying_, &NowPlaying::setRepeatMode);
    connect(nowPlayingBar_, &NowPlayingBar::likeClicked, &nowPlaying_, &NowPlaying::setLiked);
    connect(nowPlayingBar_, &NowPlayingBar::dislikeClicked, &nowPlaying_, &NowPlaying::setDisliked);
    // Downloads under way: the button opens their panel; otherwise it
    // saves the playing track.
    connect(nowPlayingBar_, &NowPlayingBar::downloadClicked, this, [this](QWidget* button) {
        if (downloads_.isActive())
            (new DownloadsPanel(downloads_, nowPlaying_, this))->popup(button);
        else
            nowPlaying_.download();
    });
    const auto showDownloads = [this]() {
        nowPlayingBar_->setDownloadsVisible(downloads_.isEnabled());
        nowPlayingBar_->setDownloadActivity(downloads_.isActive(), downloads_.progress());
    };
    connect(&downloads_, &ViewModel::Downloads::changed, this, showDownloads);
    // Downloads switched on or off: the open playlist's Save button follows.
    connect(&downloads_, &ViewModel::Downloads::changed, this, [this]() {
        for (const auto& [entry, sheet] : std::as_const(sheets_)) {
            const ActiveContext& context = entry->context();
            if (entry->page() == ViewModel::Browse::Page::Playlist)
                sheet->setDownloadAvailable(
                    !context.isHistory && canDownloadPlaylist(context.sourceId, context.playlist));
        }
    });
    showDownloads();
    connect(nowPlayingBar_, &NowPlayingBar::playlistsClicked, this, &MainWindow::showPlaylistsMenu);
    connect(nowPlayingBar_, &NowPlayingBar::speakersClicked, this,
        [this](QWidget* button) {
            auto* panel = new SpeakersPanel(remoteControl_, this);
            // Queued: the dialog runs its own loop, and the panel is still closing.
            connect(
                panel, &SpeakersPanel::settingsRequested, this,
                [this]() { showSettingsDialog(QStringLiteral("remote")); }, Qt::QueuedConnection);
            panel->popup(button);
        });
    const auto showSpeakers = [this]() {
        nowPlayingBar_->setSpeakersState(remoteControl_.enabled() && remoteControl_.speakersAllowed(),
            remoteControl_.speakers().size() > 1,
            remoteControl_.speakerTrouble());
        nowPlayingBar_->setMicrophoneUse(remoteControl_.microphoneUse(), remoteControl_.microphoneUseText());
    };
    connect(&remoteControl_, &ViewModel::RemoteControl::enabledChanged, this, showSpeakers);
    connect(&remoteControl_, &ViewModel::RemoteControl::speakersAllowedChanged, this, showSpeakers);
    connect(&remoteControl_, &ViewModel::RemoteControl::speakersChanged, this, showSpeakers);
    connect(&remoteControl_, &ViewModel::RemoteControl::speakerTroubleChanged, this, showSpeakers);
    connect(&remoteControl_, &ViewModel::RemoteControl::microphoneUseChanged, this, showSpeakers);
    showSpeakers();

    // ...and what it says is shown: the toolbar, the hero panel (the
    // playing track; once playback stops, the active playlist again) and
    // the playing row in both track lists.
    // `started`: a track change, greeted on its row — not the state a new
    // window opens with.
    const auto showTrack = [this](bool started) {
        const bool hasTrack = nowPlaying_.hasTrack();
        nowPlayingBar_->setTrackAvailable(hasTrack);
        nowPlayingBar_->setTrackWebUrl(nowPlaying_.webUrl());
        // A saved track, not loaded yet, keeps the hero's Play button.
        if (playback_.hasCurrentTrack())
            heroPanel_->setNowPlaying(nowPlaying_.track());
        else
            refreshHero();
        const QString sourceId = nowPlaying_.sourceId();
        const QString trackId = hasTrack ? nowPlaying_.track().id : QString();
        trackRowDelegate_->setCurrentlyPlaying(sourceId, trackId, started);
        trackListView_->viewport()->update();
        for (const auto& [entry, sheet] : std::as_const(sheets_)) {
            sheet->trackDelegate()->setCurrentlyPlaying(sourceId, trackId, started);
            sheet->updateRows();
        }
    };
    const auto showFeedback = [this]() {
        const NowPlaying::Feedback feedback = nowPlaying_.feedback();
        // set…State() clears busy — busy goes on after it.
        nowPlayingBar_->setLikeState(feedback.likeSupported, feedback.liked);
        nowPlayingBar_->setLikeBusy(feedback.likeBusy);
        nowPlayingBar_->setDislikeState(feedback.dislikeSupported, feedback.disliked);
        nowPlayingBar_->setDislikeBusy(feedback.dislikeBusy);
        nowPlayingBar_->setDownloadState(feedback.downloadSupported);
        nowPlayingBar_->setPlaylistsState(feedback.playlistsSupported);
    };
    const auto showPlayModes = [this]() {
        nowPlayingBar_->setPlayModes(nowPlaying_.shuffle(), nowPlaying_.repeatMode(), nowPlaying_.isRadio());
    };
    connect(&nowPlaying_, &NowPlaying::trackChanged, this, [this, showTrack]() {
        showTrack(true);
        if (playback_.hasCurrentTrack()) {
            const QModelIndex index = trackListIndex(activePlaylist_.currentRow());
            // Not from under a row being dragged.
            if (index.isValid() && !trackListView_->isDragging())
                glideTrackListTo(index);
        }
    });
    connect(&nowPlaying_, &NowPlaying::feedbackChanged, this, showFeedback);
    connect(&nowPlaying_, &NowPlaying::playModesChanged, this, showPlayModes);
    connect(&nowPlaying_, &NowPlaying::playingChanged, nowPlayingBar_, &NowPlayingBar::setPlaying);
    // The playing row's bars move only while it plays.
    const auto showPlaying = [this](bool playing) {
        trackRowDelegate_->setPlaying(playing);
        trackListView_->viewport()->update();
        for (const auto& [entry, sheet] : std::as_const(sheets_)) {
            sheet->trackDelegate()->setPlaying(playing);
            sheet->updateRows();
        }
    };
    connect(&nowPlaying_, &NowPlaying::playingChanged, this, showPlaying);
    connect(&nowPlaying_, &NowPlaying::loadingChanged, nowPlayingBar_, &NowPlayingBar::setLoading);
    auto* positionPacer = new Power::PlaybackSampler(this);
    connect(positionPacer, &Power::PlaybackSampler::positionReady, nowPlayingBar_, &NowPlayingBar::setPlaybackProgress);
    connect(&nowPlaying_, &NowPlaying::positionChanged, positionPacer, &Power::PlaybackSampler::setPosition);
    connect(&nowPlaying_, &NowPlaying::playingChanged, positionPacer, &Power::PlaybackSampler::setPlaying);
    connect(&nowPlaying_, &NowPlaying::trackChanged, positionPacer,
        [this, positionPacer]() { positionPacer->resetTrack(nowPlaying_.durationMs()); });
    connect(&playback_, &Playback::PlaybackController::seeked, positionPacer, &Power::PlaybackSampler::seek);
    connect(&nowPlaying_, &NowPlaying::bufferedChanged, positionPacer, &Power::PlaybackSampler::setBuffered);
    connect(&nowPlaying_, &NowPlaying::volumeChanged, nowPlayingBar_, &NowPlayingBar::setVolume);
    connect(&nowPlaying_, &NowPlaying::quietChanged, nowPlayingBar_, &NowPlayingBar::setQuiet);
    connect(&nowPlaying_, &NowPlaying::queueAvailabilityChanged, nowPlayingBar_, &NowPlayingBar::setQueueAvailable);

    // Whatever state it's in already — a window created while something
    // plays shows it at once, not from the next change on.
    nowPlayingBar_->setVolume(nowPlaying_.volume());
    nowPlayingBar_->setQuiet(nowPlaying_.quiet());
    nowPlayingBar_->setPlaying(nowPlaying_.playing());
    showPlaying(nowPlaying_.playing());
    if (nowPlaying_.loading())
        nowPlayingBar_->setLoading(true);
    nowPlayingBar_->setQueueAvailable(nowPlaying_.queueAvailable());
    showTrack(false);
    if (nowPlaying_.hasTrack())
        positionPacer->setPosition(nowPlaying_.positionMs(), nowPlaying_.durationMs());
    positionPacer->setPlaying(nowPlaying_.playing());
    showFeedback();
    showPlayModes();
}

void MainWindow::bindActivePlaylist()
{
    using ViewModel::ActivePlaylist;
    connect(&activePlaylist_, &ActivePlaylist::contextChanged, this, [this]() {
        // Another playlist: what was typed was for the last one.
        if (!activePlaylist_.context().sameAs(trackListFilterContext_)) {
            trackListFilterContext_ = activePlaylist_.context();
            playlistBar_->closeFilter();
        }
        refreshHero();
        syncSidebarSelection();
    });
    const auto showTitle = [this]() { playlistBar_->setTitle(activePlaylist_.title(), activePlaylist_.count()); };
    connect(&activePlaylist_, &ActivePlaylist::titleChanged, this, showTitle);
    connect(&activePlaylist_, &ActivePlaylist::countChanged, this, showTitle);
    showTitle();
    connect(&activePlaylist_, &ActivePlaylist::entriesChanged, this, &MainWindow::refreshMainList);
    connect(&activePlaylist_, &ActivePlaylist::entriesChanged, this, &MainWindow::refreshHero);
    connect(&activePlaylist_, &ActivePlaylist::entriesChanged, this,
        [this]() { nowPlayingBar_->setPlaylistAvailable(!activePlaylist_.entries().isEmpty()); });
    connect(&activePlaylist_, &ActivePlaylist::loadingChanged, trackListBusyIndicator_, &QWidget::setVisible);
    connect(&activePlaylist_, &ActivePlaylist::loadingChanged, this, [this](bool loading) {
        if (loading && !playback_.hasQueue() && !settings_.lastActiveTrackId().isEmpty())
            restoreTrackPositionPending_ = true;
    });
    connect(&activePlaylist_, &ActivePlaylist::startingRadioChanged, heroPanel_, &HeroPanel::setPlayBusy);
    connect(&activePlaylist_, &ActivePlaylist::startingRadioChanged, nowPlayingBar_, &NowPlayingBar::setRadioStarting);
    // Playing something from the sheet (or the sidebar) brings the main
    // area back to front.

    // Whatever it has already — e.g. the playlist restored at startup.
    refreshMainList();
    nowPlayingBar_->setPlaylistAvailable(!activePlaylist_.entries().isEmpty());
    if (playback_.hasCurrentTrack()) {
        const QModelIndex index = trackListIndex(activePlaylist_.currentRow());
        if (index.isValid())
            trackListView_->scrollTo(index, QAbstractItemView::EnsureVisible);
    }
    refreshHero();
    trackListBusyIndicator_->setVisible(activePlaylist_.isLoading());
    heroPanel_->setPlayBusy(activePlaylist_.isStartingRadio());
    nowPlayingBar_->setRadioStarting(activePlaylist_.isStartingRadio());
    syncSidebarSelection();
}

void MainWindow::bindBrowse()
{
    using ViewModel::Browse;
    connect(&browse_, &Browse::pushed, this, &MainWindow::pushSheet);
    connect(&browse_, &Browse::popped, this, &MainWindow::popSheet);
    connect(&browse_, &Browse::pageChanged, this, &MainWindow::syncSidebarSelection);
    connect(&sourcePage_, &ViewModel::SourcePage::busyChanged, this, [this](const QString& sourceId, bool busy) {
        if (shownSource() == sourceId)
            sourcePanel_->setAuthActionBusy(busy);
    });
    connect(&savedItems_, &Library::SavedItems::changed, this, [this]() {
        for (const auto& [entry, sheet] : std::as_const(sheets_))
            showStar(entry, sheet);
        showSourceLists();
        syncSidebarSelection();
    });
    // Whatever is open already — e.g. History, restored at startup, or in a
    // window this one replaces.
    for (BrowseEntry* entry : browse_.entries())
        pushSheet(entry);
    syncSidebarSelection();
}

void MainWindow::pushSheet(BrowseEntry* entry)
{
    PlaylistSheet* under = sheets_.isEmpty() ? nullptr : sheets_.last().second;
    sheetsReplaced_ = !leavingSheets_.isEmpty();
    PlaylistSheet* sheet = makeSheet(entry);
    sheets_.append({ entry, sheet });
    showPage(entry, sheet);
    // The one under shows till this one has come, then gets out of the way.
    if (under != nullptr)
        connect(sheet, &PlaylistSheet::presentFinished, under, [this, sheet, under]() {
            if (!sheets_.isEmpty() && sheets_.last().second == sheet)
                under->setCovered(true);
        });
    // Where it is in the sidebar, for the next one to know which way to go.
    const QModelIndex row = sidebarTarget();
    sheet->setProperty("sidebarY", row.isValid() ? QVariant(sidebarView_->visualRect(row).top()) : QVariant());
    // Last: presenting snapshots the sheet, so it's filled first.
    if (sheetsReplaced_) {
        // Another of the sidebar's in this one's place: up or down, as it went.
        PlaylistSheet* left = leavingSheets_.first();
        const bool up = sheet->property("sidebarY").isValid() && left->property("sidebarY").isValid()
            && sheet->property("sidebarY").toInt() < left->property("sidebarY").toInt();
        sheet->presentInPlaceOf(left, up ? -1 : 1);
    } else {
        sheet->present();
    }
    QWidget* last = chainTabOrderAfter(trackListView_, sheet);
    chainTabOrderAfter(last, nowPlayingBar_);
    settleSheets();
}

void MainWindow::popSheet(BrowseEntry* entry)
{
    const auto it = std::find_if(
        sheets_.cbegin(), sheets_.cend(), [entry](const auto& open) { return open.first == entry; });
    if (it == sheets_.cend())
        return;
    if (leavingSheets_.isEmpty())
        sheetsReplaced_ = false;
    PlaylistSheet* sheet = it->second;
    const bool wasTop = sheet == sheets_.last().second;
    sheet->disconnect(this);
    sheets_.erase(it);
    if (!wasTop) {
        sheet->deleteLater(); // from under another
        return;
    }
    leavingSheets_.append(sheet);
    QMetaObject::invokeMethod(this, &MainWindow::settleSheets, Qt::QueuedConnection);
}

void MainWindow::settleSheets()
{
    const bool open = !sheets_.isEmpty();
    // The track list is under the sheet while it's open: out of the way of Tab.
    trackListView_->setFocusPolicy(open ? Qt::NoFocus : Qt::StrongFocus);
    trackListFilterEdit_->setFocusPolicy(open ? Qt::NoFocus : Qt::StrongFocus);
    playlistBar_->searchButton()->setFocusPolicy(open ? Qt::NoFocus : Qt::TabFocus);

    const QList<PlaylistSheet*> leaving = std::exchange(leavingSheets_, { });
    if (leaving.isEmpty())
        return;
    if (sheetsReplaced_) {
        // Under the one coming in their place, which then has all of it.
        for (PlaylistSheet* sheet : leaving) {
            sheet->setCovered(sheet != leaving.first());
            connect(sheets_.last().second, &PlaylistSheet::presentFinished, sheet, &QObject::deleteLater);
        }
        return;
    }
    if (open)
        sheets_.last().second->setCovered(false);
    for (PlaylistSheet* sheet : leaving.sliced(1))
        sheet->deleteLater();
    connect(leaving.first(), &PlaylistSheet::dismissed, leaving.first(), &QObject::deleteLater);
    leaving.first()->dismiss();
}

PlaylistSheet* MainWindow::makeSheet(BrowseEntry* entry)
{
    // Not in the layout: covers the whole container (hero + active list),
    // kept filling it by eventFilter()'s resize handling.
    auto* sheet = new PlaylistSheet(coverArtCache_, trackListContainer_);
    sheet->setGeometry(trackListContainer_->rect());
    sheet->trackModel()->setTrackStates(trackStates_);
    sheet->trackModel()->setPreload(&preload_);
    sheet->trackModel()->setCaching(&caching_);
    sheet->trackDelegate()->setCurrentlyPlaying(
        nowPlaying_.sourceId(), nowPlaying_.hasTrack() ? nowPlaying_.track().id : QString(), /*started=*/false);
    sheet->trackDelegate()->setPlaying(nowPlaying_.playing());
    attachHoverCard(sheet->trackView());
    if (entry->page() == ViewModel::Browse::Page::Search) {
        connect(sheet, &PlaylistSheet::closeRequested, entry, [this] { browse_.back(); });
        return sheet;
    }

    connect(sheet, &PlaylistSheet::searchEverywhereRequested, this, &MainWindow::openSearch);

    // What the page is told goes to its entry, as long as that's there.
    connect(sheet, &PlaylistSheet::trackActivated, entry, &BrowseEntry::playRow);
    connect(sheet, &PlaylistSheet::playAllClicked, entry, &BrowseEntry::playAll);
    connect(sheet, &PlaylistSheet::downloadAllClicked, entry,
        [this, entry]() { downloads_.downloadPlaylist(entry->context().sourceId, entry->context().playlist); });
    connect(sheet, &PlaylistSheet::closeRequested, entry, [this]() { browse_.back(); });
    connect(sheet, &PlaylistSheet::starClicked, entry, [this, entry]() { toggleSaved(entry); });
    connect(sheet, &PlaylistSheet::coverClicked, entry, [this, entry](const QRect& rect) {
        const ActiveContext& context = entry->context();
        if (entry->page() == ViewModel::Browse::Page::Artist) {
            const ArtistDetails& details = entry->artist().details();
            ImageSubject subject
                = artistSubject(entry->sourceId(), SavedArtist { details.id, details.name, details.coverUrl });
            subject.caption.largeUrl = details.largeCoverUrl.value_or(QString());
            showImageViewer(subject, rect);
        } else if (entry->page() == ViewModel::Browse::Page::Playlist && context.isValid() && !context.isRadio()
            && !context.isHistory) {
            showImageViewer(albumSubject(context.sourceId, context.playlist), rect);
        }
    });
    connect(sheet, &PlaylistSheet::subtitleLinkClicked, entry, [this, entry](const QPoint& globalPos) {
        const ActiveContext& context = entry->context();
        QList<Artist> artists;
        for (const PlaylistArtist& artist : trackActions_.artists(context.sourceId, context.playlist))
            artists.append(Artist { artist.id, artist.name });
        openArtistOf(context.sourceId, artists, globalPos);
    });
    connect(sheet, &PlaylistSheet::subtitleLinkImageRequested, entry, [this, entry](const QPoint& globalPos) {
        const ActiveContext& context = entry->context();
        const QList<PlaylistArtist> artists = trackActions_.artists(context.sourceId, context.playlist);
        const QRect from = imageViewerOrigin(globalPos);
        if (artists.size() == 1) {
            showArtistImage(context.sourceId, artists.first().id, from).detach();
            return;
        }
        if (artists.isEmpty())
            return;
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        for (const PlaylistArtist& artist : artists) {
            // An "&" in a name isn't a mnemonic.
            menu->addAction(QString(artist.name).replace(QLatin1Char('&'), QStringLiteral("&&")), this,
                [this, sourceId = context.sourceId, id = artist.id, from]() {
                    showArtistImage(sourceId, id, from).detach();
                });
        }
        Theme::popupMenu(menu, globalPos);
    });
    connect(sheet->artistPanel(), &ArtistPanel::albumImageRequested, entry,
        [this, entry](const Playlist& album, const QRect& from) {
            showImageViewer(albumSubject(entry->sourceId(), album), from);
        });
    connect(sheet->artistPanel(), &ArtistPanel::similarImageRequested, entry,
        [this, entry](const SavedArtist& artist, const QRect& from) {
            showImageViewer(artistSubject(entry->sourceId(), artist), from);
        });
    connect(sheet, &PlaylistSheet::trackContextMenuRequested, entry,
        [this, entry, sheet](int row, const QPoint& globalPos) {
            TrackListModel* model = sheet->trackModel();
            showTrackMenu(model->sourceIdAt(row), model->trackAt(row), globalPos,
                [entry = QPointer<BrowseEntry>(entry), row]() {
                    if (entry)
                        entry->playRow(row);
                });
        });
    connect(sheet->artistPanel(), &ArtistPanel::albumActivated, entry,
        [this, entry](const Playlist& album) { browse_.openAlbum(entry->sourceId(), album); });
    connect(sheet->artistPanel(), &ArtistPanel::similarActivated, entry,
        [this, entry](const QString& id, const QString& name) { browse_.openArtist(entry->sourceId(), id, name); });
    connect(sheet->artistPanel(), &ArtistPanel::albumMenuRequested, entry,
        [this, entry](const Playlist& album, const QPoint& globalPos) {
            showAlbumMenu(entry->sourceId(), album, globalPos);
        });
    connect(sheet->artistPanel(), &ArtistPanel::similarMenuRequested, entry,
        [this, entry](const SavedArtist& artist, const QPoint& globalPos) {
            showArtistMenu(entry->sourceId(), artist, globalPos);
        });
    connect(sheet->artistPanel(), &ArtistPanel::retryRequested, entry, [entry]() { entry->artist().retry(); });

    // ...and what it has to show comes from it.
    connect(entry, &BrowseEntry::rowsChanged, sheet, [this, entry, sheet]() { showBrowseRows(entry, sheet); });
    connect(entry, &BrowseEntry::headerChanged, sheet, [this, entry, sheet]() { showBrowseHeader(entry, sheet); });
    connect(entry, &BrowseEntry::artistChanged, sheet, [this, entry, sheet]() { showArtist(entry, sheet); });
    connect(entry, &BrowseEntry::loadingChanged, sheet, [this, entry, sheet](bool loading) {
        sheet->setBusy(loading || entry->artist().loading());
        showBrowseRows(entry, sheet); // the count in the header: the playlist's, then the list's
        showBrowseHeader(entry, sheet);
    });

    if (entry->page() == ViewModel::Browse::Page::Source) {
        SourcePanel* panel = sheet->sourcePanel();
        sourcePanel_ = panel;
        connect(panel, &SourcePanel::submitRequested, &sourcePage_, &ViewModel::SourcePage::submit);
        connect(panel, &SourcePanel::retryRequested, &sourcePage_, &ViewModel::SourcePage::signIn);
        connect(panel, &SourcePanel::browserRequested, &browserSignIn_, &SignIn::BrowserSignIn::start);
        // Over the source's page, as an album is, to come back to it.
        connect(panel, &SourcePanel::playlistActivated, &browse_, &ViewModel::Browse::openAlbum);
        connect(panel, &SourcePanel::favoriteToggled, this, &MainWindow::toggleFavorite);
        connect(panel, &SourcePanel::artistActivated, &browse_, &ViewModel::Browse::openArtist);
        connect(panel, &SourcePanel::albumActivated, &browse_, &ViewModel::Browse::openAlbum);
        connect(panel, &SourcePanel::artistImageRequested, this,
            [this](const QString& sourceId, const SavedArtist& artist, const QRect& from) {
                showImageViewer(artistSubject(sourceId, artist), from);
            });
        connect(panel, &SourcePanel::albumImageRequested, this,
            [this](const QString& sourceId, const Playlist& album, const QRect& from) {
                showImageViewer(albumSubject(sourceId, album), from);
            });
        connect(panel, &SourcePanel::playlistMenuRequested, this, &MainWindow::showPlaylistMenu);
        connect(panel, &SourcePanel::albumMenuRequested, this,
            [this](const QString& sourceId, const Playlist& album, const QPoint& globalPos) {
                showAlbumMenu(sourceId, album, globalPos);
            });
        connect(panel, &SourcePanel::artistMenuRequested, this,
            [this](const QString& sourceId, const SavedArtist& artist, const QPoint& globalPos) {
                showArtistMenu(sourceId, artist, globalPos);
            });
        connect(sheet, &PlaylistSheet::sourceMenuRequested, this, &MainWindow::showSourceMenu);
    }
    return sheet;
}

void MainWindow::openSearch(QString query)
{
    if (!query.isEmpty())
        search_.searchFor(query);
    browse_.openSearch(!query.isEmpty());
    settleSheets();
    if (!sheets_.isEmpty() && sheets_.last().first->page() == ViewModel::Browse::Page::Search) {
        auto* sheet = sheets_.last().second;
        if (!query.isEmpty())
            sheet->setSearchText(query);
        sheet->focusSearch(query.isEmpty());
    }
}

void MainWindow::bindSearch(PlaylistSheet* sheet)
{
    sheet->showSearch(search_.query());
    auto* panel = sheet->searchPanel();
    connect(sheet, &PlaylistSheet::searchEdited, &search_, &ViewModel::Search::setQuery);
    connect(sheet, &PlaylistSheet::searchSubmitted, &search_, &ViewModel::Search::submit);
    connect(sheet, &PlaylistSheet::searchRetryRequested, &search_, &ViewModel::Search::retry);
    connect(sheet, &PlaylistSheet::searchSourceToggled, &search_, &ViewModel::Search::setSourceEnabled);
    const auto play = [this](const QString& sourceId, const QString& trackId) {
        const auto& results = search_.tracks();
        const auto row = std::find_if(results.cbegin(), results.cend(), [&](const auto& result) {
            return result.sourceId == sourceId && result.track.id == trackId;
        });
        if (row != results.cend())
            search_.playTrack(int(row - results.cbegin()));
    };
    const auto* trackModel = sheet->trackModel();
    connect(sheet, &PlaylistSheet::trackActivated, sheet, [trackModel, play](int row) {
        play(trackModel->sourceIdAt(row), trackModel->trackAt(row).id);
    });
    connect(panel, &SearchPanel::artistActivated, &browse_, &ViewModel::Browse::openArtist);
    connect(panel, &SearchPanel::albumActivated, &browse_, &ViewModel::Browse::openAlbum);
    connect(panel, &SearchPanel::artistImageRequested, this,
        [this](const QString& sourceId, const SavedArtist& artist, const QRect& from) {
            showImageViewer(artistSubject(sourceId, artist), from);
        });
    connect(panel, &SearchPanel::albumImageRequested, this,
        [this](const QString& sourceId, const Playlist& album, const QRect& from) {
            showImageViewer(albumSubject(sourceId, album), from);
        });
    connect(panel, &SearchPanel::artistMenuRequested, sheet,
        [this](const QString& id, const SavedArtist& artist, const QPoint& pos) { showArtistMenu(id, artist, pos); });
    connect(panel, &SearchPanel::albumMenuRequested, sheet,
        [this](const QString& id, const Playlist& album, const QPoint& pos) { showAlbumMenu(id, album, pos); });
    connect(sheet, &PlaylistSheet::trackContextMenuRequested, sheet,
        [this, trackModel, play](int row, const QPoint& pos) {
            const QString sourceId = trackModel->sourceIdAt(row);
            const Track& track = trackModel->trackAt(row);
            showTrackMenu(sourceId, track, pos, [play, sourceId, trackId = track.id] { play(sourceId, trackId); });
        });

    const auto updateState = [this, sheet] {
        sheet->setSearchState(search_.state(), search_.searching(), search_.failures(), search_.error());
    };
    // Results for the same query again (a late source, a chip, a retry) keep
    // where the user has scrolled to; those for another one start from the top.
    auto shownQuery = std::make_shared<QString>();
    const auto updateResults = [this, sheet, panel, shownQuery] {
        QList<TrackListModel::MixedSourceEntry> rows;
        rows.reserve(search_.tracks().size());
        for (const auto& row : search_.tracks())
            rows.append({ row.sourceId, row.track, {} });
        sheet->trackModel()->updateMixedSourceTracks(rows);
        panel->setResults(search_.artists(), search_.albums());
        if (*shownQuery != search_.query()) {
            *shownQuery = search_.query();
            sheet->showSearchFromTop();
        }
        chainTabOrder(sheet);
    };
    const auto updateSources = [this, sheet] {
        sheet->setSearchSources(search_.sources(), search_.showSources());
        sheet->trackModel()->setShowSources(search_.showSources() ? &sources_ : nullptr);
        chainTabOrder(sheet);
    };
    connect(&search_, &ViewModel::Search::resultsChanged, sheet, updateResults);
    connect(&search_, &ViewModel::Search::sourcesChanged, sheet, updateSources);
    connect(&search_, &ViewModel::Search::stateChanged, sheet, updateState);
    updateResults();
    updateSources();
    updateState();
}

void MainWindow::showPage(BrowseEntry* entry, PlaylistSheet* sheet)
{
    const ActiveContext& context = entry->context();
    switch (entry->page()) {
        case ViewModel::Browse::Page::None:
            break;
        case ViewModel::Browse::Page::Search:
            bindSearch(sheet);
            break;
        case ViewModel::Browse::Page::Source:
            showSourcePage(entry->sourceId(), sheet);
            break;
        case ViewModel::Browse::Page::Artist:
            sheet->showArtist();
            showArtist(entry, sheet);
            showBrowseRows(entry, sheet);
            break;
        case ViewModel::Browse::Page::Playlist:
            if (context.isRadio()) {
                sheet->showRadio(radioPromo(context.playlist));
            } else if (context.isHistory) {
                sheet->showTracks(tr("History"), QString(), QString(), QStringLiteral("history"),
                    ViewModel::coverIconSymbol(QStringLiteral("history")), /*canPlayAll=*/true);
            } else {
                sheet->showTracks(QString(), QString(), QString(), QString(), QString(), /*canPlayAll=*/true);
                showBrowseHeader(entry, sheet);
            }
            sheet->setBusy(entry->isLoading());
            sheet->setDownloadAvailable(
                !context.isHistory && canDownloadPlaylist(context.sourceId, context.playlist));
            showBrowseRows(entry, sheet);
            break;
    }
    showStar(entry, sheet);
}

void MainWindow::showBrowseRows(BrowseEntry* entry, PlaylistSheet* sheet)
{
    const bool artist = entry->page() == ViewModel::Browse::Page::Artist;
    if (!(artist || entry->page() == ViewModel::Browse::Page::Playlist) || entry->context().isRadio())
        return;
    QList<TrackListModel::MixedSourceEntry> rows;
    rows.reserve(entry->rows().size());
    for (const ViewModel::Browse::Row& row : entry->rows())
        rows.append({ row.sourceId, row.track, row.playedAt });
    sheet->trackModel()->updateMixedSourceTracks(rows);
    applyReveal(entry, sheet);
    if (artist) {
        showBrowseHeader(entry, sheet); // with the first tracks the list comes
        return;
    }
    // Until the tracks are in, the count the playlist itself reports.
    const Playlist& playlist = entry->context().playlist;
    sheet->setSubtitle(playlistSubtitle(playlist, entry->isLoading() ? playlist.trackCount : int(rows.size())));
}

void MainWindow::showArtist(BrowseEntry* entry, PlaylistSheet* sheet)
{
    if (entry->page() != ViewModel::Browse::Page::Artist)
        return;
    const ViewModel::OpenArtist& artist = entry->artist();
    sheet->artistPanel()->setArtist(artist.details(), artist.loading(), artist.error());
    sheet->setBusy(artist.loading() || entry->isLoading());
    showBrowseHeader(entry, sheet);
}

void MainWindow::showBrowseHeader(BrowseEntry* entry, PlaylistSheet* sheet)
{
    const ActiveContext& context = entry->context();
    if (entry->page() == ViewModel::Browse::Page::Artist) {
        const ViewModel::OpenArtist& artist = entry->artist();
        const ArtistDetails& details = artist.details();
        sheet->setArtistHeader(details.name, artist.facts(), details.coverUrl.value_or(QString()),
            artist.loading() || entry->isLoading() || !entry->rows().isEmpty());
    } else if (entry->page() == ViewModel::Browse::Page::Playlist && context.isValid() && !context.isRadio()
        && !context.isHistory) {
        const Playlist& playlist = context.playlist;
        sheet->setTracksHeader(playlist.title,
            playlistSubtitle(playlist, entry->rows().isEmpty() ? playlist.trackCount : int(entry->rows().size())),
            playlist.coverUrl.value_or(QString()), playlist.title,
            ViewModel::coverIconSymbol(ViewModel::playlistCoverIcon(playlist)));
        // The artists, without the year after them.
        Playlist undated = playlist;
        undated.year.reset();
        sheet->setSubtitleLink(trackActions_.artists(context.sourceId, playlist).isEmpty()
                ? QString() : ViewModel::albumSubtitle(undated));
        sheet->setAlbumAbout(ViewModel::albumAbout(playlist));
    }
}

void MainWindow::showStar(BrowseEntry* entry, PlaylistSheet* sheet)
{
    using Kind = Library::SavedItems::Kind;
    if (entry->page() == ViewModel::Browse::Page::Artist) {
        const QString id = entry->artist().artistId();
        sheet->setStar(savedItems_.canSave(entry->sourceId(), Kind::Artist),
            savedItems_.isSaved(entry->sourceId(), Kind::Artist, id));
    } else if (entry->context().playlist.kind == QStringLiteral("album")) {
        sheet->setStar(savedItems_.canSave(entry->sourceId(), Kind::Album),
            savedItems_.isSaved(entry->sourceId(), Kind::Album, entry->context().playlist.id));
    }
}

void MainWindow::toggleSaved(BrowseEntry* entry)
{
    using Kind = Library::SavedItems::Kind;
    if (entry->page() == ViewModel::Browse::Page::Artist) {
        const ArtistDetails& artist = entry->artist().details();
        savedItems_.setSaved(entry->sourceId(), SavedArtist { artist.id, artist.name, artist.coverUrl },
            !savedItems_.isSaved(entry->sourceId(), Kind::Artist, artist.id));
    } else {
        const Playlist& album = entry->context().playlist;
        savedItems_.setSaved(entry->sourceId(), album,
            !savedItems_.isSaved(entry->sourceId(), Kind::Album, album.id));
    }
}

// The playlist's tracks, `count` of them, and how much its files take.
QString MainWindow::playlistSubtitle(const Playlist& playlist, int count)
{
    QStringList parts { ViewModel::albumSubtitle(playlist), trackCountText(count), playlistSizeText(playlist) };
    parts.removeAll(QString());
    return parts.join(QStringLiteral(" · "));
}

void MainWindow::attachHoverCard(QAbstractItemView* view)
{
    TrackHoverCard::attach(
        view, coverArtCache_,
        [this](const QString& sourceId) {
            const Rpc::RpcClient* client = sourceManager_.client(sourceId);
            return client != nullptr ? client->sourceName() : QString();
        },
        [this](const QString& sourceId, const QString& trackId) {
            trackStates_->requestStreamQuality(sourceId, trackId);
        });
}

MainWindow::~MainWindow()
{
    splitSave_->flush(); // a drag that hadn't settled yet
    settings_.setWindowGeometry(saveGeometry());
    if (normalSize_.isValid())
        settings_.setWindowNormalSize(normalSize_);
}

void MainWindow::updateSourceAuthIndicator(const QString& sourceId)
{
    // The sidebar's icon is ViewModel::Sources' — just the page here.
    if (shownSource() == sourceId)
        refreshAuthSection(sourceId, authStates_->state(sourceId));
}

QString MainWindow::shownSource() const
{
    for (const auto& [entry, sheet] : sheets_) {
        if (sourcePanel_ && entry->page() == ViewModel::Browse::Page::Source)
            return entry->sourceId();
    }
    return { };
}

void MainWindow::showSourceLists()
{
    const QString sourceId = shownSource();
    if (sourceId.isEmpty())
        return;
    sourcePanel_->setPlaylists(
        sources_.favoritePlaylists(sourceId), sources_.otherPlaylists(sourceId), sources_.isLoading(sourceId));
    sourcePanel_->setSaved(savedItems_.artists(sourceId), savedItems_.albums(sourceId));
}

void MainWindow::showSourcePage(const QString& sourceId, PlaylistSheet* sheet)
{
    Rpc::RpcClient* client = sourceManager_.client(sourceId);
    const QString sourceName = client != nullptr ? client->sourceName() : sourceId;
    const QString description = client != nullptr ? client->sourceDescription() : QString();
    const QJsonObject capabilities = client != nullptr ? client->capabilities() : QJsonObject();
    sheet->showSource(sourceName, description, sources_.iconPath(sourceId), sources_.logoPath(sourceId));
    sourcePanel_->setSource(sourceId, sourceName, capabilities);
    showSourceLists();

    refreshAuthSection(sourceId, authStates_->state(sourceId), /*opened=*/true);
    sourcePanel_->setAuthActionBusy(sourcePage_.isBusy(sourceId));
}

void MainWindow::refreshAuthSection(const QString& sourceId, const Rpc::AuthStates::State& state, bool opened)
{
    if (!sourcePanel_)
        return;
    if (!state.hasProblem) {
        // Authenticated, or auth not required at all — nothing to act on.
        askedForSignIn_.remove(sourceId);
        sourcePanel_->hideSignIn();
        return;
    }
    sourcePanel_->showSignIn(state, browserSignIn_.offer(sourceId));
    sourcePanel_->setAuthActionBusy(sourcePage_.isBusy(sourceId));
    if (!state.methods.isEmpty()) {
        askedForSignIn_.remove(sourceId);
    } else if (state.expired) {
        // A page left open doesn't go on asking for codes.
        if (opened && !sourcePage_.isBusy(sourceId))
            sourcePage_.signIn(sourceId);
    } else if (state.errorMessage.isEmpty() && (opened || !askedForSignIn_.contains(sourceId))) {
        // Not signed in: the ways in are asked for by themselves, once while
        // the page is open.
        askedForSignIn_.insert(sourceId);
        if (!sourcePage_.isBusy(sourceId))
            sourcePage_.signIn(sourceId);
    }
}

void MainWindow::showSourceMenu(QWidget* button)
{
    if (browse_.page() != ViewModel::Browse::Page::Source)
        return;
    const QString sourceId = browse_.sourceId();
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    // Not signed in, there's nothing to load.
    if (!authStates_->state(sourceId).hasProblem) {
        QAction* refresh = menu->addAction(Theme::icon(QStringLiteral("refresh"), Theme::IconColor::Ink, 16),
            tr("Refresh"), this, [this, sourceId]() { sources_.refresh(sourceId); });
        refresh->setEnabled(!sources_.isLoading(sourceId));
    }
    menu->addAction(Theme::icon(QStringLiteral("tune"), Theme::IconColor::Ink, 16), tr("Settings"), this,
        [this, sourceId]() { showSettingsDialog(QStringLiteral("source:") + sourceId); });
    if (sourcePage_.canSignOut(sourceId)) {
        menu->addAction(Theme::icon(QStringLiteral("logout"), Theme::IconColor::Ink, 16), tr("Sign out"), this,
            [this, sourceId]() { sourcePage_.signOut(sourceId); });
    }
    Theme::popupMenu(menu, button);
}

void MainWindow::onSourceChanged(const QString& sourceId)
{
    // Rows rebuilt: their selection went with them.
    syncSidebarSelection();
    if (shownSource() == sourceId)
        showSourceLists();
}

void MainWindow::onSidebarActivated(const QModelIndex& index)
{
    const auto kind = static_cast<ViewModel::SidebarModel::Kind>(index.data(ViewModel::SidebarModel::KindRole).toInt());
    if (kind == ViewModel::SidebarModel::Kind::Search) {
        openSearch();
        return;
    }
    if (kind == ViewModel::SidebarModel::Kind::History) {
        browse_.openHistory();
        return;
    }
    if (kind == ViewModel::SidebarModel::Kind::SourceHeader) {
        // Unconditional — every source gets a panel (name/description/
        // capabilities), not just ones with an auth problem. See
        // SourcePanel's class doc.
        const QString sourceId = index.data(ViewModel::SidebarModel::SourceIdRole).toString();
        browse_.openSource(sourceId);
        analytics_.recordSourceOpened(sourceId);
        return;
    }
    if (kind == ViewModel::SidebarModel::Kind::SavedArtist) {
        browse_.openSavedArtist(index.data(ViewModel::SidebarModel::SourceIdRole).toString(),
            index.data(ViewModel::SidebarModel::ArtistIdRole).toString(), index.data(Qt::DisplayRole).toString());
        return;
    }
    if (kind == ViewModel::SidebarModel::Kind::SavedAlbum) {
        browse_.openSavedAlbum(index.data(ViewModel::SidebarModel::SourceIdRole).toString(),
            index.data(ViewModel::SidebarModel::PlaylistDataRole).value<Playlist>());
        return;
    }
    if (kind != ViewModel::SidebarModel::Kind::Wave && kind != ViewModel::SidebarModel::Kind::Liked
        && kind != ViewModel::SidebarModel::Kind::Playlist)
        return;
    const QString sourceId = index.data(ViewModel::SidebarModel::SourceIdRole).toString();
    const Playlist playlist = index.data(ViewModel::SidebarModel::PlaylistDataRole).value<Playlist>();
    browse_.openPlaylist(sourceId, playlist);
}

void MainWindow::onSidebarDoubleClicked(const QModelIndex& index)
{
    const auto kind = static_cast<ViewModel::SidebarModel::Kind>(index.data(ViewModel::SidebarModel::KindRole).toInt());
    if (kind == ViewModel::SidebarModel::Kind::History) {
        activePlaylist_.activate(activePlaylist_.historyContext(), { }, 0); // activate() fills History's queue itself
        return;
    }
    if (kind != ViewModel::SidebarModel::Kind::Wave && kind != ViewModel::SidebarModel::Kind::Liked
        && kind != ViewModel::SidebarModel::Kind::Playlist && kind != ViewModel::SidebarModel::Kind::SavedAlbum)
        return;
    const QString sourceId = index.data(ViewModel::SidebarModel::SourceIdRole).toString();
    const Playlist playlist = index.data(ViewModel::SidebarModel::PlaylistDataRole).value<Playlist>();
    activePlaylist_.activateAndPlay(sourceId, playlist).detach();
}

void MainWindow::showSidebarImage(const QModelIndex& index, const QPoint& globalPos)
{
    const auto kind = static_cast<ViewModel::SidebarModel::Kind>(index.data(ViewModel::SidebarModel::KindRole).toInt());
    const QString sourceId = index.data(ViewModel::SidebarModel::SourceIdRole).toString();
    const QRect from = imageViewerOrigin(globalPos);
    if (kind == ViewModel::SidebarModel::Kind::SavedArtist) {
        showImageViewer(artistSubject(sourceId,
                            SavedArtist { index.data(ViewModel::SidebarModel::ArtistIdRole).toString(),
                                index.data(Qt::DisplayRole).toString(),
                                index.data(ViewModel::SidebarModel::CoverUrlRole).toString() }),
            from);
        return;
    }
    // Rows without a playlist give an empty one: no picture, nothing to show.
    showImageViewer(
        albumSubject(sourceId, index.data(ViewModel::SidebarModel::PlaylistDataRole).value<Playlist>()), from);
}

void MainWindow::onSidebarContextMenuRequested(const QPoint& pos)
{
    const QModelIndex index = sidebarView_->indexAt(pos);
    if (!index.isValid())
        return;
    const auto kind = static_cast<ViewModel::SidebarModel::Kind>(index.data(ViewModel::SidebarModel::KindRole).toInt());
    if (kind == ViewModel::SidebarModel::Kind::Search)
        return;
    const QString sourceId = index.data(ViewModel::SidebarModel::SourceIdRole).toString();

    // Not signed in, a source has nothing to refresh — all its menu has.
    if (kind == ViewModel::SidebarModel::Kind::SourceHeader && authStates_->state(sourceId).hasProblem)
        return;

    if (kind == ViewModel::SidebarModel::Kind::SavedAlbum) {
        showAlbumMenu(sourceId, index.data(ViewModel::SidebarModel::PlaylistDataRole).value<Playlist>(),
            sidebarView_->viewport()->mapToGlobal(pos), /*fromSidebar=*/true);
        return;
    }
    if (kind == ViewModel::SidebarModel::Kind::SavedArtist) {
        showArtistMenu(sourceId,
            SavedArtist { index.data(ViewModel::SidebarModel::ArtistIdRole).toString(),
                index.data(Qt::DisplayRole).toString(), std::nullopt },
            sidebarView_->viewport()->mapToGlobal(pos), /*fromSidebar=*/true);
        return;
    }

    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    if (kind == ViewModel::SidebarModel::Kind::SourceHeader) {
        menu->addAction(Theme::icon(QStringLiteral("refresh"), Theme::IconColor::Ink, 16),
            tr("Refresh"), this, [this, sourceId]() { sources_.refresh(sourceId); });
    } else if (kind == ViewModel::SidebarModel::Kind::Wave || kind == ViewModel::SidebarModel::Kind::Liked
        || kind == ViewModel::SidebarModel::Kind::Playlist) {
        menu->addAction(
            Theme::icon(QStringLiteral("play_arrow"), Theme::IconColor::Ink, 16), tr("Play"), this, [this, index]() {
                const QString sourceId = index.data(ViewModel::SidebarModel::SourceIdRole).toString();
                const Playlist playlist = index.data(ViewModel::SidebarModel::PlaylistDataRole).value<Playlist>();
                activePlaylist_.activateAndPlay(sourceId, playlist).detach();
            });
        const QString playlistId = index.data(ViewModel::SidebarModel::PlaylistIdRole).toString();
        const bool favorite = sources_.isFavorite(sourceId, playlistId);
        menu->addAction(
            Theme::icon(favorite ? QStringLiteral("star_border") : QStringLiteral("star"), Theme::IconColor::Ink, 16),
            favorite ? tr("Remove from favorites") : tr("Add to favorites"), this,
            [this, sourceId, playlistId]() { toggleFavorite(sourceId, playlistId); });
        const Playlist playlist = index.data(ViewModel::SidebarModel::PlaylistDataRole).value<Playlist>();
        if (canDownloadPlaylist(sourceId, playlist)) {
            menu->addAction(Theme::icon(QStringLiteral("file_download"), Theme::IconColor::Ink, 16),
                tr("Save playlist"), this,
                [this, sourceId, playlist]() { downloads_.downloadPlaylist(sourceId, playlist); });
        }
        if (trackDeletion_.canDelete(sourceId, playlist)) {
            menu->addSeparator();
            menu->addAction(Theme::icon(QStringLiteral("delete"), Theme::IconColor::Ink, 16), tr("Delete folder"),
                this, [this, sourceId, playlist]() { confirmDeletePlaylist(sourceId, playlist); });
        }
    } else {
        menu->deleteLater();
        return;
    }

    Theme::popupMenu(menu, sidebarView_->viewport()->mapToGlobal(pos));
}

bool MainWindow::canDownloadPlaylist(const QString& sourceId, const Playlist& playlist) const
{
    return trackActions_.canDownloadPlaylist(sourceId, playlist);
}

void MainWindow::onHeroContextMenuRequested(const QPoint& pos)
{
    // The active playlist's own menu — whatever the hero shows right now.
    const ActiveContext& active = activePlaylist_.context();
    if (!active.isValid())
        return;
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(Theme::icon(QStringLiteral("play_arrow"), Theme::IconColor::Ink, 16), tr("Play"), &activePlaylist_,
        &ViewModel::ActivePlaylist::play);
    if (!active.isHistory && canDownloadPlaylist(active.sourceId, active.playlist)) {
        menu->addAction(Theme::icon(QStringLiteral("file_download"), Theme::IconColor::Ink, 16),
            tr("Save playlist"), this,
            [this, active]() { downloads_.downloadPlaylist(active.sourceId, active.playlist); });
    }
    if (const std::optional<Playback::QueueEntry> entry = heroTrack()) {
        menu->addSeparator();
        const QIcon copy = Theme::icon(QStringLiteral("content_copy"), Theme::IconColor::Ink, 16);
        menu->addAction(copy, tr("Copy track title"), this, [title = entry->track.title]() { copyText(title); });
        QStringList names;
        for (const Artist& artist : entry->track.artists)
            names.append(artist.name);
        if (const QString artists = names.join(QStringLiteral(", ")); !artists.isEmpty())
            menu->addAction(copy, tr("Copy artist"), this, [artists]() { copyText(artists); });
    }
    if (const std::optional<ImageSubject> subject = heroSubject()) {
        menu->addSeparator();
        menu->addAction(Theme::icon(QStringLiteral("fullscreen"), Theme::IconColor::Ink, 16), tr("View image"), this,
            [this, subject = *subject]() { showImageViewer(subject, heroCoverRect(), /*followPlaying=*/true); });
    }
    Theme::popupMenu(menu, heroPanel_->mapToGlobal(pos));
}

MainWindow::ImageSubject MainWindow::trackSubject(const QString& sourceId, const Track& track) const
{
    ImageSubject subject;
    Covers::ImageCaption& caption = subject.caption;
    caption.kind = Covers::ImageCaption::Kind::Track;
    caption.sourceId = sourceId;
    caption.title = track.title;
    caption.trackId = track.id;
    caption.coverUrl = track.coverUrl.value_or(QString());
    QStringList names;
    const QList<Artist> artists = trackActions_.artists(sourceId, track);
    for (const Artist& artist : artists)
        names.append(artist.name);
    caption.artist = names.join(QStringLiteral(", "));
    if (artists.size() == 1)
        caption.artistId = artists.first().id;
    subject.album = trackActions_.album(sourceId, track);
    if (subject.album) {
        caption.album = subject.album->title;
        caption.albumId = subject.album->id;
    }
    return subject;
}

MainWindow::ImageSubject MainWindow::albumSubject(const QString& sourceId, const Playlist& album) const
{
    ImageSubject subject { { }, album };
    Covers::ImageCaption& caption = subject.caption;
    caption.kind = Covers::ImageCaption::Kind::Album;
    caption.sourceId = sourceId;
    caption.title = album.title;
    caption.albumId = album.id;
    caption.coverUrl = album.coverUrl.value_or(QString());
    caption.largeUrl = album.largeCoverUrl.value_or(QString());
    QStringList names;
    const QList<PlaylistArtist> artists = trackActions_.artists(sourceId, album);
    for (const PlaylistArtist& artist : artists)
        names.append(artist.name);
    caption.artist = names.join(QStringLiteral(", "));
    if (artists.size() == 1)
        caption.artistId = artists.first().id;
    return subject;
}

MainWindow::ImageSubject MainWindow::artistSubject(const QString& sourceId, const SavedArtist& artist) const
{
    ImageSubject subject;
    Covers::ImageCaption& caption = subject.caption;
    caption.kind = Covers::ImageCaption::Kind::Artist;
    caption.sourceId = sourceId;
    caption.title = artist.name;
    caption.artistId = artist.id;
    caption.coverUrl = artist.coverUrl.value_or(QString());
    return subject;
}

std::optional<MainWindow::ImageSubject> MainWindow::heroSubject() const
{
    if (const std::optional<Playback::QueueEntry> entry = heroTrack()) {
        ImageSubject subject = trackSubject(entry->sourceId, entry->track);
        if (!subject.caption.coverUrl.isEmpty())
            return subject;
        return std::nullopt;
    }
    const ActiveContext& active = activePlaylist_.context();
    if (!active.isValid() || active.isRadio() || active.isHistory || !ViewModel::playlistHasSource(active.playlist))
        return std::nullopt;
    ImageSubject subject = albumSubject(active.sourceId, active.playlist);
    if (subject.caption.coverUrl.isEmpty())
        return std::nullopt;
    return subject;
}

QRect MainWindow::heroCoverRect() const
{
    return heroPanel_->coverRectInPanel().translated(heroPanel_->mapTo(this, QPoint()));
}

QRect MainWindow::imageViewerOrigin(const QPoint& globalPos) const { return QRect(mapFromGlobal(globalPos), QSize()); }

void MainWindow::showImageViewer(const ImageSubject& subject, const QRect& from, bool followPlaying)
{
    const Covers::ImageCaption& caption = subject.caption;
    if (caption.bestUrl().isEmpty())
        return;
    auto* overlay = new PictureOverlay(this, nullptr);
    overlay->setPhoto(true);
    // The covers of an artist are cropped to their circle; the others show the picture whole.
    overlay->setFitsPlace(caption.kind != Covers::ImageCaption::Kind::Artist);
    QPointer<PictureOverlay> guard(overlay);
    // From a point (a menu's), the picture grows out of a small square there.
    QRect origin = from;
    if (origin.isEmpty()) {
        constexpr int side = 48;
        origin = QRect(from.topLeft() - QPoint(side / 2, side / 2), QSize(side, side));
    }
    overlay->setPlaceRadius(
        caption.kind == Covers::ImageCaption::Kind::Artist ? origin.width() / 2.0 : Theme::Radius::md);
    overlay->onCloseRequested = [guard, origin]() {
        if (guard)
            guard->dismiss(origin);
    };
    // Nothing to grow yet: a flat square, replaced by the picture as it arrives.
    QPixmap blank(1, 1);
    blank.fill(Qt::black);
    overlay->present(origin, blank);
    setViewerSubject(overlay, subject, origin);
    connect(coverArtCache_, &Covers::CoverArtCache::pixmapReady, overlay, [this, guard](const QString& ready) {
        if (!guard)
            return;
        const QString best = guard->property("bestUrl").toString();
        // The smaller one meanwhile, never over the larger.
        if (ready == best
            || (ready == guard->property("coverUrl").toString() && coverArtCache_->source(best).isNull()))
            guard->setPicture(QPixmap::fromImage(coverArtCache_->source(ready)));
    });
    if (!followPlaying)
        return;
    connect(&nowPlaying_, &ViewModel::NowPlaying::trackChanged, overlay, [this, guard, origin]() {
        if (!guard || !guard->isOpen() || !playback_.hasCurrentTrack())
            return;
        const ImageSubject next = trackSubject(nowPlaying_.sourceId(), nowPlaying_.track());
        if (next.caption.bestUrl().isEmpty()) {
            guard->dismiss(origin);
            return;
        }
        guard->unzoom();
        setViewerSubject(guard, next, origin);
    });
}

Rpc::Task<void> MainWindow::showArtistImage(QString sourceId, QString artistId, QRect from)
{
    Rpc::RpcClient* client = sourceManager_.client(sourceId);
    if (client == nullptr || artistId.isEmpty())
        co_return;
    const QPointer<MainWindow> self(this);
    const quint64 request = ++artistImageRequest_;
    ArtistDetails details;
    try {
        details = co_await Rpc::catalogGetArtist(*client, GetArtistParams { artistId });
    } catch (const std::exception& e) {
        qWarning() << "artist picture:" << e.what();
        co_return;
    }
    // Only the last one asked for: not a picture over another.
    if (!self || request != artistImageRequest_)
        co_return;
    ImageSubject subject = artistSubject(sourceId, SavedArtist { artistId, details.name, details.coverUrl });
    subject.caption.largeUrl = details.largeCoverUrl.value_or(QString());
    showImageViewer(subject, from);
}

void MainWindow::setViewerSubject(PictureOverlay* overlay, const ImageSubject& subject, const QRect& origin)
{
    const Covers::ImageCaption& caption = subject.caption;
    const QString url = caption.bestUrl();
    overlay->setProperty("bestUrl", url);
    overlay->setProperty("coverUrl", caption.coverUrl);
    coverArtCache_->assignSource(caption.sourceId, url);
    overlay->setCaption(caption);
    QPointer<PictureOverlay> guard(overlay);
    overlay->onCaptionClicked
        = [this, guard, caption, album = subject.album, origin](Covers::ImageCaption::Target target) {
              if (guard)
                  guard->dismiss(origin);
              const QString sourceId = caption.sourceId;
              switch (target) {
                  case Covers::ImageCaption::Target::Artist:
                      if (!caption.artistId.isEmpty())
                          browse_.openArtist(sourceId, caption.artistId, caption.artist);
                      break;
                  case Covers::ImageCaption::Target::Album:
                      if (album)
                          browse_.openAlbum(sourceId, *album);
                      break;
                  case Covers::ImageCaption::Target::Track:
                      // There's no page of a track: the album it's on, at the track.
                      if (album && caption.kind == Covers::ImageCaption::Kind::Track) {
                          pendingReveal_ = std::make_pair(sourceId, caption.trackId);
                          browse_.openAlbum(sourceId, *album);
                      }
                      break;
              }
          };
    QPixmap picture = QPixmap::fromImage(coverArtCache_->source(url));
    if (picture.isNull())
        picture = QPixmap::fromImage(coverArtCache_->source(caption.coverUrl));
    if (picture.isNull())
        picture = coverArtCache_->pixmap(caption.coverUrl, QSize(512, 512), Covers::CoverArtCache::Fit::Blurred);
    // Null: what's shown stays till the picture arrives.
    overlay->setPicture(picture);
    if (coverArtCache_->source(url).isNull())
        coverArtCache_->request(url);
}

void MainWindow::toggleFavorite(const QString& sourceId, const QString& playlistId)
{
    // A station (or Liked) taken out of the favorites leaves the sidebar
    // altogether — say once where it went, or it looks gone for good.
    const bool hidden = sources_.toggleFavorite(sourceId, playlistId);
    if (!hidden || settings_.hiddenFavoriteHintShown())
        return;
    const QList<Playlist> playlists = sources_.playlists(sourceId);
    const auto it
        = std::find_if(playlists.cbegin(), playlists.cend(), [&](const Playlist& p) { return p.id == playlistId; });
    if (it == playlists.cend())
        return;
    settings_.setHiddenFavoriteHintShown();
    Rpc::RpcClient* client = sourceManager_.client(sourceId);
    const QString sourceName = client != nullptr ? client->sourceName() : sourceId;
    InfoDialog dialog(tr("Removed from favorites"), tr("“%1” is no longer in the sidebar").arg(it->title),
        tr("Only favorites are shown in the sidebar, apart from a source's regular playlists. Everything "
           "else — stations, mixes, liked tracks — is listed on the source's page: click “%1” in the sidebar, "
           "and use the star next to an entry to bring it back.")
            .arg(sourceName),
        tr("Open %1").arg(sourceName), this);
    if (dialog.exec() == QDialog::Accepted)
        browse_.openSource(sourceId);
}

void MainWindow::refreshMainList()
{
    const ActiveContext& active = activePlaylist_.context();
    const bool hasActive = active.isValid() || playback_.hasQueue();
    emptyStatePlaceholder_->setVisible(!hasActive);
    contentSplitter_->setVisible(hasActive);

    // A radio station that hasn't started yet has nothing to list — the
    // hero (with its Play button) takes the whole width then.
    const bool showList = !(trackListModel_->rowCount() == 0 && active.isRadio());
    if (showList != trackListPane_->isVisibleTo(contentSplitter_))
        setTrackListVisible(showList);
    if (restoreTrackPositionPending_ && isVisible())
        QTimer::singleShot(0, this, &MainWindow::restoreSavedTrackPosition);
}

void MainWindow::glideTrackListTo(const QModelIndex& index)
{
    const QRect rect = trackListView_->visualRect(index);
    const int scroll = trackListView_->verticalScrollBar()->value();
    // Clear of the edges, where rows fade out (ScrollEdgeFade).
    const int margin = qMin(rect.height() / 2, trackListView_->viewport()->height() / 4);
    trackListScroller_->centerIfHidden(rect.top() + scroll, rect.top() + rect.height() + scroll, margin);
}

void MainWindow::restoreSavedTrackPosition()
{
    if (!restoreTrackPositionPending_ || !isVisible() || trackListView_->viewport()->height() == 0)
        return;
    if (playback_.hasCurrentTrack() || settings_.lastActiveTrackId().isEmpty()) {
        restoreTrackPositionPending_ = false;
        return;
    }
    const QModelIndex index = trackListIndex(activePlaylist_.savedRow());
    if (!index.isValid())
        return; // Cached tracks may still be loading from the source.
    trackListView_->scrollTo(index, QAbstractItemView::EnsureVisible);
    restoreTrackPositionPending_ = false;
}

void MainWindow::refreshHero()
{
    if (playback_.hasCurrentTrack())
        return; // trackChanged keeps the hero on the playing track
    const ActiveContext& active = activePlaylist_.context();
    if (!active.isValid()) {
        heroPanel_->clearNowPlaying();
        return;
    }
    if (const std::optional<Playback::QueueEntry> savedEntry = activePlaylist_.savedEntry())
        heroPanel_->setResumeTrack(savedEntry->track);
    else
        heroPanel_->setPlaylist(active.isRadio() ? radioPromo(active.playlist) : active.playlist);
    heroPanel_->setPlayButtonVisible(true);
}

QModelIndex MainWindow::sidebarTarget() const
{
    // The sidebar selects what's on screen: the sheet's page while it's
    // open, the active playlist otherwise.
    using Kind = ViewModel::SidebarModel::Kind;
    if (browse_.hasSearchPage()) {
        for (int row = 0; row < sidebarModel_->rowCount(); ++row) {
            const QModelIndex index = sidebarModel_->index(row, 0);
            if (index.data(ViewModel::SidebarModel::KindRole).toInt() == int(Kind::Search))
                return index;
        }
    }
    const auto playlistIndex = [this](const ActiveContext& context) {
        if (!ViewModel::playlistHasSource(context.playlist))
            return QModelIndex();
        if (context.playlist.kind == QStringLiteral("album"))
            return sidebarModel_->indexForSaved(Kind::SavedAlbum, context.sourceId, context.playlist.id);
        return sidebarModel_->indexForPlaylist(context.isHistory ? QString() : context.sourceId,
            context.isHistory ? QStringLiteral("history") : context.playlist.id);
    };
    QModelIndex target;
    switch (browse_.page()) {
        case ViewModel::Browse::Page::Search:
            break;
        case ViewModel::Browse::Page::Playlist:
            target = playlistIndex(browse_.context());
            break;
        case ViewModel::Browse::Page::Source:
            // Its header row. Not left as is — setSource() recreates that
            // row on every reload, and the view would otherwise leave the
            // selection on whatever row slid into its place.
            target = sidebarModel_->indexForSource(browse_.sourceId());
            break;
        case ViewModel::Browse::Page::Artist:
            target = sidebarModel_->indexForSaved(
                Kind::SavedArtist, browse_.sourceId(), browse_.artist().artistId());
            break;
        case ViewModel::Browse::Page::None:
            if (activePlaylist_.context().isValid())
                target = playlistIndex(activePlaylist_.context());
            break;
    }
    return target;
}

void MainWindow::syncSidebarSelection()
{
    const QModelIndex target = sidebarTarget();
    if (target.isValid())
        sidebarView_->setCurrentIndex(target);
    else
        sidebarView_->clearSelection();
}

void MainWindow::restoreExpansion(const QModelIndex& parent, int first, int last)
{
    // Rows set up here appear in place; only the user's own clicks slide.
    const bool animated = sidebarView_->isAnimated();
    sidebarView_->setAnimated(false);
    const std::function<void(const QModelIndex&)> apply = [&](const QModelIndex& index) {
        const QString key = ViewModel::SidebarModel::nodeKey(index);
        if (!key.isEmpty())
            sidebarView_->setExpanded(
                index, ViewModel::SidebarModel::expandedByDefault(key) != sources_.isCollapsed(key));
        for (int row = 0; row < sidebarModel_->rowCount(index); ++row)
            apply(sidebarModel_->index(row, 0, index));
    };
    // The parent too: a row can get its first children only now, and a
    // view won't keep a childless row expanded.
    if (parent.isValid())
        apply(parent);
    else
        for (int row = first; row <= last; ++row)
            apply(sidebarModel_->index(row, 0, parent));
    sidebarView_->setAnimated(animated);
}

void MainWindow::onTrackDoubleClicked(const QModelIndex& index)
{
    if (!index.isValid())
        return;
    activePlaylist_.playRow(trackListRow(index));
}

int MainWindow::trackListRow(const QModelIndex& viewIndex) const
{
    return trackListFilter_->mapToSource(viewIndex).row();
}

QModelIndex MainWindow::trackListIndex(int playlistRow) const
{
    return trackListFilter_->mapFromSource(trackListModel_->index(playlistRow));
}

void MainWindow::onTrackContextMenuRequested(const QPoint& pos)
{
    const QModelIndex index = trackListView_->indexAt(pos);
    if (!index.isValid())
        return;
    const int row = trackListRow(index);
    const QPoint globalPos = trackListView_->viewport()->mapToGlobal(pos);
    // On one of several selected: what's for all of them — removing them
    // from the queue, and deleting the ones of the clicked row's source that
    // can be.
    const QModelIndexList selected = trackListView_->selectionModel()->selectedRows();
    if (selected.size() > 1 && trackListView_->selectionModel()->isSelected(index)) {
        const QString sourceId = trackListModel_->sourceIdAt(row);
        QList<Track> tracks;
        for (const QModelIndex& other : selected) {
            const int otherRow = trackListRow(other);
            const Track track = trackListModel_->trackAt(otherRow);
            if (trackListModel_->sourceIdAt(otherRow) == sourceId && trackDeletion_.canDelete(sourceId, track))
                tracks.append(track);
        }
        const QList<quint64> uids = trackListView_->removableSelection();
        if (tracks.isEmpty() && uids.isEmpty())
            return;
        auto* menu = new QMenu(this);
        menu->setAttribute(Qt::WA_DeleteOnClose);
        if (!uids.isEmpty()) {
            menu->addAction(Theme::icon(QStringLiteral("close"), Theme::IconColor::Ink, 16), tr("Remove from queue"),
                this, [this, uids]() { trackListView_->removeEntries(uids); });
        }
        if (!tracks.isEmpty()) {
            menu->addAction(Theme::icon(QStringLiteral("delete"), Theme::IconColor::Ink, 16),
                tr("Delete from the device"), this,
                [this, sourceId, tracks]() { confirmDeleteTracks(sourceId, tracks); });
        }
        Theme::popupMenu(menu, globalPos);
        return;
    }
    // The list may change while the menu is open.
    showTrackMenu(
        trackListModel_->sourceIdAt(row), trackListModel_->trackAt(row), globalPos,
        [this, row = QPersistentModelIndex(index)]() { onTrackDoubleClicked(row); }, queueRowActions(index));
}

MainWindow::MenuQueueActions MainWindow::queueRowActions(const QModelIndex& index)
{
    MenuQueueActions actions;
    const quint64 uid = index.data(ViewModel::ActiveTracks::UidRole).toULongLong();
    // Before there's a queue there's nothing to move, and adding the track
    // again would only double it.
    if (uid == 0)
        return actions;
    const QString sourceId = index.data(TrackListModel::SourceIdRole).toString();
    const Track track = index.data(TrackListModel::TrackRole).value<Track>();
    if (!index.data(ViewModel::ActiveTracks::EditableRole).toBool()) {
        // The one that plays or is starting stays where it is.
        actions.addToEnd = [this, sourceId, track]() { trackActions_.addToQueue(sourceId, track); };
        return actions;
    }
    if (activePlaylist_.canMoveToPlayNext(uid))
        actions.playNext = [this, uid]() { activePlaylist_.moveToPlayNext(uid); };
    actions.addToEnd = [this, uid]() { activePlaylist_.moveInQueue(uid, 0); };
    actions.remove = [this, uid]() { trackListView_->removeEntries({ uid }); };
    return actions;
}

void MainWindow::confirmDeleteTracks(const QString& sourceId, const QList<Track>& tracks)
{
    const QString heading = tracks.size() == 1 ? tr("Delete \"%1\"?").arg(tracks.first().title)
                                               : tr("Delete %n track(s)?", nullptr, int(tracks.size()));
    InfoDialog dialog(
        tr("Delete"), heading, tr("Deleted files can't be brought back."), tr("Delete"), this, tr("Cancel"));
    if (dialog.exec() != QDialog::Accepted)
        return;
    QStringList ids;
    for (const Track& track : tracks)
        ids.append(track.id);
    trackDeletion_.deleteTracks(sourceId, ids);
}

void MainWindow::confirmDeletePlaylist(const QString& sourceId, const Playlist& playlist)
{
    InfoDialog dialog(tr("Delete"), tr("Delete \"%1\" with %n track(s)?", nullptr, playlist.trackCount).arg(playlist.title),
        tr("Deleted files can't be brought back."),
        tr("Delete"), this, tr("Cancel"));
    if (dialog.exec() == QDialog::Accepted)
        trackDeletion_.deletePlaylist(sourceId, playlist);
}

std::optional<Playback::QueueEntry> MainWindow::heroTrack() const
{
    if (playback_.hasCurrentTrack())
        return Playback::QueueEntry { nowPlaying_.sourceId(), nowPlaying_.track() };
    return activePlaylist_.savedEntry();
}

void MainWindow::showAlbumMenu(
    const QString& sourceId, const Playlist& album, const QPoint& globalPos, bool fromSidebar)
{
    addItemMenu(
        globalPos,
        [this, sourceId, album, fromSidebar]() {
            if (fromSidebar)
                browse_.openSavedAlbum(sourceId, album);
            else
                browse_.openAlbum(sourceId, album);
        },
        [this, sourceId, album]() { activePlaylist_.activateAndPlay(sourceId, album).detach(); },
        savedItems_.canSave(sourceId, Library::SavedItems::Kind::Album),
        savedItems_.isSaved(sourceId, Library::SavedItems::Kind::Album, album.id),
        [this, sourceId, album](bool saved) { savedItems_.setSaved(sourceId, album, saved); },
        album.coverUrl.value_or(QString()).isEmpty()
            ? std::function<void()>()
            : [this, sourceId, album,
                  globalPos]() { showImageViewer(albumSubject(sourceId, album), imageViewerOrigin(globalPos)); });
}

void MainWindow::showPlaylistMenu(const QString& sourceId, const Playlist& playlist, const QPoint& globalPos)
{
    addItemMenu(
        globalPos, [this, sourceId, playlist]() { browse_.openAlbum(sourceId, playlist); },
        [this, sourceId, playlist]() { activePlaylist_.activateAndPlay(sourceId, playlist).detach(); },
        /*canSave=*/true, sources_.isFavorite(sourceId, playlist.id),
        [this, sourceId, id = playlist.id](bool) { toggleFavorite(sourceId, id); });
}

void MainWindow::showArtistMenu(
    const QString& sourceId, const SavedArtist& artist, const QPoint& globalPos, bool fromSidebar)
{
    addItemMenu(
        globalPos,
        [this, sourceId, artist, fromSidebar]() {
            if (fromSidebar)
                browse_.openSavedArtist(sourceId, artist.id, artist.name);
            else
                browse_.openArtist(sourceId, artist.id, artist.name);
        },
        [this, sourceId, id = artist.id]() { activePlaylist_.playArtist(sourceId, id).detach(); },
        savedItems_.canSave(sourceId, Library::SavedItems::Kind::Artist),
        savedItems_.isSaved(sourceId, Library::SavedItems::Kind::Artist, artist.id),
        [this, sourceId, artist](bool saved) { savedItems_.setSaved(sourceId, artist, saved); },
        artist.coverUrl.value_or(QString()).isEmpty()
            ? std::function<void()>()
            : [this, sourceId, artist,
                  globalPos]() { showImageViewer(artistSubject(sourceId, artist), imageViewerOrigin(globalPos)); });
}

void MainWindow::addItemMenu(const QPoint& globalPos, std::function<void()> open, std::function<void()> play,
    bool canSave, bool saved, std::function<void(bool)> setSaved, std::function<void()> viewImage)
{
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    menu->addAction(
        Theme::icon(QStringLiteral("chevron_right"), Theme::IconColor::Ink, 16), tr("Open"), this, std::move(open));
    menu->addAction(
        Theme::icon(QStringLiteral("play_arrow"), Theme::IconColor::Ink, 16), tr("Play"), this, std::move(play));
    if (canSave) {
        menu->addAction(
            Theme::icon(saved ? QStringLiteral("star_border") : QStringLiteral("star"), Theme::IconColor::Ink, 16),
            saved ? tr("Remove from favorites") : tr("Add to favorites"), this,
            [saved, setSaved = std::move(setSaved)]() { setSaved(!saved); });
    }
    if (viewImage) {
        menu->addAction(Theme::icon(QStringLiteral("fullscreen"), Theme::IconColor::Ink, 16), tr("View image"), this,
            std::move(viewImage));
    }
    Theme::popupMenu(menu, globalPos);
}

void MainWindow::copyText(const QString& text) { QGuiApplication::clipboard()->setText(text); }

void MainWindow::openArtistOf(const QString& sourceId, const QList<Artist>& artists, const QPoint& globalPos)
{
    if (artists.size() == 1) {
        browse_.openArtist(sourceId, artists.first().id, artists.first().name);
        return;
    }
    if (artists.isEmpty())
        return;
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    addArtistActions(menu, sourceId, artists);
    Theme::popupMenu(menu, globalPos);
}

void MainWindow::addArtistActions(QMenu* menu, const QString& sourceId, const QList<Artist>& artists)
{
    for (const Artist& artist : artists) {
        // An "&" in a name isn't a mnemonic.
        menu->addAction(QString(artist.name).replace(QLatin1Char('&'), QStringLiteral("&&")), this,
            [this, sourceId, artist]() { browse_.openArtist(sourceId, artist.id, artist.name); });
    }
}

void MainWindow::showTrackMenu(const QString& sourceId, const Track& track, const QPoint& globalPos,
    std::function<void()> play, std::optional<MenuQueueActions> queue)
{
    const ViewModel::TrackActions::Available available = trackActions_.available(sourceId);
    const bool likeSupported = available.like;
    const bool dislikeSupported = available.dislike;
    const bool radioSupported = available.radio;
    const bool downloadSupported = available.download;
    const QString webUrl = track.webUrl.value_or(QString());

    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);

    // The hotkeys act on what's playing: they're named only on its own menu.
    const bool isCurrent
        = nowPlaying_.hasTrack() && nowPlaying_.sourceId() == sourceId && nowPlaying_.track().id == track.id;
    const auto withHotkey = [this, isCurrent](QAction* menuItem, Hotkeys::Action action) {
        if (isCurrent)
            Hotkeys::showKey(menuItem, hotkeys_.binding(action).key);
        return menuItem;
    };

    // Icon + text, Theme::IconColor::Ink at 16px — same convention
    // Integration::TrayIcon's menu already uses for its own QAction icons.
    menu->addAction(
        Theme::icon(QStringLiteral("play_arrow"), Theme::IconColor::Ink, 16), tr("Play"), this, std::move(play));
    if (!queue) {
        queue = MenuQueueActions { [this, sourceId, track]() { trackActions_.playNext(sourceId, track); },
            [this, sourceId, track]() { trackActions_.addToQueue(sourceId, track); }, { } };
    }
    if (queue->playNext) {
        menu->addAction(Theme::icon(QStringLiteral("playlist_play"), Theme::IconColor::Ink, 16), tr("Play next"), this,
            queue->playNext);
    }
    if (queue->addToEnd) {
        menu->addAction(Theme::icon(QStringLiteral("playlist_add"), Theme::IconColor::Ink, 16), tr("Add to the end"),
            this, queue->addToEnd);
    }
    if (queue->remove) {
        menu->addAction(Theme::icon(QStringLiteral("close"), Theme::IconColor::Ink, 16), tr("Remove from queue"), this,
            queue->remove);
    }
    if (available.playlists) {
        QMenu* playlists
            = menu->addMenu(Theme::icon(QStringLiteral("playlist_add"), Theme::IconColor::Ink, 16), tr("Playlists"));
        // Filled on first open only — getTrackPlaylists is a round-trip.
        connect(playlists, &QMenu::aboutToShow, this, [this, playlists, sourceId, track]() {
            if (playlists->property("filled").toBool())
                return;
            playlists->setProperty("filled", true);
            fillPlaylistsMenuAsync(playlists, sourceId, track).detach();
        });
    }

    const QList<Artist> artists = trackActions_.artists(sourceId, track);
    const std::optional<Playlist> album = trackActions_.album(sourceId, track);
    if (!artists.isEmpty() || album) {
        menu->addSeparator();
        const QIcon person = Theme::icon(QStringLiteral("person"), Theme::IconColor::Ink, 16);
        if (artists.size() == 1) {
            menu->addAction(person, tr("Go to artist"), this, [this, sourceId, artist = artists.first()]() {
                browse_.openArtist(sourceId, artist.id, artist.name);
            });
        } else if (!artists.isEmpty()) {
            addArtistActions(menu->addMenu(person, tr("Go to artist")), sourceId, artists);
        }
        if (album) {
            menu->addAction(Theme::icon(QStringLiteral("album"), Theme::IconColor::Ink, 16), tr("Go to album"), this,
                [this, sourceId, album = *album]() { browse_.openAlbum(sourceId, album); });
        }
    }

    if (!track.coverUrl.value_or(QString()).isEmpty()) {
        menu->addAction(Theme::icon(QStringLiteral("fullscreen"), Theme::IconColor::Ink, 16), tr("View image"), this,
            [this, sourceId, track, globalPos]() {
                showImageViewer(trackSubject(sourceId, track), imageViewerOrigin(globalPos));
            });
    }

    if (likeSupported || dislikeSupported) {
        menu->addSeparator();
        if (likeSupported) {
            // State shown by the icon (filled accent heart), not a check box:
            // Fusion frames a checked item's icon, which reads as a stray border.
            const bool liked = trackStates_->state(sourceId, track.id).liked.value_or(false);
            QAction* likeAction = withHotkey(
                menu->addAction(liked ? Theme::icon(QStringLiteral("favorite"), Theme::IconColor::Accent, 16)
                                      : Theme::icon(QStringLiteral("favorite_border"), Theme::IconColor::Ink, 16),
                    liked ? tr("Unlike") : tr("Like")),
                Hotkeys::Action::Like);
            connect(likeAction, &QAction::triggered, this, [this, sourceId, id = track.id, liked]() {
                nowPlaying_.setTrackLiked(sourceId, id, !liked, /*announce=*/true).detach();
            });
        }
        if (dislikeSupported) {
            const bool disliked = trackStates_->state(sourceId, track.id).disliked.value_or(false);
            QAction* dislikeAction = withHotkey(
                menu->addAction(
                    Theme::icon(disliked ? QStringLiteral("heart_off") : QStringLiteral("heart_off_outline"),
                        disliked ? Theme::IconColor::Accent : Theme::IconColor::Ink, 16),
                    disliked ? tr("Remove dislike") : tr("Dislike")),
                Hotkeys::Action::Dislike);
            connect(dislikeAction, &QAction::triggered, this, [this, sourceId, id = track.id, disliked]() {
                nowPlaying_.setTrackDisliked(sourceId, id, !disliked, /*announce=*/true).detach();
            });
        }
    }

    if (radioSupported) {
        menu->addSeparator();
        menu->addAction(Theme::icon(QStringLiteral("radio"), Theme::IconColor::Ink, 16),
            tr("Start radio from this track"), this,
            [this, sourceId, track]() { trackActions_.startRadio(sourceId, track, tr("Radio: %1").arg(track.title)); });
    }

    if (!webUrl.isEmpty() || downloadSupported) {
        menu->addSeparator();
        if (!webUrl.isEmpty()) {
            menu->addAction(Theme::icon(QStringLiteral("open_in_new"), Theme::IconColor::Ink, 16),
                tr("Open track page"), this, [webUrl]() { QDesktopServices::openUrl(QUrl(webUrl)); });
        }
        if (downloadSupported) {
            QAction* downloadAction
                = withHotkey(menu->addAction(Theme::icon(QStringLiteral("file_download"), Theme::IconColor::Ink, 16),
                                 tr("Save to downloads")),
                    Hotkeys::Action::Download);
            connect(downloadAction, &QAction::triggered, this,
                [this, sourceId, track]() { downloads_.downloadTrack(sourceId, track); });
        }
    }

    if (trackDeletion_.canDelete(sourceId, track)) {
        menu->addSeparator();
        menu->addAction(Theme::icon(QStringLiteral("delete"), Theme::IconColor::Ink, 16), tr("Delete from the device"), this,
            [this, sourceId, track]() { confirmDeleteTracks(sourceId, { track }); });
    }

    Theme::popupMenu(menu, globalPos);
}

bool MainWindow::isOnScreen() const
{
    return isVisible() && !isMinimized() && (windowHandle() == nullptr || windowHandle()->isExposed());
}

void MainWindow::bringToFront(const QString& activationToken)
{
    // Qt's Wayland backend picks the token up from this variable when the
    // window requests activation.
    if (!activationToken.isEmpty())
        qputenv("XDG_ACTIVATION_TOKEN", activationToken.toUtf8());
#ifndef Q_OS_WIN
    // Wayland: a client can't bring its minimized window back. All it can
    // do is ask to be activated, and a window without the focus is refused
    // that unless a token says the user asked — which a global shortcut
    // from KGlobalAccel doesn't bring. A window mapped anew is shown,
    // though: so it leaves the screen first, and comes back the way it
    // does from the tray.
    if (activationToken.isEmpty() && isVisible() && !isOnScreen()
        && QGuiApplication::platformName().startsWith(QLatin1String("wayland")))
        hideToTray();
#endif
    // A window hidden to the tray is mapped anew, and the window manager
    // places it like a new one (centered on the screen under the mouse),
    // so put it back on its own screen and spot (X11 — on Wayland a client
    // can't position its windows; that takes the compositor's session
    // restore, xdg-session-management, which Qt doesn't speak yet). And a
    // maximized one needs a size to unmaximize to: being new to the
    // compositor, it takes whatever size the hidden window had — the
    // maximized one, unless applyNormalSize() sets it first.
    if (!isVisible()) {
        if (!trayHiddenGeometry_.isEmpty())
            restoreGeometry(trayHiddenGeometry_);
#ifndef Q_OS_WIN
        // Not on Windows: there restoreGeometry() already carries the normal
        // geometry, and stepping out of and back into the maximized state
        // while hidden leaves the window maximized with its content still at
        // the normal size.
        applyNormalSize();
#endif
    }
    trayHiddenGeometry_.clear();
    setWindowState((windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
    show();
    raise();
    activateWindow();
}

void MainWindow::toggleShown()
{
    if (isOnScreen())
        hideToTray();
    else
        bringToFront();
}

void MainWindow::hideToTray()
{
    trayHiddenGeometry_ = saveGeometry();
    hide();
}

void MainWindow::showPlaylistsMenu(QWidget* button)
{
    if (!nowPlaying_.hasTrack())
        return;
    auto* menu = new QMenu(this);
    menu->setAttribute(Qt::WA_DeleteOnClose);
    fillPlaylistsMenuAsync(menu, nowPlaying_.sourceId(), nowPlaying_.track(), button).detach();
    Theme::popupMenu(menu, button);
}

Rpc::Task<void> MainWindow::fillPlaylistsMenuAsync(
    QPointer<QMenu> menu, QString sourceId, Track track, QPointer<QWidget> reopenAt)
{
    const auto showNote = [&menu](const QString& text) {
        menu->clear();
        menu->addAction(text)->setEnabled(false);
    };
    showNote(tr("Loading…"));

    const std::optional<App::PlaylistEditing::Membership> membership
        = co_await playlistEditing_.membership(sourceId, track.id);
    if (!menu)
        co_return; // closed meanwhile
    if (!membership) {
        showNote(tr("Couldn't load playlists"));
        co_return;
    }
    if (membership->playlists.isEmpty()) {
        showNote(tr("No playlists"));
        co_return;
    }

    menu->clear();
    for (const Playlist& playlist : membership->playlists) {
        // A check box row rather than a checkable QAction: toggling one
        // doesn't close the menu, so several playlists can be changed in
        // one go — see MenuCheckRow.
        auto* row = new MenuCheckRow(playlist.title, menu);
        QCheckBox* box = row->checkBox();
        box->setChecked(membership->containing.contains(playlist.id));
        auto* action = new QWidgetAction(menu);
        action->setDefaultWidget(row);
        menu->addAction(action);
        connect(box, &QCheckBox::toggled, this, [this, sourceId, track, playlist, box](bool checked) {
            setTrackInPlaylistAsync(sourceId, track, playlist, checked, box).detach();
        });
    }
    if (reopenAt && menu->isVisible())
        Theme::popupMenu(menu, reopenAt); // grew past "Loading…" — keep it on screen
}

Rpc::Task<void> MainWindow::setTrackInPlaylistAsync(
    QString sourceId, Track track, Playlist playlist, bool add, QPointer<QCheckBox> box)
{
    if (box)
        box->setEnabled(false); // one request at a time per playlist
    const bool done = co_await playlistEditing_.setTrackInPlaylist(sourceId, track, playlist, add);
    if (box) {
        if (!done) {
            const QSignalBlocker blocker(box);
            box->setChecked(!add); // back to how it really is
        }
        box->setEnabled(true);
    }
}

void MainWindow::showAboutDialog(App::DesktopCore& core)
{
    AboutDialog dialog(audioPulse_, logoSound_, core.updateScreen(), this, settings_.holidayMood());
    about_ = &dialog;
    connect(&dialog, &AboutDialog::checkForUpdatesRequested, this, &MainWindow::checkForUpdatesRequested);
    connect(&dialog, &AboutDialog::updateRequested, this, &MainWindow::updateRequested);
    connect(&dialog, &AboutDialog::whatsNewRequested, &core.highlightsScreen(), &ViewModel::HighlightsScreen::show);
    connect(&dialog, &AboutDialog::introductionRequested, &core.introduction(), &App::Introduction::open);
    dialog.exec();
}

void MainWindow::closeAbout()
{
    if (about_)
        about_->accept();
}

void MainWindow::showSettingsDialog(const QString& openAt)
{
    SettingsDialog dialog(
        settings_, analytics_, sourceManager_, downloads_, preload_, caching_, hotkeys_, remoteControl_, this, openAt);
    // While it's up, this window's toasts (an auth error from App::SourceSession,
    // a download finishing) go to the dialog instead: this window is
    // behind it, where they'd go unseen. Restored before the dialog, and
    // its notifier with it, is destroyed.
    ToastNotifier* const ownToasts = toastNotifier_;
    toastNotifier_ = dialog.toastNotifier();
    dialog.exec();
    toastNotifier_ = ownToasts;
    // A language chosen on the General page, switched only now: every text
    // of this window and of the dialog is rebuilt by it.
    translator_.setLanguage(settings_.language());
    heroPanel_->snow().setAllowed(settings_.holidayMood());
    // A glass change from the General page, applied only now: switching
    // it replaces this window (Ui::WindowHost::recreate()), not something
    // to do under a modal dialog parented to it.
    Theme::setGlassEnabled(Theme::glassWanted(settings_.glassBackground())
        && Integration::WindowGlass::support() != Integration::WindowGlass::Support::None);
}

void MainWindow::quitForReal()
{
    reallyQuitting_ = true;
    close();
}

void MainWindow::paintEvent(QPaintEvent* event)
{
    // The glass tint behind all the chrome — painted here rather than as a
    // stylesheet background, which Qt skips on a translucent window.
    if (Theme::glassEnabled()) {
        QPainter painter(this);
        painter.setCompositionMode(QPainter::CompositionMode_Source);
        painter.fillRect(event->rect(), Theme::chromeGlass());
    }
    QMainWindow::paintEvent(event);
}

void MainWindow::showEvent(QShowEvent* event)
{
    QMainWindow::showEvent(event);
    if (restoreTrackPositionPending_)
        QTimer::singleShot(0, this, &MainWindow::restoreSavedTrackPosition);
    // On every show, not once: hiding to the tray can take the native
    // surface — and the blur set on it — away with it.
    if (Theme::glassEnabled())
        Integration::WindowGlass::enableBlurBehind(this);
}

void MainWindow::resizeEvent(QResizeEvent* event)
{
    QMainWindow::resizeEvent(event);
    if (introductionOverlay_ != nullptr)
        introductionOverlay_->setGeometry(rect());
    constexpr Qt::WindowStates kNotNormal = Qt::WindowMaximized | Qt::WindowFullScreen | Qt::WindowMinimized;
    if (applyingNormalSize_ || (windowState() & kNotNormal) || event->size() == normalSize_)
        return;
    previousNormalSize_ = normalSize_;
    normalSize_ = event->size();
}

void MainWindow::changeEvent(QEvent* event)
{
    QMainWindow::changeEvent(event);
    if (event->type() != QEvent::WindowStateChange || applyingNormalSize_)
        return;
    constexpr Qt::WindowStates kFilling = Qt::WindowMaximized | Qt::WindowFullScreen;
    const Qt::WindowStates oldState = static_cast<QWindowStateChangeEvent*>(event)->oldState();
    // Maximized by the window system: the resize that came just before this
    // (see normalSize_) was to the maximized size, not a normal one.
    if ((windowState() & kFilling) && !(oldState & kFilling) && normalSize_ == size() && previousNormalSize_.isValid())
        normalSize_ = previousNormalSize_;
}

void MainWindow::applyNormalSize()
{
    if (!normalSize_.isValid() || !(windowState() & (Qt::WindowMaximized | Qt::WindowFullScreen)))
        return;
    // A hidden window takes a resize as its normal geometry only while not
    // maximized — so step out of the state, resize, and step back in.
    const Qt::WindowStates states = windowState();
    applyingNormalSize_ = true;
    setWindowState(states & ~(Qt::WindowMaximized | Qt::WindowFullScreen));
    resize(normalSize_);
    setWindowState(states);
    applyingNormalSize_ = false;
}

void MainWindow::closeEvent(QCloseEvent* event)
{
    if (!reallyQuitting_ && settings_.closeMinimizesToTray()) {
        event->ignore();
        hideToTray();
        return;
    }
    if (reallyQuitAnnounced_) {
        // A second close while the quit it announced is still under way —
        // Qt's own Quit-event handling closes every window on the way out,
        // after ours already did, and the Quit item can be picked again
        // while that runs — must not start the backends going down a
        // second time.
        event->accept();
        return;
    }
    reallyQuitAnnounced_ = true;
    emit aboutToReallyQuit();
    event->accept();
}

bool MainWindow::eventFilter(QObject* watched, QEvent* event)
{
    if (event->type() == QEvent::Resize) {
        repositionTrackListBusyIndicator();
        if (watched == trackListContainer_) {
            for (PlaylistSheet* sheet : trackListContainer_->findChildren<PlaylistSheet*>(Qt::FindDirectChildrenOnly))
                sheet->setGeometry(trackListContainer_->rect());
        }
    }
    if (watched == sidebarView_->viewport()) {
        if (event->type() == QEvent::MouseMove) {
            updateSidebarHover(sidebarView_->indexAt(static_cast<QMouseEvent*>(event)->pos()));
        } else if (event->type() == QEvent::Leave) {
            updateSidebarHover(QModelIndex());
        }
        // The middle button looks at a row's picture, and does nothing else:
        // kept from the view, which would select the row.
        if (event->type() == QEvent::MouseButtonPress || event->type() == QEvent::MouseButtonRelease
            || event->type() == QEvent::MouseButtonDblClick) {
            auto* mouse = static_cast<QMouseEvent*>(event);
            if (mouse->button() == Qt::MiddleButton) {
                const QModelIndex index = sidebarView_->indexAt(mouse->position().toPoint());
                if (event->type() != QEvent::MouseButtonRelease)
                    sidebarPressed_ = index;
                else if (index.isValid() && index == sidebarPressed_)
                    showSidebarImage(index, mouse->globalPosition().toPoint());
                return true;
            }
        }
    }
    return QMainWindow::eventFilter(watched, event);
}

void MainWindow::updateSidebarHover(const QModelIndex& index)
{
    const QModelIndex previous = sidebarDelegate_->hoveredIndex();
    if (previous == index)
        return;
    sidebarDelegate_->setHoveredIndex(index);
    // Full row width, not just visualRect() — NavItemDelegate now paints
    // hover/selected backgrounds across the whole row (indentation/branch
    // area included), so invalidating only the narrow item-column rect
    // would leave that left strip stale.
    const auto fullRowRect = [this](const QModelIndex& idx) {
        const QRect item = sidebarView_->visualRect(idx);
        return QRect(0, item.top(), sidebarView_->viewport()->width(), item.height());
    };
    if (previous.isValid())
        sidebarView_->viewport()->update(fullRowRect(previous));
    if (index.isValid())
        sidebarView_->viewport()->update(fullRowRect(index));
}

void MainWindow::repositionTrackListBusyIndicator()
{
    trackListBusyIndicator_->setGeometry(trackListView_->x(), trackListView_->y(), trackListView_->width(), 4);
}

void MainWindow::saveSplitFractions()
{
    if (pendingSidebarFraction_)
        settings_.setSidebarFraction(*pendingSidebarFraction_);
    if (pendingHeroPanelFraction_)
        settings_.setHeroPanelFraction(*pendingHeroPanelFraction_);
    pendingSidebarFraction_.reset();
    pendingHeroPanelFraction_.reset();
}

void MainWindow::setTrackListVisible(bool visible)
{
    // The hero share is read back from the settings below.
    splitSave_->flush();
    trackListPane_->setVisible(visible);
    if (visible) {
        // Restore the persisted hero share of the splitter. Correct whether
        // this is the very first show or a restore right after a My Wave
        // collapse.
        contentSplitter_->setSizes(splitSizes(settings_.heroPanelFraction()));
    } else {
        // Collapse: hand the whole splitter width to heroPanel_ — the
        // radioStation (My Wave) case, where there's no track list at all.
        contentSplitter_->setSizes({ contentSplitter_->width(), 0 });
    }
    // Unlike the old QVBoxLayout::setStretchFactor()-based version of this
    // method (which needed an explicit activate() to force a pending
    // LayoutRequest through synchronously — see the equivalent comment in
    // git history), QSplitter::setSizes() resizes its children directly
    // and immediately, not via a deferred layout pass — every caller here
    // still calls this before HeroPanel::setPlaylist()/setNowPlaying(),
    // which read heroPanel_'s size() to decide how large a generated
    // cover/overlay to render (see GeneratedCoverArt.h), and that already
    // sees the post-setSizes() size with no extra step needed.
}

void MainWindow::applyReveal(BrowseEntry* entry, PlaylistSheet* sheet)
{
    if (!pendingReveal_ || entry->sourceId() != pendingReveal_->first)
        return;
    TrackListModel* model = sheet->trackModel();
    for (int row = 0; row < model->rowCount(); ++row) {
        if (model->trackAt(row).id != pendingReveal_->second)
            continue;
        QModelIndex index = model->index(row, 0);
        if (const auto* proxy = qobject_cast<const QAbstractProxyModel*>(sheet->trackView()->model()))
            index = proxy->mapFromSource(index);
        sheet->trackView()->setCurrentIndex(index);
        sheet->trackView()->scrollTo(index, QAbstractItemView::PositionAtCenter);
        pendingReveal_.reset();
        return;
    }
    // Not there yet: the rows come in a few batches; gone with the page.
    if (!entry->isLoading())
        pendingReveal_.reset();
}

} // namespace Ui
