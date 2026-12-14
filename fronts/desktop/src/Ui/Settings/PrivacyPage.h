#pragma once

#include "Settings/Page.h"

class QCheckBox;

namespace Config {
class Settings;
}
namespace App {
class Analytics;
}

namespace Ui::Settings {

// What the app may send out about itself.
class PrivacyPage : public Page {
    Q_OBJECT

public:
    PrivacyPage(Config::Settings& settings, App::Analytics& analytics, QObject* parent = nullptr);

    QString id() const override { return QStringLiteral("privacy"); }
    QString title() const override;
    QString iconName() const override { return QStringLiteral("visibility_off"); }
    int estimatedHeight() const override { return 55; }

    QWidget* createWidget(QWidget* parent) override;
    bool isDirty() const override;
    Rpc::Task<bool> apply() override;

private:
    Config::Settings& settings_;
    App::Analytics& analytics_;
    QCheckBox* analyticsCheck_ = nullptr;
    QCheckBox* crashReportsCheck_ = nullptr;
};

} // namespace Ui::Settings
