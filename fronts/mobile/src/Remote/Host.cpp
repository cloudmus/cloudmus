#include "Host.h"

#include <QLocalServer>
#include <QLoggingCategory>
#include <QUrl>

#include "MobileCore.h"
#include "Names.h"

namespace Remote {

namespace {
Q_LOGGING_CATEGORY(lcRemote, "cloudmus.remote")
}

Host::Host(App::MobileCore& core, const QString& socketPath, QObject* parent)
    : QObject(parent)
    , core_(core)
{
    // A socket file left by a process that was killed blocks listen().
    QLocalServer::removeServer(socketPath);
    listening_ = host_.setHostUrl(QUrl(QStringLiteral("local:") + socketPath));
    if (!listening_) {
        qCWarning(lcRemote) << "can't listen on" << socketPath << host_.lastError();
        return;
    }
    host_.enableRemoting(&core.nowPlaying(), Names::nowPlaying);
    host_.enableRemoting(&core.activePlaylist(), Names::activePlaylist);
    host_.enableRemoting(&core.settings(), Names::settings);
    auto& tracks = core.tracks();
    host_.enableRemoting(&tracks, Names::tracks, tracks.roleNames().keys().toVector());
    ViewModel::LibraryScreen& library = core.library();
    host_.enableRemoting(&library, Names::library);
    const auto offerRows = [this](ViewModel::RowsModel& rows, const QString& name) {
        host_.enableRemoting(&rows, name, rows.roleNames().keys().toVector());
    };
    offerRows(library.sourceRows(), Names::sources);
    offerRows(library.favoriteRows(), Names::favorites);
    offerRows(library.otherRows(), Names::otherPlaylists);
    offerRows(library.savedArtistRows(), Names::savedArtists);
    offerRows(library.savedAlbumRows(), Names::savedAlbums);
    host_.enableRemoting(&core.mainScreen(), Names::mainScreen);
    host_.enableRemoting(&core.downloadsScreen(), Names::downloadsScreen);
    offerRows(core.downloadsScreen().jobRows(), Names::downloads);
    ViewModel::SearchScreen& searchScreen = core.searchScreen();
    host_.enableRemoting(&searchScreen, Names::searchScreen);
    offerRows(searchScreen.sourceRows(), Names::searchSources);
    offerRows(searchScreen.artistRows(), Names::searchArtists);
    offerRows(searchScreen.albumRows(), Names::searchAlbums);
    host_.enableRemoting(&searchScreen.trackRows(), Names::searchTracks,
        searchScreen.trackRows().roleNames().keys().toVector());
    static_assert(Names::playlistLevels == ViewModel::PlaylistScreens::kLevels);
    host_.enableRemoting(&core.playlistScreens(), Names::playlistScreens);
    for (int depth = 0; depth < ViewModel::PlaylistScreens::kLevels; ++depth) {
        ViewModel::PlaylistScreen& playlist = core.playlistScreens().at(depth);
        host_.enableRemoting(&playlist, Names::atDepth(Names::playlistScreen, depth));
        host_.enableRemoting(&playlist.rows(), Names::atDepth(Names::openTracks, depth),
            playlist.allRows().roleNames().keys().toVector());
        offerRows(playlist.folderRows(), Names::atDepth(Names::openFolders, depth));
        host_.enableRemoting(&playlist.entries(), Names::atDepth(Names::openEntries, depth),
            playlist.entries().roleNames().keys().toVector());
        ViewModel::ArtistScreen& artist = core.playlistScreens().artistAt(depth);
        host_.enableRemoting(&artist, Names::atDepth(Names::artistScreen, depth));
        offerRows(artist.albumRows(), Names::atDepth(Names::artistAlbums, depth));
        offerRows(artist.similarRows(), Names::atDepth(Names::artistSimilar, depth));
        offerRows(artist.linkRows(), Names::atDepth(Names::artistLinks, depth));
    }
    host_.enableRemoting(&core.trackScreen(), Names::trackScreen);
    offerRows(core.trackScreen().playlistRows(), Names::trackPlaylists);
    ViewModel::SettingsScreen& settingsScreen = core.settingsScreen();
    host_.enableRemoting(&settingsScreen, Names::settingsScreen);
    offerRows(settingsScreen.sourceRows(), Names::settingsSources);
    offerRows(settingsScreen.proxyRows(), Names::settingsProxies);
    ViewModel::SourceSettingsScreen& sourceSettings = core.sourceSettingsScreen();
    host_.enableRemoting(&sourceSettings, Names::sourceSettings);
    offerRows(sourceSettings.connectionRows(), Names::sourceConnections);
    offerRows(sourceSettings.fieldRows(), Names::sourceFields);
    host_.enableRemoting(&core.pulseScreen(), Names::pulse);
    host_.enableRemoting(&core.updateScreen(), Names::updateScreen);
    host_.enableRemoting(&core.highlightsScreen(), Names::highlightsScreen);
    host_.enableRemoting(&core.signInHelper(), Names::signInHelper);
    host_.enableRemoting(&core.remoteControl(), Names::remoteControl);
    host_.enableRemoting(&core.viewSession(), Names::viewSession);
    connect(&core.viewSession(), &ViewModel::ViewSession::pausedChanged, this, &Host::setPaused);
    qCInfo(lcRemote) << "core offered on" << socketPath;
}

void Host::setPaused(bool paused)
{
    if (paused == paused_)
        return;
    paused_ = paused;
    qCInfo(lcRemote) << (paused ? "the view is hidden: holding NowPlaying back" : "the view is back");
    if (paused)
        host_.disableRemoting(&core_.nowPlaying());
    else
        host_.enableRemoting(&core_.nowPlaying(), Names::nowPlaying);
}

} // namespace Remote
