#include "SettingsDialog.h"

#include <algorithm>

#include <QCursor>
#include <QDialogButtonBox>
#include <QHBoxLayout>
#include <QListView>
#include <QMouseEvent>
#include <QPushButton>
#include <QScrollBar>
#include <QStandardItemModel>
#include <QVBoxLayout>

#include "Debounce.h"
#include "DesktopEnvironment.h"
#include "DialogButtons.h"
#include "NavItemDelegate.h"
#include "OverlayScrollBar.h"
#include "ScrollEdgeFade.h"
#include "Settings.h"
#include "Settings/BatteryPage.h"
#include "Settings/CachingPage.h"
#include "Settings/DownloadsPage.h"
#include "Settings/HotkeysPage.h"
#include "Settings/InterfacePage.h"
#include "Settings/NetworkPage.h"
#include "Settings/PageStack.h"
#include "Settings/PlaybackPage.h"
#include "Settings/PrivacyPage.h"
#include "Settings/RemotePage.h"
#include "Settings/SourcePage.h"
#include "Settings/StartupPage.h"
#include "SidebarModel.h"
#include "SmoothScroller.h"
#include "SourceManager.h"
#include "Spacing.h"
#include "TabOrder.h"
#include "ToastNotifier.h"
#include "Tokens.h"
#include "Typography.h"

