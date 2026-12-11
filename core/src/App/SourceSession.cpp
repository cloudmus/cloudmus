#include "SourceSession.h"

#include <QLoggingCategory>

#include "AuthStates.h"
#include "CoverArtCache.h"
#include "Messages.h"
#include "PlaybackController.h"
#include "RpcClient.h"
#include "RpcMethods.h"
#include "SourceManager.h"
#include "TrackStates.h"

namespace App {

namespace {
Q_LOGGING_CATEGORY(lcSourceSession, "cloudmus.app.sourcesession")
}

SourceSession::SourceSession(Rpc::SourceManager& sourceManager, Playback::PlaybackController& playback,
    Rpc::AuthStates& authStates, Library::TrackStates& trackStates, Covers::CoverArtCache& coverArtCache,
    ViewModel::Messages& messages, QObject* parent)
    : QObject(parent)
    , sourceManager_(sourceManager)
    , playback_(playback)
    , authStates_(authStates)
    , trackStates_(trackStates)
    , coverArtCache_(coverArtCache)
    , messages_(messages)
{
    connect(&sourceManager_, &Rpc::SourceManager::sourceReady, this, &SourceSession::wire);
}

void SourceSession::wire(Rpc::RpcClient* client)
{
    client->notifications.onTrackStreamReady
        = [this, client](const StreamReadyParams& p) { playback_.handleStreamReady(client->sourceId(), p); };
    client->notifications.onRadioTracksAdded = [this, client](const TracksAddedParams& p) {
        trackStates_.observe(client->sourceId(), p.tracks);
        coverArtCache_.assignSource(client->sourceId(), p.tracks);
        playback_.handleTracksAdded(client->sourceId(), p);
    };
    client->notifications.onError = [this, client](const ErrorParams& e) {
        // An error about the track being started moves playback on, saying
        // so itself; any other is shown as the source worded it.
        const QJsonObject data = e.data && e.data->isObject() ? e.data->toObject() : QJsonObject();
        if (playback_.handleTrackError(client->sourceId(), data, e.message))
            return;
        messages_.failure(QString(), e.message,
            data.value(QStringLiteral("reason")).toString() == QStringLiteral("offline"),
            /*quietOffline=*/true);
    };
    client->notifications.onConnectionChanged = [this, client](const ConnectionChangedParams& p) {
        emit connectionChanged(client->sourceId(), p.state == QStringLiteral("online"), p.detail.value_or(QString()));
    };
    client->notifications.onDownloadProgress
        = [this, client](const DownloadProgressParams& p) { emit downloadProgress(client->sourceId(), p); };
    // Into authStates_, whose changed() repaints every view of it.
    client->notifications.onAuthPrompt
        = [this, client](const PromptParams& p) { authStates_.setPrompt(client->sourceId(), p.methods); };
    client->notifications.onAuthStatusChanged = [this, client](const StatusChangedParams& status) {
        if (status.status == QStringLiteral("authenticated")) {
            authStates_.setAuthenticated(client->sourceId());
            emit signedIn(client);
        } else if (status.status == QStringLiteral("expired")) {
            authStates_.setExpired(client->sourceId());
        } else {
            const QString message = status.message.value_or(QString());
            qCWarning(lcSourceSession) << "auth error for" << client->sourceId() << ":" << message;
            messages_.error(tr("%1: %2").arg(client->sourceName(), message));
            authStates_.setError(client->sourceId(), message);
        }
    };

    const QJsonObject auth = client->capabilities().value(QStringLiteral("auth")).toObject();
    if (auth.value(QStringLiteral("required")).toBool()) {
        authStates_.setAuthenticationConfirmed(client->sourceId(), false);
        signIn(client, signInAtStart_).detach();
    }
    emit sourceReady(client);
}

Rpc::Task<void> SourceSession::signIn(QString sourceId)
{
    if (Rpc::RpcClient* client = sourceManager_.client(sourceId))
        co_await signIn(client);
}

Rpc::Task<void> SourceSession::signIn(Rpc::RpcClient* client, bool start)
{
    try {
        GetStatusResult status = co_await Rpc::authGetStatus(*client);
        if (sourceManager_.client(client->sourceId()) != client)
            co_return;
        const bool authenticated = status.status == QStringLiteral("authenticated");
        authStates_.setAuthenticationConfirmed(client->sourceId(), authenticated);
        if (!authenticated) {
            // auth.start is idempotent on the backend side (a session
            // already in flight just no-ops) — safe to call unconditionally
            // for unauthenticated/pending/error status alike, same as the
            // TUI's `if status["status"] != "authenticated": auth.start`.
            if (start)
                co_await Rpc::authStart(*client);
            else
                authStates_.setSignInNeeded(client->sourceId());
        }
    } catch (const std::exception& e) {
        // std::exception, not Rpc::RpcCallException: also catches
        // Rpc::ProtocolParseError (a well-formed JSON-RPC response whose
        // *content* doesn't match the protocol schema — e.g. a field typed
        // wrong) — same std::runtime_error base, e.what() carries the same
        // message either way (RpcCallException's constructor sets it from
        // error.message directly). A failure here is auth.getStatus/
        // auth.start itself erroring, distinct from the backend's own auth
        // flow later failing asynchronously via auth/statusChanged (handled
        // in wire()). Both must be visible: this used to only catch
        // RpcCallException and silently swallow anything else, which is
        // exactly how a Retry click could look like it did nothing.
        const QString message = QString::fromStdString(e.what());
        qCWarning(lcSourceSession) << "auth.getStatus/auth.start failed for" << client->sourceId() << ":" << message;
        messages_.failure(client->sourceName(), e);
    }
}

Rpc::Task<QString> SourceSession::submitForm(QString sourceId, QJsonObject fields)
{
    QMap<QString, QString> form;
    for (auto it = fields.constBegin(); it != fields.constEnd(); ++it)
        form.insert(it.key(), it.value().toString());
    SubmitParams params;
    params.form = form;
    return submit(std::move(sourceId), std::move(params));
}

Rpc::Task<QString> SourceSession::submitBrowser(QString sourceId, AuthBrowserResult result)
{
    SubmitParams params;
    params.browser = std::move(result);
    return submit(std::move(sourceId), std::move(params));
}

Rpc::Task<QString> SourceSession::submit(QString sourceId, SubmitParams params)
{
    Rpc::RpcClient* client = sourceManager_.client(sourceId);
    if (client == nullptr)
        co_return QString();
    try {
        co_await Rpc::authSubmit(*client, params);
    } catch (const std::exception& e) {
        const QString message = QString::fromStdString(e.what());
        qCWarning(lcSourceSession) << "auth.submit failed for" << sourceId << ":" << message;
        messages_.failure(client->sourceName(), e);
        co_return message;
    }
    co_return QString();
}

bool SourceSession::wake(const QString& sourceId)
{
    if (!sourceManager_.isDeferred(sourceId))
        return false;
    sourceManager_.startDeferred(sourceId);
    return true;
}

QJsonObject SourceSession::capabilities(const QString& sourceId) const
{
    const Rpc::RpcClient* client = sourceManager_.client(sourceId);
    return client != nullptr && client->available() ? client->capabilities() : QJsonObject();
}

bool SourceSession::canSignOut(const QString& sourceId) const
{
    const Rpc::RpcClient* client = sourceManager_.client(sourceId);
    return client != nullptr && client->available()
        && client->capabilities().value(QStringLiteral("auth")).toObject().value(QStringLiteral("required")).toBool()
        && !authStates_.state(sourceId).hasProblem;
}

Rpc::Task<QString> SourceSession::signOut(QString sourceId)
{
    Rpc::RpcClient* client = sourceManager_.client(sourceId);
    if (client == nullptr)
        co_return QString();
    try {
        co_await Rpc::authLogout(*client);
    } catch (const std::exception& e) {
        const QString message = QString::fromStdString(e.what());
        qCWarning(lcSourceSession) << "auth.logout failed for" << sourceId << ":" << message;
        messages_.failure(client->sourceName(), e);
        co_return message;
    }
    // auth.logout sends no notification.
    authStates_.setSignedOut(sourceId);
    co_return QString();
}

} // namespace App
