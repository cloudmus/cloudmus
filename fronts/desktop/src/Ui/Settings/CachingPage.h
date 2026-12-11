#pragma once

#include "Settings/Page.h"

class QGridLayout;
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
    int estimatedHeight() const override { return 180; }

    QWidget* createWidget(QWidget* parent) override;
    bool isDirty() const override;
    Rpc::Task<bool> apply() override;

private:
    // What shows how much of a disk limit is used.
    struct UsageRow {
        QLabel* used = nullptr;
        QProgressBar* bar = nullptr;
    };
    // Adds, beside the limit in `row`, how much is used and Clear, and a bar
    // under them. `clear` runs on the view model when Clear is pressed.
    UsageRow addUsage(QWidget* page, QGridLayout* grid, int row, void (ViewModel::Caching::*clear)());
    // Shows `bytes` and `fraction` (0..1) of a limit; the bar turns red
    // once it's nearly full.
    void showUsage(QLabel* used, QProgressBar* bar, qint64 bytes, double fraction);
    void updateTracksUsed();
    void updateCoversUsed();
    void updateFree();

    ViewModel::Caching& caching_;
    QSpinBox* tracksSpin_ = nullptr;
    QSpinBox* reserveSpin_ = nullptr;
    QSpinBox* coversDiskSpin_ = nullptr;
    QSpinBox* coversMemorySpin_ = nullptr;
    QLabel* freeLabel_ = nullptr;
    QLabel* tracksUsedLabel_ = nullptr;
    QProgressBar* tracksUsedBar_ = nullptr;
    QLabel* coversUsedLabel_ = nullptr;
    QProgressBar* coversUsedBar_ = nullptr;
};

} // namespace Ui::Settings
