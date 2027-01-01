#pragma once

#include <QList>
#include <QObject>
#include <QPointer>

#include <optional>

namespace App {
class Analytics;
}
namespace ViewModel {
class HighlightsScreen;
class UpdateScreen;
}

namespace Ui {

class UpdateDialog;
class WhatsNewDialog;
class WindowHost;

// Turns ViewModel::UpdateScreen's answers into dialogs: an update found
// opens Ui::UpdateDialog, and a manual check also says when there's
// nothing new or the check failed. An update found while the window is
// hidden in the tray waits for the window to show, rather than popping up
// on its own over the desktop.
//
// And ViewModel::HighlightsScreen's: What's New opens Ui::WhatsNewDialog.
// The two are never up together: the one that's first is finished, and then
// the other comes.
class UpdateFlow : public QObject {
    Q_OBJECT

public:
    UpdateFlow(ViewModel::UpdateScreen& screen, ViewModel::HighlightsScreen& highlights, WindowHost& windowHost,
        App::Analytics& analytics, QObject* parent = nullptr);

    // A while after startup, so as not to compete with it — and not for a
    // dev build at all (see Update::UpdateChecker::isDevBuild()).
    void checkAtStartup();
    // What's new after an update, once: when the window is up (when it's
    // shown, if it's hidden in the tray). `newInstall`: the introduction
    // opened by itself in this launch.
    void showWhatsNewAfterUpdate(bool newInstall);

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    enum class Kind {
        Offer,
        WhatsNew,
    };

    void offer(bool manual);
    void whatsNewOpened();
    void startAfterUpdate();
    // A dialog waits its turn; then the first of those waiting is shown.
    void request(Kind kind);
    void showWaiting();
    void showOffer();
    void showWhatsNew();
    void watchWindow();

    ViewModel::UpdateScreen& screen_;
    ViewModel::HighlightsScreen& highlights_;
    WindowHost& windowHost_;
    App::Analytics& analytics_;
    QPointer<UpdateDialog> dialog_;
    QPointer<WhatsNewDialog> whatsNew_;
    // In the order they were asked for.
    QList<Kind> waiting_;
    // The offer is one the user asked for: no waiting for the window.
    bool manualOffer_ = false;
    // A new window starts its dialog on the page the old one's was.
    int offerPage_ = 0;
    int whatsNewPage_ = 0;
    // showWhatsNewAfterUpdate() waits for the window.
    std::optional<bool> afterUpdateNewInstall_;
};

} // namespace Ui
