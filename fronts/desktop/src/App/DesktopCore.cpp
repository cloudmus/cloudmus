#include "DesktopCore.h"

#include "Installer.h"
#include "RpcClient.h"

namespace App {

DesktopCore::DesktopCore(QObject* parent)
    : Core(parent)
    , browse_(sourceManager(), trackStates(), coverArtCache(), playbackHistory(), settings(), sources(),
          activePlaylist(), playlistEditing(), messages(), playlistTracks())
    , hotkeys_(settings())
    , hotkeyDispatcher_(nowPlaying(), hotkeys_)
    , updates_(settings())
    , highlightsFeed_(*updates_.network(), Intro::Device::Computer, Highlights::Feed::defaultCacheDir())
    , updateScreen_(updates_)
    , highlightsScreen_(highlightsFeed_, updates_, settings())
    , browserSignIn_(settings(), authStates(), sourceManager(), sourcePage())
    , starPrompt_(settings(), analytics())
    , introduction_(settings())
{
    // The offline indicator beside the menu button says it, not a toast for
    // each thing that fails for lack of a network.
    messages().setOfflineShownElsewhere(true);
    // The source's page starts it (MainWindow::refreshAuthSection()).
    sourceSession().setSignInAtStart(false);
    connect(&browserSignIn_, &SignIn::BrowserSignIn::failed, this, [this](const QString& sourceId, const QString& error) {
        const Rpc::RpcClient* client = sourceManager().client(sourceId);
        messages().error(QStringLiteral("%1: %2").arg(client != nullptr ? client->sourceName() : sourceId, error));
    });
    updateScreen_.setDownloadPath(&Update::Installer::downloadPath);
    if (const QString reason = Update::Installer::unavailableReason(); !reason.isEmpty())
        updateScreen_.setInstallUnavailable(reason);
    updateScreen_.setHighlights(&highlightsFeed_, settings(), &translator());
    highlightsScreen_.setTranslator(&translator());
    highlightsScreen_.setCheckDevBuildsProvider([this] { return updateScreen_.checkDevBuilds(); });
    connect(&highlightsScreen_, &ViewModel::HighlightsScreen::stepTaken, &analytics(), &Analytics::recordHighlights);
    connect(&trackDeletion(), &TrackDeletion::deleted, &browse_, &ViewModel::Browse::dropTracks);
    connect(&hotkeyDispatcher_, &Hotkeys::Dispatcher::cueRequested, &cuePlayer_, &Playback::CuePlayer::play);
    connect(&playback(), &Playback::PlaybackController::trackChanged, &starPrompt_,
        [this](const Track&, const QString&) { starPrompt_.recordUsage(); });
}

} // namespace App
