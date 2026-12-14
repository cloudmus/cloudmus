#include "Session.h"

#include <QLoggingCategory>
#include <QSet>

#include <algorithm>

#include "ProxyTunnel.h"

Q_LOGGING_CATEGORY(lcSignIn, "cloudmus.signin")

namespace SignIn {

Session::Session(
    AuthMethod method, QString title, Net::Connection connection, std::unique_ptr<Engine> engine, QObject* parent)
    : QObject(parent)
    , method_(std::move(method))
    , title_(std::move(title))
    , connection_(std::move(connection))
    , engine_(std::move(engine))
{
    connect(engine_.get(), &Engine::pageFinished, this, [this](const QUrl& url) {
        if (over_ || reachedUrl_)
            return;
        lastUrl_ = url.toString(QUrl::FullyEncoded);
        engine_->askCookies(method_.cookieUrls.value_or(QStringList()));
    });
    connect(engine_.get(), &Engine::reached, this, [this](const QString& url) {
        if (over_ || reachedUrl_)
            return;
        reachedUrl_ = url;
        engine_->askCookies(method_.cookieUrls.value_or(QStringList()));
    });
    connect(engine_.get(), &Engine::cookies, this, &Session::handleCookies);
    connect(engine_.get(), &Engine::closed, this, [this]() {
        if (over_)
            return;
        over_ = true;
        emit cancelled();
    });
    connect(engine_.get(), &Engine::failed, this, &Session::fail);
}

Session::~Session() = default;

void Session::start()
{
    Request request;
    request.url = QUrl(method_.url.value_or(QString()));
    request.title = title_;
    request.doneUrlPrefix = method_.doneUrlPrefix.value_or(QString());
    // Sign-in pages only over an encrypted connection.
    if (request.url.scheme() != QStringLiteral("https") || request.url.host().isEmpty()) {
        fail(tr("The sign-in page's address isn't a secure one."));
        return;
    }
    std::optional<QNetworkProxy> proxy;
    switch (connection_.mode) {
        case Net::Connection::Mode::System:
            // The backend goes by the environment; a browser may not.
            proxy = Net::environmentProxy(request.url);
            break;
        case Net::Connection::Mode::Direct:
            request.route = Request::Route::Direct;
            break;
        case Net::Connection::Mode::Proxy:
            proxy = Net::networkProxy(*connection_.proxy);
            break;
    }
    if (proxy) {
        tunnel_ = std::make_unique<Net::ProxyTunnel>(*proxy);
        // Nothing may go past the source's proxy.
        if (!tunnel_->listen()) {
            fail(tr("Couldn't connect the sign-in page through the source's proxy."));
            return;
        }
        request.route = Request::Route::Proxy;
        request.proxyPort = tunnel_->port();
    }
    // The host alone: the rest of an address may hold secrets.
    qCInfo(lcSignIn).noquote() << "sign-in at" << request.url.host();
    engine_->start(request);
}

void Session::raise() { engine_->raise(); }

void Session::handleCookies(const QMap<QString, QString>& headers, const QString& userAgent)
{
    if (over_ || (!reachedUrl_ && !isSignedIn(headers)))
        return;
    over_ = true;
    AuthBrowserResult result;
    result.finalUrl = reachedUrl_.value_or(lastUrl_);
    result.userAgent = userAgent;
    for (const QString& url : method_.cookieUrls.value_or(QStringList()))
        result.cookies.insert(url, headers.value(url));
    qCInfo(lcSignIn) << "signed in";
    emit finished(result);
}

bool Session::isSignedIn(const QMap<QString, QString>& headers) const
{
    const QStringList wanted = method_.doneCookies.value_or(QStringList());
    const QStringList urls = method_.cookieUrls.value_or(QStringList());
    if (wanted.isEmpty() || urls.isEmpty())
        return false;
    QSet<QString> names;
    for (const QString& pair : headers.value(urls.first()).split(QLatin1Char(';'))) {
        if (const qsizetype equals = pair.indexOf(QLatin1Char('=')); equals > 0)
            names.insert(pair.left(equals).trimmed());
    }
    return std::all_of(wanted.cbegin(), wanted.cend(), [&names](const QString& name) { return names.contains(name); });
}

void Session::fail(const QString& error)
{
    if (over_)
        return;
    over_ = true;
    qCWarning(lcSignIn).noquote() << "sign-in failed:" << error;
    emit failed(error);
}

} // namespace SignIn
