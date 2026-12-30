#pragma once

#include "Settings.h"
#include "Settings/Page.h"

class QCheckBox;
class QComboBox;

namespace Ui::Settings {

// How the app looks and speaks: theme, language, glass, notifications.
class InterfacePage : public Page {
    Q_OBJECT

public:
    explicit InterfacePage(Config::Settings& settings, QObject* parent = nullptr);

    QString id() const override { return QStringLiteral("interface"); }
    QString title() const override;
    QString iconName() const override { return QStringLiteral("tune"); }
    int estimatedHeight() const override { return 160; }

    QWidget* createWidget(QWidget* parent) override;
    bool isDirty() const override;
    Rpc::Task<bool> apply() override;

    // Makes the look follow `scheme` (Theme::setModeOverride()): at
    // startup, and on applying this page.
    static void applyColorScheme(Config::Settings::ColorScheme scheme);

private:
    // The glass setting in effect: the user's choice, or the default.
    bool glassWanted() const;

    Config::Settings& settings_;
    QComboBox* colorSchemeCombo_ = nullptr;
    QComboBox* languageCombo_ = nullptr;
    QCheckBox* trackNotificationsCheck_ = nullptr;
    QCheckBox* holidayCheck_ = nullptr;
    QCheckBox* glassCheck_ = nullptr;
};

} // namespace Ui::Settings
