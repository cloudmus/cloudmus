#include "BrowserSignIn.h"

#include "AuthStates.h"
#include "ProxyRouting.h"
#include "RpcClient.h"
#include "Session.h"
#include "Settings.h"
#include "SourceManager.h"
#include "SourcePage.h"

namespace SignIn {

namespace {
const QString kBrowser = QStringLiteral("browser");
}

BrowserSignIn::BrowserSignIn(Config::Settings& settings, Rpc::AuthStates& authStates, Rpc::SourceManager& sourceManager,
    ViewModel::SourcePage& sourcePage, QObject* parent)
    : QObject(parent)
    , settings_(settings)
    , authStates_(authStates)
    , sourceManager_(sourceManager)
    , sourcePage_(sourcePage)
{
    // Signed in another way, or called off: the window has nothing left to do.
    connect(&authStates_, &Rpc::AuthStates::changed, this, [this](const QString& sourceId) {
        if (!authStates_.state(sourceId).method({ kBrowser }))
            drop(sourceId);
    });
    connect(&sourceManager_, &Rpc::SourceManager::sourceStopped, this, &BrowserSignIn::drop);
    connect(&sourceManager_, &Rpc::SourceManager::sourceCrashed, this, &BrowserSignIn::drop);
}

BrowserSignIn::~BrowserSignIn()
{
    // Now, while what they report to is still there.
    qDeleteAll(std::exchange(sessions_, {}));
}

void BrowserSignIn::setBrowser(Browser browser)
{
    browser_ = std::move(browser);
    emit availableChanged();
}

void BrowserSignIn::setInstallable(const QString& command)
{
    installable_ = true;
    installCommand_ = command;
    emit availableChanged();
}

BrowserSignIn::Offer BrowserSignIn::offer(const QString& sourceId) const
{
    const bool installable
        = !browser_.make && installable_ && authStates_.state(sourceId).method({ kBrowser }).has_value();
    return { isAvailable(sourceId), isOpen(sourceId), installable, installable ? installCommand_ : QString() };
}

bool BrowserSignIn::isAvailable(const QString& sourceId) const
{
    return browser_.make && authStates_.state(sourceId).method({ kBrowser })
        && (browser_.takesProxy || Net::connectionFor(settings_, sourceId).mode != Net::Connection::Mode::Proxy);
}

void BrowserSignIn::start(const QString& sourceId)
{
    if (Session* session = sessions_.value(sourceId)) {
        session->raise();
        return;
    }
    if (!isAvailable(sourceId))
        return;
    std::unique_ptr<Engine> engine = browser_.make();
    if (!engine) {
        emit failed(sourceId, Engine::couldNotOpen());
        return;
    }
    const Rpc::RpcClient* client = sourceManager_.client(sourceId);
    auto* session = new Session(*authStates_.state(sourceId).method({ kBrowser }),
        tr("Sign in to %1").arg(client != nullptr ? client->sourceName() : sourceId),
        Net::connectionFor(settings_, sourceId), std::move(engine), this);
    sessions_.insert(sourceId, session);
    emit openChanged(sourceId, true);

    connect(session, &Session::finished, this, [this, sourceId](const AuthBrowserResult& result) {
        drop(sourceId);
        sourcePage_.submitBrowser(sourceId, result.toJson());
    });
    connect(session, &Session::cancelled, this, [this, sourceId]() { drop(sourceId); });
    connect(session, &Session::failed, this, [this, sourceId](const QString& error) {
        drop(sourceId);
        emit failed(sourceId, error);
    });
    session->start();
}

void BrowserSignIn::cancel(const QString& sourceId) { drop(sourceId); }

void BrowserSignIn::drop(const QString& sourceId)
{
    Session* session = sessions_.take(sourceId);
    if (session == nullptr)
        return;
    // Later: it may be the one telling.
    session->disconnect(this);
    session->deleteLater();
    emit openChanged(sourceId, false);
}

} // namespace SignIn
