#pragma once

#include "PopupPanel.h"

class QCheckBox;
class QLabel;

namespace ViewModel {
class RemoteControl;
}

namespace Ui {

class SpeakerRoom;

// The speakers, popped up from the player's button: this device and all the
// guests playing along, placed and adjusted in one go. Until the owner lets
// guests play the sound it holds the switch for that instead. Its corner button
// leads to the web remote's settings, with the code to join by and the switches.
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
    void refresh();
    // To the size of what it holds now.
    void fit();

    ViewModel::RemoteControl& remote_;
    QCheckBox* allow_ = nullptr;
    QLabel* allowHint_ = nullptr;
    SpeakerRoom* room_ = nullptr;
    bool toSettings_ = false;
};

} // namespace Ui
