#pragma once

#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QWidget>

#include "AuthStates.h"
#include "BrowserSignIn.h"
#include "Models.h"

class QLabel;
class QLineEdit;
class QPlainTextEdit;
class QPushButton;
class QToolButton;
class QHBoxLayout;
class QVBoxLayout;
class QProgressBar;

namespace Covers {
class CoverArtCache;
}

namespace Ui {

class AuthCard;
class CapabilityTags;
class Card;
class FlowLayout;

// A backend's page, shown in PlaylistSheet (which supplies the header:
// back button, icon, name, description — see PlaylistSheet::showSource()).
// Three compact, top-aligned sections that scroll together:
//  - STATUS: "Connected", or the auth card (prompt / error + Retry) while
//    there's something to act on — showPrompt()/showError()/clearAuthSection().
//  - FEATURES: capability chips.
//  - the favorite playlists, saved artists and saved albums as tiles, and the
//    rest of the playlists as rows, whose star makes one a favorite.
//
// MainWindow caches auth state per source itself (see
// MainWindow::SourceAuthState) and calls setSource() once per selection,
// then showPrompt()/showError()/clearAuthSection() as that state changes —
// this widget holds no source-identity bookkeeping beyond currentSourceId_,
// needed only to stamp its outgoing signals.
class SourcePanel : public QWidget {
    Q_OBJECT

public:
    explicit SourcePanel(Covers::CoverArtCache* coverCache, QWidget* parent = nullptr);

    // Call once per source selection. Does not touch the sign-in — call
    // showSignIn()/hideSignIn() separately (MainWindow does so right after) —
    // nor the playlists, see setPlaylists().
    void setSource(const QString& sourceId, const QString& sourceName, const QJsonObject& capabilities);
    // `loading`: a fetch is in flight — shown instead of "No playlists"
    // while the list is still empty.
    // `favorites` as tiles, `others` as rows under them.
    void setPlaylists(const QList<Playlist>& favorites, const QList<Playlist>& others, bool loading);
    void setSaved(const QList<SavedArtist>& artists, const QList<Playlist>& albums);

    // The source isn't signed in to: how to, and what it will have to use, in
    // place of the playlists.
    void showSignIn(const Rpc::AuthStates::State& state, const SignIn::BrowserSignIn::Offer& browser = { });
    void hideSignIn();
    // A sign-in request is in flight (AuthCard::setBusy()).
    void setAuthActionBusy(bool busy);

signals:
    void submitRequested(QString sourceId, QJsonObject fields);
    void retryRequested(QString sourceId);
    void browserRequested(QString sourceId);
    void playlistActivated(QString sourceId, Playlist playlist);
    void artistActivated(QString sourceId, QString artistId, QString name);
    void albumActivated(QString sourceId, Playlist album);
    // A favorite's tile or a row of the rest.
    void playlistMenuRequested(QString sourceId, Playlist playlist, QPoint globalPos);
    void artistMenuRequested(QString sourceId, SavedArtist artist, QPoint globalPos);
    void albumMenuRequested(QString sourceId, Playlist album, QPoint globalPos);
    void favoriteToggled(QString sourceId, QString playlistId);
    // Middle click on a picture (`from`, in the window): to look at it.
    void artistImageRequested(QString sourceId, SavedArtist artist, QRect from);
    // Of an album or a playlist.
    void albumImageRequested(QString sourceId, Playlist album, QRect from);

private:
    // A titled grid of tiles; not there while it's empty.
    struct Grid {
        QWidget* box = nullptr;
        FlowLayout* flow = nullptr;
    };
    Grid addGrid(const QString& title, QWidget* column);
    static void empty(const Grid& grid);
    void refreshPlaylistsSection();

    QString currentSourceId_;

    Card* capabilitiesCard_ = nullptr;
    CapabilityTags* capabilityTags_ = nullptr;
    Covers::CoverArtCache* coverCache_;
    Grid favoritesGrid_;
    Grid artistsGrid_;
    Grid albumsGrid_;
    QWidget* othersTitle_ = nullptr;
    QWidget* playlistRows_ = nullptr;
    QWidget* playlistsHint_ = nullptr;
    QList<Playlist> favorites_;
    QList<Playlist> others_;
    QList<SavedArtist> artists_;
    QList<Playlist> albums_;
    bool playlistsLoading_ = false;

    AuthCard* authCard_ = nullptr;
};

} // namespace Ui
