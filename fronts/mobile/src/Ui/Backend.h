#pragma once

#include <QAbstractItemModel>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QTimer>

#include <functional>

#include <memory>

class QRemoteObjectNode;
class QRemoteObjectReplica;

namespace App {
class MobileCore;
}

namespace Ui {

// What the views bind to: the core's view models — the objects themselves
// when the core runs in this process, Qt Remote Objects replicas of them
// when it runs in another one (the Android playback service; `--split` on
// the desktop). Both have the same properties and slots, so QML doesn't
// know which it got. The objects are null until the first `ready`, and stay
// from then on: a remote core that goes away (its process killed) makes it
// not ready again until the core is back, while the pages that are up keep
// the last values. Nothing done to them gets anywhere meanwhile: the start
// screen, over the pages then, takes the touches (StartSplash.qml). What a
// new core has to be told is told as `ready` comes, not as the objects change.
class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool ready READ ready NOTIFY readyChanged)
    Q_PROPERTY(bool remote READ remote CONSTANT)
    // Back in sight, but not yet told all that happened meanwhile: changes are
    // to be shown as they are, with no show.
    Q_PROPERTY(bool catchingUp READ catchingUp NOTIFY catchingUpChanged)
    Q_PROPERTY(QObject* nowPlaying READ nowPlaying NOTIFY readyChanged)
    Q_PROPERTY(QObject* playlist READ playlist NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* tracks READ tracks NOTIFY readyChanged)
    Q_PROPERTY(QObject* settings READ settings NOTIFY readyChanged)
    Q_PROPERTY(QObject* library READ library NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* sources READ sources NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* favorites READ favorites NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* otherPlaylists READ otherPlaylists NOTIFY readyChanged)
    // The current source's saved artists and albums.
    Q_PROPERTY(QAbstractItemModel* savedArtists READ savedArtists NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* savedAlbums READ savedAlbums NOTIFY readyChanged)
    Q_PROPERTY(QObject* mainScreen READ mainScreen NOTIFY readyChanged)
    Q_PROPERTY(QObject* downloadsScreen READ downloadsScreen NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* downloads READ downloads NOTIFY readyChanged)
    Q_PROPERTY(QObject* searchScreen READ searchScreen NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* searchSources READ searchSources NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* searchArtists READ searchArtists NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* searchAlbums READ searchAlbums NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* searchTracks READ searchTracks NOTIFY readyChanged)
    Q_PROPERTY(QObject* playlistScreen READ playlistScreen NOTIFY readyChanged)
    // Opens a folder's subfolder at the next level, closes a level's page
    // (ViewModel::PlaylistScreens).
    Q_PROPERTY(QObject* playlistScreens READ playlistScreens NOTIFY readyChanged)
    // Goes up as a deeper level's screen and models come to hand: what
    // playlistScreenAt() and the like give then.
    Q_PROPERTY(int levelsRevision READ levelsRevision NOTIFY levelsRevisionChanged)
    Q_PROPERTY(QAbstractItemModel* openTracks READ openTracks NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* openFolders READ openFolders NOTIFY readyChanged)
    // The subfolders and then the tracks, as one list (ViewModel::PlaylistEntries).
    Q_PROPERTY(QAbstractItemModel* openEntries READ openEntries NOTIFY readyChanged)
    Q_PROPERTY(QObject* trackScreen READ trackScreen NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* trackPlaylists READ trackPlaylists NOTIFY readyChanged)
    Q_PROPERTY(QObject* settingsScreen READ settingsScreen NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* settingsSources READ settingsSources NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* settingsProxies READ settingsProxies NOTIFY readyChanged)
    Q_PROPERTY(QObject* sourceSettings READ sourceSettings NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* sourceConnections READ sourceConnections NOTIFY readyChanged)
    Q_PROPERTY(QAbstractItemModel* sourceFields READ sourceFields NOTIFY readyChanged)
    // What the music is doing (ViewModel::PulseScreen): `level`, `beat`. A
    // view that moves with it holds it while shown (holdPulse()).
    Q_PROPERTY(QObject* pulse READ pulse NOTIFY readyChanged)
    // An update of the app (ViewModel::UpdateScreen).
    Q_PROPERTY(QObject* updateScreen READ updateScreen NOTIFY readyChanged)
    // Release highlights and "What's new" (ViewModel::HighlightsScreen).
    Q_PROPERTY(QObject* highlightsScreen READ highlightsScreen NOTIFY readyChanged)
    // The download of CloudMus Sign-in (ViewModel::SignInHelperDownload).
    Q_PROPERTY(QObject* signInHelper READ signInHelper NOTIFY readyChanged)
    // The web remote (ViewModel::RemoteControl).
    Q_PROPERTY(QObject* remoteControl READ remoteControl NOTIFY readyChanged)

public:
#ifndef Q_OS_ANDROID
    // The core in this process.
    explicit Backend(App::MobileCore& core, QObject* parent = nullptr);
