#include "Backend.h"

#include <algorithm>

#include <QAbstractItemModelReplica>
#include <QJSEngine>
#include <QLocalSocket>
#include <QLoggingCategory>
#include <QRemoteObjectDynamicReplica>
#include <QRemoteObjectNode>
#include <QUrl>

#include "Log.h"
#include "Names.h"

#ifndef Q_OS_ANDROID
#include "MobileCore.h"
#endif

namespace Ui {

namespace {
Q_LOGGING_CATEGORY(lcBackend, "cloudmus.ui.backend")

constexpr int kRestartIntervalMs = 3000;
}

#ifndef Q_OS_ANDROID
Backend::Backend(App::MobileCore& core, QObject* parent)
    : QObject(parent)
    , nowPlaying_(&core.nowPlaying())
    , playlist_(&core.activePlaylist())
    , settings_(&core.settings())
    , library_(&core.library())
    , mainScreen_(&core.mainScreen())
    , downloadsScreen_(&core.downloadsScreen())
    , playlistScreen_(&core.playlistScreen())
    , playlistScreens_(&core.playlistScreens())
    , trackScreen_(&core.trackScreen())
    , settingsScreen_(&core.settingsScreen())
    , sourceSettings_(&core.sourceSettingsScreen())
    , pulse_(&core.pulseScreen())
    , updateScreen_(&core.updateScreen())
    , highlightsScreen_(&core.highlightsScreen())
    , signInHelper_(&core.signInHelper())
    , remoteControl_(&core.remoteControl())
    , viewSession_(&core.viewSession())
    , tracks_(&core.tracks())
    , sources_(&core.library().sourceRows())
    , favorites_(&core.library().favoriteRows())
    , otherPlaylists_(&core.library().otherRows())
    , savedArtists_(&core.library().savedArtistRows())
    , savedAlbums_(&core.library().savedAlbumRows())
    , downloads_(&core.downloadsScreen().jobRows())
    , searchScreen_(&core.searchScreen())
    , searchSources_(&core.searchScreen().sourceRows())
    , searchArtists_(&core.searchScreen().artistRows())
    , searchAlbums_(&core.searchScreen().albumRows())
    , searchTracks_(&core.searchScreen().trackRows())
    , openTracks_(&core.playlistScreen().rows())
    , openFolders_(&core.playlistScreen().folderRows())
    , openEntries_(&core.playlistScreen().entries())
    , trackPlaylists_(&core.trackScreen().playlistRows())
    , settingsSources_(&core.settingsScreen().sourceRows())
    , settingsProxies_(&core.settingsScreen().proxyRows())
    , sourceConnections_(&core.sourceSettingsScreen().connectionRows())
    , sourceFields_(&core.sourceSettingsScreen().fieldRows())
    , ready_(true)
    , everReady_(true)
{
    core_ = &core;
    connect(&core.viewSession(), &ViewModel::ViewSession::message, this, &Backend::message);
    // Once the views are there to hear what has been held for them.
    QTimer::singleShot(0, this, &Backend::tellVisibility);
}
#endif

Backend::Backend(const QString& socketPath, QObject* parent)
    : QObject(parent)
    , node_(std::make_unique<QRemoteObjectNode>())
{
    const QUrl url(QStringLiteral("local:") + socketPath);
    if (!node_->connectToNode(url))
        qCWarning(lcBackend) << "can't connect to the core at" << socketPath << node_->lastError();
    qCInfo(lcBackend) << "connecting to the core at" << socketPath;

    acquire(nowPlaying_, Remote::Names::nowPlaying);
    acquire(playlist_, Remote::Names::activePlaylist);
    acquire(settings_, Remote::Names::settings);

    acquireModel(tracks_, Remote::Names::tracks);
    acquire(library_, Remote::Names::library);
    acquireModel(sources_, Remote::Names::sources);
    acquireModel(favorites_, Remote::Names::favorites);
    acquireModel(otherPlaylists_, Remote::Names::otherPlaylists);
    acquireModel(savedArtists_, Remote::Names::savedArtists);
    acquireModel(savedAlbums_, Remote::Names::savedAlbums);
    acquire(mainScreen_, Remote::Names::mainScreen);
    acquire(downloadsScreen_, Remote::Names::downloadsScreen);
    acquireModel(downloads_, Remote::Names::downloads);
    acquire(searchScreen_, Remote::Names::searchScreen);
    acquireModel(searchSources_, Remote::Names::searchSources);
    acquireModel(searchArtists_, Remote::Names::searchArtists);
    acquireModel(searchAlbums_, Remote::Names::searchAlbums);
    acquireModel(searchTracks_, Remote::Names::searchTracks);
    acquire(playlistScreen_, Remote::Names::playlistScreen);
    acquire(playlistScreens_, Remote::Names::playlistScreens);
    acquireModel(openTracks_, Remote::Names::openTracks);
    acquireModel(openFolders_, Remote::Names::openFolders);
    acquireModel(openEntries_, Remote::Names::openEntries);
    acquire(trackScreen_, Remote::Names::trackScreen);
    acquireModel(trackPlaylists_, Remote::Names::trackPlaylists);
    acquire(settingsScreen_, Remote::Names::settingsScreen);
    acquireModel(settingsSources_, Remote::Names::settingsSources);
    acquireModel(settingsProxies_, Remote::Names::settingsProxies);
    acquire(sourceSettings_, Remote::Names::sourceSettings);
    acquireModel(sourceConnections_, Remote::Names::sourceConnections);
    acquireModel(sourceFields_, Remote::Names::sourceFields);
    acquire(pulse_, Remote::Names::pulse);
    acquire(updateScreen_, Remote::Names::updateScreen);
    acquire(highlightsScreen_, Remote::Names::highlightsScreen);
    acquire(signInHelper_, Remote::Names::signInHelper);
    acquire(remoteControl_, Remote::Names::remoteControl);
    acquire(viewSession_, Remote::Names::viewSession);
    auto* session = qobject_cast<QRemoteObjectReplica*>(viewSession_.data());
    connect(session, &QRemoteObjectReplica::stateChanged, this, [this](QRemoteObjectReplica::State state) {
        if (state == QRemoteObjectReplica::Valid)
            followViewSession();
    });

    // The core may be slow to come up, or gone (its process killed while
    // the screen was off): ask for it again until it answers.
    restartTimer_.setInterval(kRestartIntervalMs);
    connect(&restartTimer_, &QTimer::timeout, this, [this] {
        qCInfo(lcBackend) << "the core doesn't answer; starting it again";
        if (restartCore_)
            restartCore_();
    });
    restartTimer_.start();
}

void Backend::setRestartCore(std::function<void()> restart) { restartCore_ = std::move(restart); }

Backend::~Backend()
{
    // Replicas before their node: they unregister from it as they go.
    if (node_) {
        delete nowPlaying_.data();
        delete playlist_.data();
        delete settings_.data();
        delete library_.data();
        delete tracks_.data();
        delete sources_.data();
        delete favorites_.data();
        delete otherPlaylists_.data();
        delete savedArtists_.data();
        delete savedAlbums_.data();
        delete mainScreen_.data();
        delete downloadsScreen_.data();
        delete downloads_.data();
        delete searchScreen_.data();
        delete searchSources_.data();
        delete searchArtists_.data();
        delete searchAlbums_.data();
        delete searchTracks_.data();
        delete playlistScreen_.data();
        delete playlistScreens_.data();
        for (const Level& level : std::as_const(levels_)) {
            delete level.screen.data();
            delete level.tracks.data();
            delete level.folders.data();
            delete level.entries.data();
        }
        for (const ArtistLevel& level : std::as_const(artistLevels_)) {
            delete level.screen.data();
            delete level.albums.data();
            delete level.similar.data();
            delete level.links.data();
        }
        delete openTracks_.data();
        delete openFolders_.data();
        delete openEntries_.data();
        delete trackScreen_.data();
        delete trackPlaylists_.data();
        delete settingsScreen_.data();
        delete settingsSources_.data();
        delete settingsProxies_.data();
        delete sourceSettings_.data();
        delete sourceConnections_.data();
        delete sourceFields_.data();
        delete pulse_.data();
        delete updateScreen_.data();
        delete highlightsScreen_.data();
        delete signInHelper_.data();
        delete remoteControl_.data();
        delete viewSession_.data();
    }
}

void Backend::acquire(QPointer<QObject>& slot, const QString& name)
{
    QRemoteObjectDynamicReplica* replica = node_->acquireDynamic(name);
    replica->setParent(this);
    slot = replica;
    replicas_.append(replica);
    // A dynamic replica only has its properties once the source has sent
    // them (Valid); QML binds to the meta-object it sees, so it must wait.
    connect(replica, &QRemoteObjectReplica::stateChanged, this, [this, name](QRemoteObjectReplica::State state) {
        qCInfo(lcBackend) << name << "replica:" << state;
        // The connection's gone (NowPlaying alone is only held back), and the
        // models ask for their rows anew when it's back. Ready once they have
        // them: rows changed by what the views say then would be undone by an
        // answer still on its way.
        if (state == QRemoteObjectReplica::Suspect && name != Remote::Names::nowPlaying)
            modelsInitialized_ = 0;
        updateReady();
        // After the new values' own signals, which come with this one.
        QMetaObject::invokeMethod(this, &Backend::updateCatchingUp, Qt::QueuedConnection);
    });
}

void Backend::acquireModel(QPointer<QAbstractItemModel>& slot, const QString& name)
{
    auto* model = node_->acquireModel(name);
    model->setParent(this);
    slot = model;
    ++modelsAcquired_;
    connect(model, &QAbstractItemModelReplica::initialized, this, [this] {
        ++modelsInitialized_;
        updateReady();
    });
}

Backend::Level* Backend::level(int depth)
{
    if (depth <= 0 || depth >= Remote::Names::playlistLevels)
        return nullptr;
    if (auto it = levels_.find(depth); it != levels_.end())
        return &it.value();
    Level& level = levels_[depth];
#ifndef Q_OS_ANDROID
    if (core_ != nullptr) {
        ViewModel::PlaylistScreen& screen = core_->playlistScreens().at(depth);
        level.screen = &screen;
        level.tracks = &screen.rows();
        level.folders = &screen.folderRows();
        level.entries = &screen.entries();
        level.screenValid = true;
        level.modelsInitialized = 3;
        return &level;
    }
#endif
    if (!node_)
        return &level;
    // Not counted in `ready`: the app is usable before any page is that deep.
    const auto tell = [this, depth] {
        if (levels_.value(depth).ready()) {
            ++levelsRevision_;
            emit levelsRevisionChanged();
        }
    };
    QRemoteObjectDynamicReplica* screen
        = node_->acquireDynamic(Remote::Names::atDepth(Remote::Names::playlistScreen, depth));
    screen->setParent(this);
    level.screen = screen;
    connect(screen, &QRemoteObjectReplica::stateChanged, this,
        [this, depth, tell](QRemoteObjectReplica::State state) {
            // Once there it stays, as the rest does (`ready`).
            if (state != QRemoteObjectReplica::Valid)
                return;
            levels_[depth].screenValid = true;
            tell();
        });
    for (QPointer<QAbstractItemModel>* slot : { &level.tracks, &level.folders, &level.entries }) {
        const QString name = slot == &level.tracks ? Remote::Names::atDepth(Remote::Names::openTracks, depth)
            : slot == &level.folders               ? Remote::Names::atDepth(Remote::Names::openFolders, depth)
                                                   : Remote::Names::atDepth(Remote::Names::openEntries, depth);
        auto* model = node_->acquireModel(name);
        model->setParent(this);
        *slot = model;
        connect(model, &QAbstractItemModelReplica::initialized, this, [this, depth, tell] {
            ++levels_[depth].modelsInitialized;
            tell();
        });
    }
    return &level;
}

bool Backend::canOpen(int depth) const { return depth >= 0 && depth < Remote::Names::playlistLevels; }

Backend::ArtistLevel* Backend::artistLevel(int depth)
{
    if (!everReady_ || !canOpen(depth))
        return nullptr;
    if (auto it = artistLevels_.find(depth); it != artistLevels_.end())
        return &it.value();
    ArtistLevel& level = artistLevels_[depth];
#ifndef Q_OS_ANDROID
    if (core_ != nullptr) {
        ViewModel::ArtistScreen& screen = core_->playlistScreens().artistAt(depth);
        level.screen = &screen;
        level.albums = &screen.albumRows();
        level.similar = &screen.similarRows();
        level.links = &screen.linkRows();
        level.screenValid = true;
        level.modelsInitialized = 3;
        return &level;
    }
#endif
    if (!node_)
        return &level;

    const auto tell = [this, depth] {
        if (artistLevels_.value(depth).ready()) {
            ++levelsRevision_;
            emit levelsRevisionChanged();
        }
    };
    QRemoteObjectDynamicReplica* screen = node_->acquireDynamic(
        Remote::Names::atDepth(Remote::Names::artistScreen, depth));
    screen->setParent(this);
    level.screen = screen;
    connect(screen, &QRemoteObjectReplica::stateChanged, this,
        [this, depth, tell](QRemoteObjectReplica::State state) {
            if (state != QRemoteObjectReplica::Valid)
                return;
            artistLevels_[depth].screenValid = true;
            tell();
        });
    const auto acquire = [&](QPointer<QAbstractItemModel>& slot, const QString& name) {
        auto* model = node_->acquireModel(Remote::Names::atDepth(name, depth));
        model->setParent(this);
        slot = model;
        connect(model, &QAbstractItemModelReplica::initialized, this, [this, depth, tell] {
            ++artistLevels_[depth].modelsInitialized;
            tell();
        });
    };
    acquire(level.albums, Remote::Names::artistAlbums);
    acquire(level.similar, Remote::Names::artistSimilar);
    acquire(level.links, Remote::Names::artistLinks);
    return &level;
}

namespace {
// Handed to QML by a method, an object without a parent would be the JS
// engine's to delete; these are the core's or this one's.
template <typename Object>
Object* kept(Object* object)
{
    if (object != nullptr)
        QJSEngine::setObjectOwnership(object, QJSEngine::CppOwnership);
    return object;
}
} // namespace

QObject* Backend::playlistScreenAt(int depth)
{
    if (depth <= 0)
        return kept(playlistScreen());
    const Level* found = everReady_ ? level(depth) : nullptr;
    return kept(found != nullptr && found->ready() ? found->screen.data() : nullptr);
}

QAbstractItemModel* Backend::openTracksAt(int depth)
{
    if (depth <= 0)
        return kept(openTracks());
    const Level* found = everReady_ ? level(depth) : nullptr;
    return kept(found != nullptr && found->ready() ? found->tracks.data() : nullptr);
}

QAbstractItemModel* Backend::openFoldersAt(int depth)
{
    if (depth <= 0)
        return kept(openFolders());
    const Level* found = everReady_ ? level(depth) : nullptr;
    return kept(found != nullptr && found->ready() ? found->folders.data() : nullptr);
}

QAbstractItemModel* Backend::openEntriesAt(int depth)
{
    if (depth <= 0)
        return kept(openEntries());
    const Level* found = everReady_ ? level(depth) : nullptr;
    return kept(found != nullptr && found->ready() ? found->entries.data() : nullptr);
}

QObject* Backend::artistScreenAt(int depth)
{
    const ArtistLevel* found = artistLevel(depth);
    return kept(found && found->ready() ? found->screen.data() : nullptr);
}

QAbstractItemModel* Backend::artistAlbumsAt(int depth)
{
    const ArtistLevel* found = artistLevel(depth);
    return kept(found && found->ready() ? found->albums.data() : nullptr);
}

QAbstractItemModel* Backend::artistSimilarAt(int depth)
{
    const ArtistLevel* found = artistLevel(depth);
    return kept(found && found->ready() ? found->similar.data() : nullptr);
}

QAbstractItemModel* Backend::artistLinksAt(int depth)
{
    const ArtistLevel* found = artistLevel(depth);
    return kept(found && found->ready() ? found->links.data() : nullptr);
}

void Backend::prepareLevel(int depth) { level(depth); }

void Backend::holdPulse()
{
    if (pulseHolders_++ == 0)
        tellPulseWatching();
}

void Backend::releasePulse()
{
    if (pulseHolders_ == 0 || --pulseHolders_ > 0)
        return;
    tellPulseWatching();
}

void Backend::tellPulseWatching()
{
    if (!ready_)
        return; // told once it is
    if (QObject* screen = pulse())
        QMetaObject::invokeMethod(screen, "setWatching", Q_ARG(bool, pulseHolders_ > 0));
}

void Backend::updateReady()
{
    bool ready = modelsInitialized_ >= modelsAcquired_;
    for (const QRemoteObjectReplica* replica : std::as_const(replicas_)) {
        // NowPlaying is held back while the view is hidden (Remote::Host), and
        // keeps its last values meanwhile. A core that's gone shows in the
        // others.
        const bool heldBack = (ready_ || (!visible_ && replica->state() == QRemoteObjectReplica::Suspect))
            && static_cast<const QObject*>(replica) == nowPlaying_.data();
        ready = ready && (heldBack || replica->state() == QRemoteObjectReplica::Valid);
    }
    if (ready == ready_)
        return;
    ready_ = ready;
    if (ready) {
        restartTimer_.stop();
        if (!everReady_)
            Logging::mark(QStringLiteral("core replicas ready"));
        else
            qCInfo(lcBackend) << "the core is back";
        everReady_ = true;
        // A core that's new (its process restarted) knows nothing of the views.
        tellPulseWatching();
    } else {
        qCWarning(lcBackend) << "lost the core";
        restartTimer_.start();
    }
    emit readyChanged();
}

void Backend::setViewVisible(bool visible)
{
    if (visible == visible_)
        return;
    visible_ = visible;
    if (visible)
        ++shownSerial_;
    else if (node_)
        setCatchingUp(true);
    tellVisibility();
    if (!visible && node_) {
        // Out now: the event loop may stop before it would send this.
        const auto sockets = node_->findChildren<QLocalSocket*>();
        for (QLocalSocket* socket : sockets)
            socket->flush();
    }
}

void Backend::tellVisibility()
{
    QObject* session = viewSession_.data();
    if (session == nullptr)
        return;
    if (const auto* replica = qobject_cast<QRemoteObjectReplica*>(session);
        replica != nullptr && replica->state() != QRemoteObjectReplica::Valid)
        return; // told once it is
    if (visible_)
        QMetaObject::invokeMethod(session, "show", Q_ARG(int, shownSerial_));
    else
        QMetaObject::invokeMethod(session, "hide");
}

void Backend::followViewSession()
{
    // By name: a dynamic replica's signals aren't known to the compiler. A core
    // that's back is the same replica, connected already.
    connect(viewSession_, SIGNAL(message(int, QString, QString)), this, SIGNAL(message(int, QString, QString)),
        Qt::UniqueConnection);
    connect(viewSession_, SIGNAL(shownSerialChanged()), this, SLOT(updateCatchingUp()),
        Qt::ConnectionType(Qt::QueuedConnection | Qt::UniqueConnection));
    tellVisibility();
}

void Backend::updateCatchingUp()
{
    if (!catchingUp_ || !visible_ || viewSession_.isNull())
        return;
    const auto* nowPlaying = qobject_cast<QRemoteObjectReplica*>(nowPlaying_.data());
    if (viewSession_->property("shownSerial").toInt() == shownSerial_ && nowPlaying != nullptr
        && nowPlaying->state() == QRemoteObjectReplica::Valid)
        setCatchingUp(false);
}

void Backend::setCatchingUp(bool catchingUp)
{
    if (catchingUp == catchingUp_)
        return;
    catchingUp_ = catchingUp;
    qCInfo(lcBackend) << (catchingUp ? "hidden" : "caught up");
    emit catchingUpChanged();
}

} // namespace Ui
