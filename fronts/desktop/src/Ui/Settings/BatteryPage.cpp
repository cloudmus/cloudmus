#include "Settings/BatteryPage.h"

#include <QComboBox>
#include <QHBoxLayout>
#include <QLabel>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

#include <algorithm>

#include "PowerSaver.h"
#include "Spacing.h"
#include "SystemPowerSaver.h"
#include "Typography.h"

namespace Ui::Settings {

BatteryPage::BatteryPage(Config::Settings& settings, QObject* parent)
    : Page(parent)
    , settings_(settings)
{
    connect(&App::PowerSaver::instance(), &App::PowerSaver::changed, this, &BatteryPage::updateStatus);
    connect(&Integration::SystemPowerSaver::instance(), &Integration::SystemPowerSaver::changed, this,
        &BatteryPage::updateStatus);
}

QString BatteryPage::title() const { return tr("Battery saver"); }

QWidget* BatteryPage::createWidget(QWidget* parent)
{
    auto* widget = new QWidget(parent);
    auto* layout = new QVBoxLayout(widget);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->setSpacing(Theme::Spacing::space2);
    const auto combo = [&](const QString& label) {
        auto* row = new QHBoxLayout;
        row->setSpacing(Theme::Spacing::space3);
        auto* text = new QLabel(label, widget);
        text->setFont(Theme::font(Theme::TextStyle::Body));
        auto* field = new QComboBox(widget);
        field->setFont(Theme::font(Theme::TextStyle::Body));
        field->setItemDelegate(new QStyledItemDelegate(field));
        row->addWidget(text);
        row->addWidget(field);
        row->addStretch();
        layout->addLayout(row);
        return field;
    };
    mode_ = combo(tr("Mode"));
    using Mode = Config::Settings::PowerSaverMode;
    mode_->addItem(tr("Off"), int(Mode::Off));
    mode_->addItem(tr("On"), int(Mode::On));
    mode_->addItem(tr("Auto"), int(Mode::Auto));
    mode_->setCurrentIndex(mode_->findData(int(settings_.powerSaverMode())));
    fps_ = combo(tr("Slowed animations"));
    // The usual rates, and whatever else the config file says.
    QList<int> rates = App::PowerSaver::fpsChoices();
    if (!rates.contains(settings_.ambientFps())) {
        rates.append(settings_.ambientFps());
        std::sort(rates.begin(), rates.end());
    }
    for (int fps : rates)
        fps_->addItem(tr("%1 FPS").arg(fps), fps);
    fps_->setCurrentIndex(fps_->findData(settings_.ambientFps()));
    status_ = new QLabel(widget);
    status_->setWordWrap(true);
    status_->setProperty("hint", true);
    status_->setFont(Theme::font(Theme::TextStyle::BodySecondary));
    layout->addWidget(status_);
    // Only now, with both boxes filled: the dialog answers dirtyChanged by
    // asking isDirty(), which reads them both.
    connect(mode_.data(), &QComboBox::currentIndexChanged, this, &Page::dirtyChanged);
    connect(fps_.data(), &QComboBox::currentIndexChanged, this, &Page::dirtyChanged);
    connect(mode_.data(), &QComboBox::currentIndexChanged, this, &BatteryPage::updateStatus);
    updateStatus();
    return widget;
}

void BatteryPage::updateStatus()
{
    if (!status_ || !mode_)
        return;
    const auto& system = Integration::SystemPowerSaver::instance();
    const bool automatic = mode_->currentData().toInt() == int(Config::Settings::PowerSaverMode::Auto);
    status_->setVisible(automatic || !system.supported());
    if (!system.supported())
        status_->setText(tr("This system doesn't report its power saving mode."));
    else
        status_->setText(system.saving() ? tr("Your system is saving power now, so the saver is on.")
                                         : tr("Your system isn't saving power now, so the saver is off."));
}

bool BatteryPage::isDirty() const
{
    return mode_ && fps_
        && (mode_->currentData().toInt() != int(settings_.powerSaverMode())
            || fps_->currentData().toInt() != settings_.ambientFps());
}

Rpc::Task<bool> BatteryPage::apply()
{
    if (!mode_ || !fps_)
        co_return true;
    const auto mode = Config::Settings::PowerSaverMode(mode_->currentData().toInt());
    settings_.setPowerSaverMode(mode);
    settings_.setAmbientFps(fps_->currentData().toInt());
    auto& saver = App::PowerSaver::instance();
    saver.setMode(saverMode(mode));
    saver.setFps(settings_.ambientFps());
    co_return true;
}

App::PowerSaver::Mode BatteryPage::saverMode(Config::Settings::PowerSaverMode mode)
{
    switch (mode) {
        case Config::Settings::PowerSaverMode::Off:
            return App::PowerSaver::Mode::Off;
        case Config::Settings::PowerSaverMode::On:
            return App::PowerSaver::Mode::On;
        case Config::Settings::PowerSaverMode::Auto:
            return App::PowerSaver::Mode::Auto;
    }
    return App::PowerSaver::Mode::Auto;
}

} // namespace Ui::Settings