#endif
    // The core behind the socket at `socketPath`.
    explicit Backend(const QString& socketPath, QObject* parent = nullptr);
    ~Backend() override;

    // Called while a remote core is out of reach, every few seconds: brings
    // its process up again (Android: starts the playback service).
    void setRestartCore(std::function<void()> restart);

    // Whether the view is seen (ViewModel::ViewSession); it is at first.
    void setViewVisible(bool visible);
    // The same from the app's state: an inactive window can still be seen.
    void setApplicationState(Qt::ApplicationState state)
    {
        setViewVisible(state != Qt::ApplicationHidden && state != Qt::ApplicationSuspended);
    }
    bool catchingUp() const { return catchingUp_; }

    bool ready() const { return ready_; }
    bool remote() const { return node_ != nullptr; }
    QObject* nowPlaying() const { return everReady_ ? nowPlaying_.data() : nullptr; }
    QObject* playlist() const { return everReady_ ? playlist_.data() : nullptr; }
    QAbstractItemModel* tracks() const { return everReady_ ? tracks_.data() : nullptr; }
    QObject* settings() const { return everReady_ ? settings_.data() : nullptr; }
    QObject* library() const { return everReady_ ? library_.data() : nullptr; }
    QAbstractItemModel* sources() const { return everReady_ ? sources_.data() : nullptr; }
    QAbstractItemModel* favorites() const { return everReady_ ? favorites_.data() : nullptr; }
    QAbstractItemModel* otherPlaylists() const { return everReady_ ? otherPlaylists_.data() : nullptr; }
    QAbstractItemModel* savedArtists() const { return everReady_ ? savedArtists_.data() : nullptr; }
    QAbstractItemModel* savedAlbums() const { return everReady_ ? savedAlbums_.data() : nullptr; }
    QObject* downloadsScreen() const { return everReady_ ? downloadsScreen_.data() : nullptr; }
    QAbstractItemModel* downloads() const { return everReady_ ? downloads_.data() : nullptr; }
    QObject* searchScreen() const { return everReady_ ? searchScreen_.data() : nullptr; }
    QAbstractItemModel* searchSources() const { return everReady_ ? searchSources_.data() : nullptr; }
    QAbstractItemModel* searchArtists() const { return everReady_ ? searchArtists_.data() : nullptr; }
    QAbstractItemModel* searchAlbums() const { return everReady_ ? searchAlbums_.data() : nullptr; }
    QAbstractItemModel* searchTracks() const { return everReady_ ? searchTracks_.data() : nullptr; }
    QObject* mainScreen() const { return everReady_ ? mainScreen_.data() : nullptr; }
    QObject* playlistScreen() const { return everReady_ ? playlistScreen_.data() : nullptr; }
    QObject* playlistScreens() const { return everReady_ ? playlistScreens_.data() : nullptr; }
    int levelsRevision() const { return levelsRevision_; }
    // The Playlist page's at `depth` of the stack (0: the one the Library
    // opens), and its rows and subfolders; null until they're to hand
    // (levelsRevision). prepareLevel() asks for them ahead.
    Q_INVOKABLE QObject* playlistScreenAt(int depth);
    Q_INVOKABLE bool canOpen(int depth) const;
    Q_INVOKABLE QObject* artistScreenAt(int depth);
    Q_INVOKABLE QAbstractItemModel* artistAlbumsAt(int depth);
    Q_INVOKABLE QAbstractItemModel* artistSimilarAt(int depth);
    Q_INVOKABLE QAbstractItemModel* artistLinksAt(int depth);
    Q_INVOKABLE QAbstractItemModel* openTracksAt(int depth);
    Q_INVOKABLE QAbstractItemModel* openFoldersAt(int depth);
    Q_INVOKABLE QAbstractItemModel* openEntriesAt(int depth);
    Q_INVOKABLE void prepareLevel(int depth);
    QAbstractItemModel* openTracks() const { return everReady_ ? openTracks_.data() : nullptr; }
    QAbstractItemModel* openFolders() const { return everReady_ ? openFolders_.data() : nullptr; }
    QAbstractItemModel* openEntries() const { return everReady_ ? openEntries_.data() : nullptr; }
    QObject* trackScreen() const { return everReady_ ? trackScreen_.data() : nullptr; }
    QAbstractItemModel* trackPlaylists() const { return everReady_ ? trackPlaylists_.data() : nullptr; }
    QObject* settingsScreen() const { return everReady_ ? settingsScreen_.data() : nullptr; }
    QAbstractItemModel* settingsSources() const { return everReady_ ? settingsSources_.data() : nullptr; }
    QAbstractItemModel* settingsProxies() const { return everReady_ ? settingsProxies_.data() : nullptr; }
    QObject* sourceSettings() const { return everReady_ ? sourceSettings_.data() : nullptr; }
    QAbstractItemModel* sourceConnections() const { return everReady_ ? sourceConnections_.data() : nullptr; }
    QAbstractItemModel* sourceFields() const { return everReady_ ? sourceFields_.data() : nullptr; }
    QObject* pulse() const { return everReady_ ? pulse_.data() : nullptr; }
    QObject* updateScreen() const { return everReady_ ? updateScreen_.data() : nullptr; }
    QObject* highlightsScreen() const { return everReady_ ? highlightsScreen_.data() : nullptr; }
    QObject* signInHelper() const { return everReady_ ? signInHelper_.data() : nullptr; }
    QObject* remoteControl() const { return everReady_ ? remoteControl_.data() : nullptr; }

    // A view that shows the pulse holds it while shown, and lets it go: the
    // core analyzes the music only while any view holds it. Counted here, so
    // views come and go as they like; the core is told again when it's back.
    Q_INVOKABLE void holdPulse();
    Q_INVOKABLE void releasePulse();