namespace Ui {

namespace {
constexpr int kSidebarWidth = 200;
// As far as it widens for a long title; one longer still is elided.
constexpr int kSidebarMaxWidth = 240;
// What a row takes besides its title (NavItemDelegate): the icon and the gaps.
constexpr int kSidebarRowExtra = 16 + Theme::Spacing::space2 * 3 + 2;
// Wide enough for the longest translations of the shortcuts' table.
constexpr int kOpenWidth = 960;
// Long enough that a burst of edits (typing in a line edit, stepping a
// spinbox) and a source restart it would cause don't land on every
// keystroke, short enough that a change still feels saved as you make
// it — the user can't undo a save.
constexpr int kApplyDebounceMs = 500;
// A sidebar row's index into pages_ — rows and pages differ once section
// headings are in (see addPage()). Past ViewModel::SidebarModel's own roles.
constexpr int kPageIndexRole = Qt::UserRole + 100;
} // namespace

SettingsDialog::ApplyMode SettingsDialog::platformApplyMode()
{
#if defined(Q_OS_MACOS)
    return ApplyMode::Instant;
#elif defined(Q_OS_WIN)
    return ApplyMode::Buttons;
#else
    return Integration::isGnomeDesktop() ? ApplyMode::Instant : ApplyMode::Buttons;
#endif
}

SettingsDialog::SettingsDialog(Config::Settings& settings, App::Analytics& analytics, Rpc::SourceManager& sourceManager,
    ViewModel::Downloads& downloads, ViewModel::Preload& preload, ViewModel::Caching& caching,
    Hotkeys::Registry& hotkeys, ViewModel::RemoteControl& remoteControl, QWidget* parent, const QString& openAt,
    ApplyMode applyMode)
    : QDialog(parent)
    , settings_(settings)
    , sourceManager_(sourceManager)
    , sourceSettings_(sourceManager, settings)
{
    setWindowTitle(tr("Settings"));
    setProperty("themed", true); // see StyleSheet.cpp's dialogsBlock() for why
    setProperty("themedControls", true);
    setMinimumSize(640, 420);
    if (!restoreGeometry(settings_.settingsDialogGeometry()))
        resize(kOpenWidth, 600);
    else if (width() < kOpenWidth) // saved before the dialog grew
        resize(kOpenWidth, height());

    // --- sidebar
    sidebarModel_ = new QStandardItemModel(this);
    sidebarView_ = new QListView(this);
    sidebarView_->setObjectName(QStringLiteral("settingsSidebar")); // see StyleSheet.cpp's settingsBlock()
    sidebarView_->setModel(sidebarModel_);
    sidebarDelegate_ = new NavItemDelegate(sidebarView_);
    sidebarView_->setItemDelegate(sidebarDelegate_);
    sidebarView_->setEditTriggers(QAbstractItemView::NoEditTriggers);
    sidebarView_->setSelectionMode(QAbstractItemView::SingleSelection);
    sidebarView_->setVerticalScrollMode(QAbstractItemView::ScrollPerPixel);
    sidebarView_->setFixedWidth(kSidebarWidth);
    SmoothScroller::attach(sidebarView_);
    // Before OverlayScrollBar::attach — see ScrollEdgeFade's class doc.
    ScrollEdgeFade::attach(sidebarView_, [] { return Theme::palette().surface100; });
    OverlayScrollBar::attach(sidebarView_);
    // Hover driven from real mouse moves and scrolling, as in MainWindow's
    // sidebar — see NavItemDelegate's class doc for why not State_MouseOver.
    sidebarView_->viewport()->setMouseTracking(true);
    sidebarView_->viewport()->installEventFilter(this);
    connect(sidebarView_->verticalScrollBar(), &QScrollBar::valueChanged, sidebarView_, [this]() {
        const QPoint viewportPos = sidebarView_->viewport()->mapFromGlobal(QCursor::pos());
        const bool inside = sidebarView_->viewport()->rect().contains(viewportPos);
        updateSidebarHover(inside ? sidebarView_->indexAt(viewportPos) : QModelIndex());
    });

    // --- pages
    pageStack_ = new Settings::PageStack(this);
    // Over the settings column, not the sidebar.
    toastNotifier_ = new ToastNotifier(pageStack_);
    // The pages' changes, applied once they've gone quiet — not on every
    // keystroke (see kApplyDebounceMs). A change that lands while a pass
    // is applying is picked up by that pass's own re-run, not here.
    if (applyMode == ApplyMode::Instant) {
        applyDebounce_ = new Timing::Debounce(
            kApplyDebounceMs,
            [this]() {
                if (applying_) {
                    applyAgain_ = true;
                    return;
                }
                applyAllAsync().detach();
            },
            this);
    }
    // From the most to the least significant — the mobile front's order too.
    addPage(new Settings::InterfacePage(settings_, this));
    addPage(new Settings::PlaybackPage(settings_, preload, this));
    addPage(new Settings::StartupPage(settings_, this));
    addPage(new Settings::HotkeysPage(hotkeys, this));
    addPage(new Settings::DownloadsPage(settings_, downloads, this));
    addPage(new Settings::CachingPage(caching, this));
    // Ahead of the sources: applied first, so a proxy added and picked by
    // a source in the same apply exists by the time the source saves it.
    auto* network = new Settings::NetworkPage(settings_, sourceSettings_, *toastNotifier_, restarts_,
        applyMode == ApplyMode::Instant, this);
    addPage(network);
    addPage(new Settings::RemotePage(remoteControl, this));
    addPage(new Settings::BatteryPage(settings_, this));
    addPage(new Settings::PrivacyPage(settings_, analytics, this));
    for (const Rpc::BackendManifest& manifest : sourceManager.manifests()) {
        auto* page = new Settings::SourcePage(
            settings_, sourceManager, sourceSettings_, *toastNotifier_, restarts_, manifest, this);
        connect(network, &Settings::NetworkPage::draftChanged, page,
            [page, network]() { page->setProxyChoices(network->saveable()); });
        addPage(page);
    }

    // currentChanged, not clicked: arrow keys in the sidebar jump too.
    connect(
        sidebarView_->selectionModel(), &QItemSelectionModel::currentChanged, this, [this](const QModelIndex& current) {
            if (!syncingSidebar_ && current.isValid())
                pageStack_->scrollToPage(current.data(kPageIndexRole).toInt());
        });
    // Also on a click of the row that's already current: its section may
    // be only partly in view.
    connect(sidebarView_, &QListView::clicked, this,
        [this](const QModelIndex& index) { pageStack_->scrollToPage(index.data(kPageIndexRole).toInt()); });
    connect(pageStack_, &Settings::PageStack::currentPageChanged, this, [this](int index) {
        syncingSidebar_ = true;
        sidebarView_->setCurrentIndex(sidebarModel_->index(sidebarRowForPage_[index], 0));
        syncingSidebar_ = false;
    });

    if (applyMode == ApplyMode::Buttons) {
        buttons_
            = new QDialogButtonBox(QDialogButtonBox::Ok | QDialogButtonBox::Apply | QDialogButtonBox::Cancel, this);
        styleDialogButton(buttons_->button(QDialogButtonBox::Ok), "primary");
        styleDialogButton(buttons_->button(QDialogButtonBox::Apply), "secondary");
        styleDialogButton(buttons_->button(QDialogButtonBox::Cancel), "secondary");
        connect(buttons_->button(QDialogButtonBox::Apply), &QPushButton::clicked, this,
            [this]() { applyAllAsync().detach(); });
        connect(buttons_, &QDialogButtonBox::accepted, this, [this]() { acceptAsync().detach(); });
        connect(buttons_, &QDialogButtonBox::rejected, this, &QDialog::reject);
        updateApplyButton();
    }

    auto* body = new QHBoxLayout;
    body->setContentsMargins(0, 0, 0, 0);
    body->setSpacing(0);
    body->addWidget(sidebarView_);
    body->addWidget(pageStack_, 1);

    auto* root = new QVBoxLayout(this);
    root->setContentsMargins(0, 0, 0, 0);
    root->setSpacing(0);
    root->addLayout(body, 1);
    if (buttons_ != nullptr) {
        auto* buttonRow = new QHBoxLayout;
        buttonRow->setContentsMargins(
            Theme::Spacing::space4, Theme::Spacing::space3, Theme::Spacing::space4, Theme::Spacing::space3);
        buttonRow->addWidget(buttons_);
        root->addLayout(buttonRow);
    }

    // Pages are built lazily and their forms load later, all after the
    // buttons: the chain is re-run whenever the column's content changes.
    // Sidebar, the pages' widgets in order, then the buttons.
    const auto chainTabs = [this]() {
        QWidget* last = chainTabOrderAfter(sidebarView_, pageStack_);
        if (buttons_ != nullptr)
            chainTabOrderAfter(last, buttons_);
    };
    connect(pageStack_, &Settings::PageStack::contentChanged, this, chainTabs);
    chainTabs();

    int openIndex = 0;
    for (int i = 0; i < int(pages_.size()); ++i) {
        if (pages_[i]->id() == openAt)
            openIndex = i;
    }
    pageStack_->scrollToPage(openIndex, false);
}

void SettingsDialog::addPage(Settings::Page* page)
{
    // A heading row ahead of the first page of each section. Not a page
    // itself: no page index, and neither selectable nor focusable, so
    // clicks and arrow keys pass over it.
    const QString section = page->sidebarSection();
    if (!section.isEmpty() && section != lastSidebarSection_) {
        auto* heading = new QStandardItem(section.toUpper());
        heading->setData(int(ViewModel::SidebarModel::Kind::PlaylistsHeader), ViewModel::SidebarModel::KindRole);
        heading->setFlags(Qt::NoItemFlags);
        sidebarModel_->appendRow(heading);
    }
    lastSidebarSection_ = section;

    sidebarRowForPage_.push_back(sidebarModel_->rowCount());
    auto* item = new QStandardItem(page->title());
    item->setData(int(ViewModel::SidebarModel::Kind::Playlist), ViewModel::SidebarModel::KindRole);
    item->setData(page->iconName(), ViewModel::SidebarModel::ThemeIconRole);
    item->setData(page->iconPath(), ViewModel::SidebarModel::SourceIconPathRole);
    item->setData(int(pages_.size()), kPageIndexRole);
    sidebarModel_->appendRow(item);
    // A selected title is the widest.
    QFont font = Theme::font(Theme::TextStyle::Body);
    font.setWeight(QFont::DemiBold);
    const int wanted = QFontMetrics(font).horizontalAdvance(item->text()) + kSidebarRowExtra;
    sidebarView_->setFixedWidth(qMax(sidebarView_->minimumWidth(), qBound(kSidebarWidth, wanted, kSidebarMaxWidth)));

    pages_.push_back(page);
    pageStack_->addPage(page);

    if (applyDebounce_ != nullptr)
        connect(page, &Settings::Page::dirtyChanged, applyDebounce_, &Timing::Debounce::trigger);
    else
        connect(page, &Settings::Page::dirtyChanged, this, &SettingsDialog::updateApplyButton);
}

Rpc::Task<bool> SettingsDialog::applyAllAsync()
{
    // The pages' widgets, and this coroutine's `this`, stay alive for as
    // long as this runs: closing waits for it or is refused (see done()).
    applying_ = true;
    if (buttons_ != nullptr)
        buttons_->setEnabled(false);
    bool ok = true;
    // A change that arrived while a pass ran gets a pass of its own —
    // the flag is set by the debounced apply, never a timer of ours.
    while (true) {
        for (Settings::Page* page : pages_) {
            // Refused: the page stays dirty and shows why, to be retried
            // by the next pass.
            if (page->isDirty() && !co_await page->apply())
                ok = false;
        }
        // Once, for everything the pages changed about each source.
        for (const QString& sourceId : std::as_const(restarts_.sourceIds))
            sourceManager_.restart(sourceId);
        restarts_.sourceIds.clear();
        if (!applyAgain_)
            break;
        applyAgain_ = false;
    }
    applying_ = false;
    if (buttons_ != nullptr) {
        buttons_->setEnabled(true);
        updateApplyButton();
    }
    if (closing_)
        finishClose();
    co_return ok;
}

Rpc::Task<void> SettingsDialog::acceptAsync()
{
    // Refused somewhere: stay open, the page shows what and why.
    if (co_await applyAllAsync())
        accept();
}

void SettingsDialog::updateApplyButton()
{
    const bool dirty = std::any_of(pages_.begin(), pages_.end(), [](const Settings::Page* p) { return p->isDirty(); });
    buttons_->button(QDialogButtonBox::Apply)->setEnabled(dirty);
}

void SettingsDialog::done(int result)
{
    if (buttons_ != nullptr) {
        // Cancel, Esc and the X drop what wasn't applied.
        if (!applying_) {
            closeResult_ = result;
            finishClose();
        }
        return;
    }
    // Already on its way out: a second Esc (or the X after it) changes
    // nothing, and would re-enter the close path.
    if (closing_)
        return;
    closing_ = true;
    closeResult_ = result;
    if (applying_)
        return; // closes once the pass in flight settles
    if (applyDebounce_->isPending()) {
        // What only waits to coalesce applies now, early — and that
        // apply closes the dialog at its end.
        applyDebounce_->flush();
        return;
    }
    // Nothing dirty or in flight: nothing left to wait for.
    finishClose();
}

void SettingsDialog::finishClose()
{
    settings_.setSettingsDialogGeometry(saveGeometry());
    QDialog::done(closeResult_);
}

bool SettingsDialog::eventFilter(QObject* watched, QEvent* event)
{
    if (watched == sidebarView_->viewport()) {
        if (event->type() == QEvent::MouseMove)
            updateSidebarHover(sidebarView_->indexAt(static_cast<QMouseEvent*>(event)->pos()));
        else if (event->type() == QEvent::Leave)
            updateSidebarHover(QModelIndex());
    }
    return QDialog::eventFilter(watched, event);
}

void SettingsDialog::updateSidebarHover(const QModelIndex& index)
{
    const QModelIndex previous = sidebarDelegate_->hoveredIndex();
    if (previous == index)
        return;
    sidebarDelegate_->setHoveredIndex(index);
    if (previous.isValid())
        sidebarView_->viewport()->update(sidebarView_->visualRect(previous));
    if (index.isValid())
        sidebarView_->viewport()->update(sidebarView_->visualRect(index));
}

} // namespace Ui
