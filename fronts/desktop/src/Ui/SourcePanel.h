#pragma once

#include <QHash>
#include <QJsonObject>
#include <QString>
#include <QWidget>

#include <functional>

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

// A backend's page, shown in PlaylistSheet (which supplies the header:
// back button, icon, name, description — see PlaylistSheet::showSource()).
// Three compact, top-aligned sections that scroll together:
//  - STATUS: "Connected", or the auth card (prompt / error + Retry) while
//    there's something to act on — showPrompt()/showError()/clearAuthSection().
//  - FEATURES: capability chips.
//  - PLAYLISTS: this source's playlists (click opens one; the star puts
//    one in the sidebar or takes it out), with Refresh.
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
    void setPlaylists(const QList<Playlist>& playlists, bool loading);
    // Whether a playlist is a sidebar favorite (ViewModel::SidebarModel::isFavorite()),
    // asked at paint time; call favoritesChanged() when the answer changes.
    void setFavoriteCheck(std::function<bool(const QString& sourceId, const QString& playlistId)> check);
    void favoritesChanged();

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
    void favoriteToggled(QString sourceId, QString playlistId);

private:
    void refreshPlaylistsSection();

    QString currentSourceId_;

    Card* capabilitiesCard_ = nullptr;
    CapabilityTags* capabilityTags_ = nullptr;
    QWidget* playlistRows_ = nullptr;
    QWidget* playlistsHint_ = nullptr;
    QList<Playlist> playlists_;
    bool playlistsLoading_ = false;
    std::function<bool(const QString&, const QString&)> favoriteCheck_;

    AuthCard* authCard_ = nullptr;
};

} // namespace Ui