signals:
    void readyChanged();
    void levelsRevisionChanged();
    void catchingUpChanged();
    // A toast to show (ViewModel::ViewSession::message).
    void message(int kind, const QString& text, const QString& details);

private slots:
    void updateCatchingUp();

private:
    // A level of the Playlist pages past the first.
    struct Level {
        QPointer<QObject> screen;
        QPointer<QAbstractItemModel> tracks;
        QPointer<QAbstractItemModel> folders;
        QPointer<QAbstractItemModel> entries;
        bool screenValid = false;
        int modelsInitialized = 0;
        bool ready() const { return screenValid && modelsInitialized >= 3; }
    };
    struct ArtistLevel {
        QPointer<QObject> screen;
        QPointer<QAbstractItemModel> albums;
        QPointer<QAbstractItemModel> similar;
        QPointer<QAbstractItemModel> links;
        bool screenValid = false;
        int modelsInitialized = 0;
        bool ready() const { return screenValid && modelsInitialized >= 3; }
    };
    ArtistLevel* artistLevel(int depth);
    // Acquired (remote) on first use; null depth 0 or past the levels.
    Level* level(int depth);
    void acquire(QPointer<QObject>& slot, const QString& name);
    void acquireModel(QPointer<QAbstractItemModel>& slot, const QString& name);
    void updateReady();
    // Says to the core whether the view is seen.
    void tellVisibility();
    // The session's replica has answered: its signals are there to connect to.
    void followViewSession();
    void setCatchingUp(bool catchingUp);
    void tellPulseWatching();

    std::unique_ptr<QRemoteObjectNode> node_;
    QPointer<QObject> nowPlaying_;
    QPointer<QObject> playlist_;
    QPointer<QObject> settings_;
    QPointer<QObject> library_;
    QPointer<QObject> mainScreen_;
    QPointer<QObject> downloadsScreen_;
    QPointer<QObject> playlistScreen_;
    QPointer<QObject> playlistScreens_;
    QHash<int, Level> levels_;
    QHash<int, ArtistLevel> artistLevels_;
    int levelsRevision_ = 0;
#ifndef Q_OS_ANDROID
    App::MobileCore* core_ = nullptr;
#endif
    QPointer<QObject> trackScreen_;
    QPointer<QObject> settingsScreen_;
    QPointer<QObject> sourceSettings_;
    QPointer<QObject> pulse_;
    QPointer<QObject> updateScreen_;
    QPointer<QObject> highlightsScreen_;
    QPointer<QObject> signInHelper_;
    QPointer<QObject> remoteControl_;
    QPointer<QObject> viewSession_;
    bool visible_ = true;
    bool catchingUp_ = false;
    // Of the last time the view came into sight.
    int shownSerial_ = 1;
    int pulseHolders_ = 0;
    QPointer<QAbstractItemModel> tracks_;
    QPointer<QAbstractItemModel> sources_;
    QPointer<QAbstractItemModel> favorites_;
    QPointer<QAbstractItemModel> otherPlaylists_;
    QPointer<QAbstractItemModel> savedArtists_;
    QPointer<QAbstractItemModel> savedAlbums_;
    QPointer<QAbstractItemModel> downloads_;
    QPointer<QObject> searchScreen_;
    QPointer<QAbstractItemModel> searchSources_;
    QPointer<QAbstractItemModel> searchArtists_;
    QPointer<QAbstractItemModel> searchAlbums_;
    QPointer<QAbstractItemModel> searchTracks_;
    QPointer<QAbstractItemModel> openTracks_;
    QPointer<QAbstractItemModel> openFolders_;
    QPointer<QAbstractItemModel> openEntries_;
    QPointer<QAbstractItemModel> trackPlaylists_;
    QPointer<QAbstractItemModel> settingsSources_;
    QPointer<QAbstractItemModel> settingsProxies_;
    QPointer<QAbstractItemModel> sourceConnections_;
    QPointer<QAbstractItemModel> sourceFields_;
    QList<QRemoteObjectReplica*> replicas_;
    int modelsAcquired_ = 0;
    int modelsInitialized_ = 0;
    bool ready_ = false;
    bool everReady_ = false;
    std::function<void()> restartCore_;
    QTimer restartTimer_;
};

} // namespace Ui
