#pragma once

#include "Browse.h"
#include "BrowserSignIn.h"
#include "Core.h"
#include "CuePlayer.h"
#include "Dispatcher.h"
#include "Feed.h"
#include "HighlightsScreen.h"
#include "Introduction.h"
#include "Registry.h"
#include "StarPrompt.h"
#include "UpdateChecker.h"
#include "UpdateScreen.h"

namespace App {

// App::Core plus what only the desktop has: hotkeys and the sounds that
// answer them, updates of the app, signing in in a browser window, the prompt for a star, and the
// introduction at the first launch.
class DesktopCore : public Core {
    Q_OBJECT

public:
    explicit DesktopCore(QObject* parent = nullptr);

    ViewModel::Browse& browse() { return browse_; }
    Hotkeys::Registry& hotkeys() { return hotkeys_; }
    Hotkeys::Dispatcher& hotkeyDispatcher() { return hotkeyDispatcher_; }
    Update::UpdateChecker& updates() { return updates_; }
    ViewModel::UpdateScreen& updateScreen() { return updateScreen_; }
    Highlights::Feed& highlightsFeed() { return highlightsFeed_; }
    ViewModel::HighlightsScreen& highlightsScreen() { return highlightsScreen_; }
    SignIn::BrowserSignIn& browserSignIn() { return browserSignIn_; }
    StarPrompt& starPrompt() { return starPrompt_; }
    Introduction& introduction() { return introduction_; }

private:
    ViewModel::Browse browse_;
    Hotkeys::Registry hotkeys_;
    Hotkeys::Dispatcher hotkeyDispatcher_;
    Playback::CuePlayer cuePlayer_;
    Update::UpdateChecker updates_;
    Highlights::Feed highlightsFeed_;
    ViewModel::UpdateScreen updateScreen_;
    ViewModel::HighlightsScreen highlightsScreen_;
    SignIn::BrowserSignIn browserSignIn_;
    StarPrompt starPrompt_;
    Introduction introduction_;
};

} // namespace App
