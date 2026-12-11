#pragma once

#include "Settings/Page.h"

class QCheckBox;
class QSpinBox;

namespace Config {
class Settings;
}
namespace ViewModel {
class Preload;
}

namespace Ui::Settings {

// What playback does on start, and how far ahead tracks are downloaded (as
// ViewModel::Preload shows it).
class PlaybackPage : public Page {
    Q_OBJECT

public:
    PlaybackPage(Config::Settings& settings, ViewModel::Preload& preload, QObject* parent = nullptr);

    QString id() const override { return QStringLiteral("playback"); }
    QString title() const override;
    QString iconName() const override { return QStringLiteral("play_arrow"); }
    int estimatedHeight() const override { return 140; }

    QWidget* createWidget(QWidget* parent) override;
    bool isDirty() const override;
    Rpc::Task<bool> apply() override;

private:
    Config::Settings& settings_;
    ViewModel::Preload& preload_;
    QCheckBox* resumePlaybackCheck_ = nullptr;
    QSpinBox* playlistSpin_ = nullptr;
    QSpinBox* radioSpin_ = nullptr;
};

} // namespace Ui::Settings
