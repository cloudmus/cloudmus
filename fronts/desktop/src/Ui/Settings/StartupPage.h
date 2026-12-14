#pragma once

#include "Settings.h"
#include "Settings/Page.h"

class QCheckBox;
class QComboBox;

namespace Ui::Settings {

// How the app starts, hides and shows up in the tray (and on the macOS Dock).
class StartupPage : public Page {
    Q_OBJECT

public:
    explicit StartupPage(Config::Settings& settings, QObject* parent = nullptr);

    QString id() const override { return QStringLiteral("startup"); }
    QString title() const override;
    QString iconName() const override { return QStringLiteral("computer"); }
    int estimatedHeight() const override { return 130; }

    QWidget* createWidget(QWidget* parent) override;
    bool isDirty() const override;
    Rpc::Task<bool> apply() override;

    // Makes the tray icon suit `panel` (Theme::setTrayPanelOverride()): at
    // startup, and on applying this page.
    static void applyTrayPanel(Config::Settings::TrayPanel panel);

private:
    Config::Settings& settings_;
    QCheckBox* launchAtLoginCheck_ = nullptr;
    QCheckBox* startHiddenCheck_ = nullptr;
    QCheckBox* closeToTrayCheck_ = nullptr;
    QCheckBox* trayClickShowsWindowCheck_ = nullptr;
    QCheckBox* dockShowsCoverCheck_ = nullptr;
    QComboBox* trayPanelCombo_ = nullptr;
    // What launchAtLoginCheck_ started from / was last applied as — the
    // autostart entry lives outside Config::Settings, so isDirty() would
    // otherwise re-read the file every time it's asked.
    bool launchAtLogin_ = false;
};

} // namespace Ui::Settings
