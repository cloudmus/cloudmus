#pragma once

#include "Settings/Page.h"

class QLabel;
class QProgressBar;
class QSpinBox;

namespace ViewModel {
class Caching;
}

namespace Ui::Settings {

// The caches' room — tracks and covers, disk and memory — and how much of
// the disk is kept free: all of it ViewModel::Caching's; the page only
// shows and forwards.
class CachingPage : public Page {
    Q_OBJECT

public:
    explicit CachingPage(ViewModel::Caching& caching, QObject* parent = nullptr);

    QString id() const override { return QStringLiteral("caching"); }
    QString title() const override;
    QString iconName() const override { return QStringLiteral("folder"); }
    int estimatedHeight() const override { return 380; }

    QWidget* createWidget(QWidget* parent) override;
    bool isDirty() const override;
    Rpc::Task<bool> apply() override;

private:
    void updateTracksUsed();
    void updateCoversUsed();
    void updateFree();

    // The share of the cache past which its bar turns red, as on mobile.
    static constexpr double kNearlyFull = 0.9;

    ViewModel::Caching& caching_;
    QSpinBox* tracksSpin_ = nullptr;
    QSpinBox* reserveSpin_ = nullptr;
    QSpinBox* coversDiskSpin_ = nullptr;
    QSpinBox* coversMemorySpin_ = nullptr;
    QLabel* freeLabel_ = nullptr;
    QLabel* tracksUsedLabel_ = nullptr;
    QProgressBar* tracksUsedBar_ = nullptr;
    QLabel* coversUsedLabel_ = nullptr;
};

} // namespace Ui::Settings
