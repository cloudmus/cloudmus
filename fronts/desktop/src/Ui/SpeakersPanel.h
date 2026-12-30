#pragma once

#include "PopupPanel.h"

namespace ViewModel {
class RemoteControl;
}

namespace Ui {

// The speakers, popped up from the player's button: this device and all the
// guests playing along, placed and adjusted in one go. Its corner button leads to the web
// remote's settings, with the code to join by and the switches.
class SpeakersPanel : public PopupPanel {
    Q_OBJECT

public:
    explicit SpeakersPanel(ViewModel::RemoteControl& remote, QWidget* parent = nullptr);

signals:
    // Pressed, and the panel is gone.
    void settingsRequested();

protected:
    void closed() override;

private:
    // To the size of what it holds now.
    void fit();

    ViewModel::RemoteControl& remote_;
    bool toSettings_ = false;
};

} // namespace Ui
