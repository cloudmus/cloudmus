#pragma once

#include "Settings/Page.h"

class QSpinBox;

namespace ViewModel {
class Preload;
}

namespace Ui::Settings {

// How far ahead tracks are downloaded, as ViewModel::Preload shows it; the
// page only shows and forwards.
class PreloadPage : public Page {
    Q_OBJECT

public:
    explicit PreloadPage(ViewModel::Preload& preload, QObject* parent = nullptr);

    QString id() const override { return QStringLiteral("preload"); }
    QString title() const override;
    QString iconName() const override { return QStringLiteral("playlist_play"); }
    int estimatedHeight() const override { return 160; }

    QWidget* createWidget(QWidget* parent) override;
    bool isDirty() const override;
    Rpc::Task<bool> apply() override;

private:
    ViewModel::Preload& preload_;
    QSpinBox* playlistSpin_ = nullptr;
    QSpinBox* radioSpin_ = nullptr;
};

} // namespace Ui::Settings
