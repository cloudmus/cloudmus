#pragma once

#include "SourceSettings.h"

#include <QDialog>
#include <QModelIndex>

#include "Coro.h"
#include "Settings/RestartRequests.h"

#include <vector>

class QListView;
class QStandardItemModel;

namespace Timing {
class Debounce;
}

namespace Config {
class Settings;
}
namespace App {
class Analytics;
}

namespace Rpc {
class AuthStates;
class SourceManager;
} // namespace Rpc
namespace ViewModel {
class Downloads;
class Preload;
}
namespace Hotkeys {
class Registry;
}

namespace Ui {

class NavItemDelegate;
class ToastNotifier;

namespace Settings {
class Page;
class PageStack;
} // namespace Settings

// Settings… from the hamburger menu: a sidebar of setting groups on the
// left, every group as one section of a single scrolling column on the
// right (Settings::PageStack — built lazily as it scrolls). Changes apply
// themselves once they've gone quiet (see kApplyDebounceMs); closing
// waits for what's still coalescing or applying, so nothing is lost on
// the way out. Hardware media keys work regardless via MPRIS (Linux) or
// SMTC (Windows), neither of which needs any UI here; the hotkeys of
// Hotkeys::Registry have their own page.
class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    // `openAt`: a Settings::Page::id() to show first instead of the top.
    SettingsDialog(Config::Settings& settings, App::Analytics& analytics, Rpc::SourceManager& sourceManager,
        Rpc::AuthStates& authStates, ViewModel::Downloads& downloads, ViewModel::Preload& preload,
        Hotkeys::Registry& hotkeys, QWidget* parent = nullptr, const QString& openAt = { });

    void done(int result) override;

    // The dialog's own toasts, for whatever happens while it's open — a
    // modal dialog would otherwise hide the main window's behind it.
    ToastNotifier* toastNotifier() const { return toastNotifier_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void addPage(Settings::Page* page);
    // Applies every dirty page in turn, then the sources to restart. A
    // page that refuses stays dirty, showing why — it's retried by the
    // next change to it. A change that arrived under a pass (applyAgain_)
    // gets the pass one more round before this returns.
    Rpc::Task<void> applyAllAsync();
    // Saves the geometry and closes for real: from done() directly, or
    // from applyAllAsync() once its last pass is through when a close
    // waited for it. Exactly one of the two runs.
    void finishClose();
    void updateSidebarHover(const QModelIndex& index);

    Config::Settings& settings_;
    Rpc::SourceManager& sourceManager_;
    ViewModel::SourceSettings sourceSettings_;
    Settings::RestartRequests restarts_;
    std::vector<Settings::Page*> pages_;
    // pages_[i]'s row in sidebarModel_.
    std::vector<int> sidebarRowForPage_;
    QString lastSidebarSection_;
    QListView* sidebarView_ = nullptr;
    QStandardItemModel* sidebarModel_ = nullptr;
    NavItemDelegate* sidebarDelegate_ = nullptr;
    Settings::PageStack* pageStack_ = nullptr;
    // Coalesces the pages' dirtyChanged into one applyAllAsync() — see
    // kApplyDebounceMs for the delay.
    Timing::Debounce* applyDebounce_ = nullptr;
    // A change arrived while a pass was applying: the pass runs once
    // more for it, rather than a second pass starting under it.
    bool applyAgain_ = false;
    // A pass is applying: dirtyChanged only sets applyAgain_, and a close
    // waits for the pass instead of losing what it hasn't saved yet.
    bool applying_ = false;
    // done() was called: the pass in flight (or started by the flush)
    // closes at its end; anything further done() gets is ignored.
    bool closing_ = false;
    int closeResult_ = 0;
    ToastNotifier* toastNotifier_ = nullptr;
    // Set while the sidebar's selection follows the column's scrolling, so
    // that doesn't bounce back as a jump request.
    bool syncingSidebar_ = false;
};

} // namespace Ui
