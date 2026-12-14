#include "Settings/StartupPage.h"

#include <QCheckBox>
#include <QComboBox>
#include <QHBoxLayout>
#include <QVBoxLayout>

#include "Autostart.h"
#include "Settings.h"
#include "Settings/PageWidgets.h"
#include "Spacing.h"
#include "Tokens.h"
#include "TrayIcon.h"
#ifdef Q_OS_MACOS
#include "DockTile.h"
#endif

namespace Ui::Settings {

StartupPage::StartupPage(Config::Settings& settings, QObject* parent)
    : Page(parent)
    , settings_(settings)
{
}

QString StartupPage::title() const { return tr("Startup and tray"); }

QWidget* StartupPage::createWidget(QWidget* parent)
{
    auto* widget = new QWidget(parent);

    launchAtLogin_ = Integration::Autostart::isEnabled();
    launchAtLoginCheck_ = makeCheck(this, widget, tr("Launch CloudMus when you log in"), launchAtLogin_);
    startHiddenCheck_
        = makeCheck(this, widget, tr("Start hidden in the tray"), settings_.startHiddenAtLogin());
    startHiddenCheck_->setEnabled(launchAtLogin_);
    connect(launchAtLoginCheck_, &QCheckBox::toggled, startHiddenCheck_, &QCheckBox::setEnabled);
    closeToTrayCheck_ = makeCheck(this, widget, tr("Closing the window minimizes to the tray instead of quitting"),
        settings_.closeMinimizesToTray());
    trayClickShowsWindowCheck_
        = makeCheck(this, widget, tr("Clicking the menu bar icon shows the window (right-click opens the menu)"),
            settings_.trayClickShowsWindow());
    dockShowsCoverCheck_ = makeCheck(
        this, widget, tr("Show the playing track's cover on the Dock icon"), settings_.dockShowsCover());
#ifndef Q_OS_MACOS
    // Elsewhere a click on the tray icon always shows the window, and
    // there is no Dock.
    trayClickShowsWindowCheck_->hide();
    dockShowsCoverCheck_->hide();
#endif

    // "Start hidden" only applies to a login launch — indented under it.
    auto* startHiddenRow = new QHBoxLayout;
    startHiddenRow->setContentsMargins(Theme::Spacing::space5, 0, 0, 0);
    startHiddenRow->addWidget(startHiddenCheck_);

    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space2);
    layout->addWidget(launchAtLoginCheck_);
    layout->addLayout(startHiddenRow);
    layout->addWidget(closeToTrayCheck_);
    layout->addWidget(trayClickShowsWindowCheck_);
    layout->addWidget(dockShowsCoverCheck_);
    layout->addSpacing(Theme::Spacing::space3);

    using TrayPanel = Config::Settings::TrayPanel;
    trayPanelCombo_ = addComboRow(layout, widget, tr("Tray icon for"));
    trayPanelCombo_->addItem(tr("Auto"), int(TrayPanel::Auto));
    // Named for the panel, not the glyph: that's what the user sees.
    trayPanelCombo_->addItem(tr("Light panel"), int(TrayPanel::Light));
    trayPanelCombo_->addItem(tr("Dark panel"), int(TrayPanel::Dark));
    trayPanelCombo_->setCurrentIndex(trayPanelCombo_->findData(int(settings_.trayPanel())));
    trayPanelCombo_->setToolTip(tr("Pick the panel's color if the icon is hard to see."));
    connect(trayPanelCombo_, &QComboBox::currentIndexChanged, this, &Page::dirtyChanged);
    return widget;
}

bool StartupPage::isDirty() const
{
    return launchAtLoginCheck_
        && (launchAtLoginCheck_->isChecked() != launchAtLogin_
            || startHiddenCheck_->isChecked() != settings_.startHiddenAtLogin()
            || closeToTrayCheck_->isChecked() != settings_.closeMinimizesToTray()
            || trayClickShowsWindowCheck_->isChecked() != settings_.trayClickShowsWindow()
            || dockShowsCoverCheck_->isChecked() != settings_.dockShowsCover()
            || trayPanelCombo_->currentData().toInt() != int(settings_.trayPanel()));
}

Rpc::Task<bool> StartupPage::apply()
{
    if (!launchAtLoginCheck_)
        co_return true;
    if (launchAtLoginCheck_->isChecked() != launchAtLogin_
        && Integration::Autostart::setEnabled(launchAtLoginCheck_->isChecked()))
        launchAtLogin_ = launchAtLoginCheck_->isChecked();
    settings_.setStartHiddenAtLogin(startHiddenCheck_->isChecked());
    settings_.setCloseMinimizesToTray(closeToTrayCheck_->isChecked());
    settings_.setTrayClickShowsWindow(trayClickShowsWindowCheck_->isChecked());
    Integration::TrayIcon::setClickShowsWindow(trayClickShowsWindowCheck_->isChecked());
    settings_.setDockShowsCover(dockShowsCoverCheck_->isChecked());
#ifdef Q_OS_MACOS
    Integration::DockTile::setShowsCover(dockShowsCoverCheck_->isChecked());
#endif
    const auto trayPanel = Config::Settings::TrayPanel(trayPanelCombo_->currentData().toInt());
    if (trayPanel != settings_.trayPanel()) {
        settings_.setTrayPanel(trayPanel);
        applyTrayPanel(trayPanel);
    }
    co_return true;
}

void StartupPage::applyTrayPanel(Config::Settings::TrayPanel panel)
{
    using TrayPanel = Config::Settings::TrayPanel;
    if (panel == TrayPanel::Auto)
        Theme::setTrayPanelOverride(std::nullopt);
    else
        Theme::setTrayPanelOverride(panel == TrayPanel::Dark ? Theme::Mode::Dark : Theme::Mode::Light);
}

} // namespace Ui::Settings
