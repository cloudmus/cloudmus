#pragma once

#include <QList>
#include <QRect>
#include "PopupPanel.h"

class QPushButton;
class QScrollArea;
class QVariantAnimation;

namespace ViewModel {
class Downloads;
class NowPlaying;
} // namespace ViewModel

namespace Ui {

class AmbientTicker;

// The downloads panel, popped up from the toolbar's download button while
// downloads are under way (like a browser's): a row per download — its
// title, progress bar, and a cancel button while it's running — a
// playlist's with a second line for the track it's on; above them,
// "Save playing track". Closes like a menu (a click outside, Escape) and
// forgets the finished downloads once nothing is left running.
class DownloadsPanel : public PopupPanel {
    Q_OBJECT

public:
    DownloadsPanel(ViewModel::Downloads& downloads, ViewModel::NowPlaying& nowPlaying, QWidget* parent = nullptr);

protected:
    void closed() override;

private:
    void refresh();
    void applyRefresh();

    AmbientTicker* refreshTicker_ = nullptr;
    ViewModel::Downloads& downloads_;
    ViewModel::NowPlaying& nowPlaying_;
    QPushButton* saveCurrentButton_ = nullptr;
    QScrollArea* scroll_ = nullptr;
    QWidget* rows_ = nullptr;
};

} // namespace Ui
