#pragma once

#include <QPointer>

#include "PowerSaver.h"
#include "Settings.h"
#include "Settings/Page.h"

class QComboBox;
class QLabel;

namespace Ui::Settings {

class BatteryPage : public Page {
    Q_OBJECT
public:
    BatteryPage(Config::Settings& settings, QObject* parent = nullptr);
    QString id() const override { return QStringLiteral("battery"); }
    QString title() const override;
    QString iconName() const override { return QStringLiteral("battery_saver"); }
    QWidget* createWidget(QWidget* parent) override;
    bool isDirty() const override;
    Rpc::Task<bool> apply() override;
    static App::PowerSaver::Mode saverMode(Config::Settings::PowerSaverMode mode);

private:
    void updateStatus();
    Config::Settings& settings_;
    QPointer<QComboBox> mode_ = nullptr;
    QPointer<QComboBox> fps_ = nullptr;
    QPointer<QLabel> status_ = nullptr;
};

} // namespace Ui::Settings
