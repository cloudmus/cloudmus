#pragma once

#include "SourceSettings.h"

#include <QDialog>
#include <QModelIndex>

#include "Coro.h"
#include "Settings/RestartRequests.h"

#include <vector>

class QDialogButtonBox;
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

namespace SignIn {
class BrowserSignIn;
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
// right (Settings::PageStack — built lazily as it scrolls). When changes
// are saved follows the platform (see ApplyMode). Hardware media keys work regardless via MPRIS (Linux) or
// SMTC (Windows), neither of which needs any UI here; the hotkeys of
// Hotkeys::Registry have their own page.
class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    enum class ApplyMode {
        // macOS and GNOME: no buttons, changes apply themselves once
        // they've gone quiet (see kApplyDebounceMs); closing waits for
        // what's still coalescing or applying, so nothing is lost.
        Instant,
        // Windows, KDE and the rest: Ok/Apply/Cancel below the pages.
        Buttons,
    };
    static ApplyMode platformApplyMode();

    // `openAt`: a Settings::Page::id() to show first instead of the top.
    SettingsDialog(Config::Settings& settings, App::Analytics& analytics, Rpc::SourceManager& sourceManager,
        Rpc::AuthStates& authStates, ViewModel::Downloads& downloads, ViewModel::Preload& preload,
        Hotkeys::Registry& hotkeys, QWidget* parent = nullptr, const QString& openAt = { },
        ApplyMode applyMode = platformApplyMode(), SignIn::BrowserSignIn* browserSignIn = nullptr);

    void done(int result) override;

    // The dialog's own toasts, for whatever happens while it's open — a
    // modal dialog would otherwise hide the main window's behind it.
    ToastNotifier* toastNotifier() const { return toastNotifier_; }

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    void addPage(Settings::Page* page);
    // Applies every dirty page in turn, then the sources to restart; false
    // if any page refused. It stays dirty, showing why — retried by the
    // next apply. A change that arrived under a pass (applyAgain_) gets
    // the pass one more round before this returns.
    Rpc::Task<bool> applyAllAsync();
    // Ok: closes only if everything was accepted.
    Rpc::Task<void> acceptAsync();
    void updateApplyButton();
    // Saves the geometry and closes for real: from done() directly, or
    // from applyAllAsync() once its last pass is through when a close
    // waited for it (ApplyMode::Instant). Exactly one of the two runs.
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
    // ApplyMode::Instant only (else null): coalesces the pages'
    // dirtyChanged into one applyAllAsync() — see kApplyDebounceMs.
    Timing::Debounce* applyDebounce_ = nullptr;
    // A change arrived while a pass was applying: the pass runs once
    // more for it, rather than a second pass starting under it.
    bool applyAgain_ = false;
    // ApplyMode::Buttons only (else null).
    QDialogButtonBox* buttons_ = nullptr;
    // A pass is applying. Instant: dirtyChanged only sets applyAgain_, and
    // a close waits for the pass instead of losing what it hasn't saved
    // yet. Buttons: they're disabled and the dialog doesn't close.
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
