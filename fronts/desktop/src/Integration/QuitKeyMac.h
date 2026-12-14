#pragma once

namespace Ui {
class HoldToQuit;
}

// macOS only. Cmd+Q quits through a hold (Chrome-style) instead of the
// menu bar's own immediate Quit: AppKit runs the Quit menu item's key
// equivalent before any Qt shortcut could see the key, so the key events
// are taken earlier still — in an NSEvent local monitor, ahead of
// AppKit's key equivalent matching — and fed to Ui::HoldToQuit. The Quit
// item picked with the mouse still quits at once: only the key is taken.
namespace Integration {

class QuitKeyMac {
public:
    // Watches Cmd+Q for as long as this lives. `holdToQuit` must outlive
    // this object.
    explicit QuitKeyMac(Ui::HoldToQuit& holdToQuit);
    ~QuitKeyMac();

    QuitKeyMac(const QuitKeyMac&) = delete;
    QuitKeyMac& operator=(const QuitKeyMac&) = delete;

private:
    class Private;
    Private* d; // the NSEvent monitor and its state; lives in the .mm
};

} // namespace Integration
