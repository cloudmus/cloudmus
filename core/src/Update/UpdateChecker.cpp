#include "UpdateChecker.h"

#include <QDateTime>
#include <QLocale>
#include <QLoggingCategory>
#include <QNetworkReply>
#include <QNetworkRequest>

#include "Settings.h"

namespace Update {

namespace {
Q_LOGGING_CATEGORY(lcUpdate, "cloudmus.update")

// When GitHub will answer again, if `reply` is its refusal for too many
// requests; an invalid time when it doesn't say.
std::optional<QDateTime> rateLimitedUntil(const QNetworkReply& reply, int status)
{
    if (status != 403 && status != 429)
        return std::nullopt;
    bool ok = false;
    const int retryAfter = reply.rawHeader("Retry-After").toInt(&ok);
    if (ok)
        return QDateTime::currentDateTime().addSecs(retryAfter);
    // A 403 can be a plain refusal too.
    if (reply.rawHeader("X-RateLimit-Remaining") != "0")
        return status == 429 ? std::optional(QDateTime()) : std::nullopt;
    const qint64 reset = reply.rawHeader("X-RateLimit-Reset").toLongLong(&ok);
    return ok ? QDateTime::fromSecsSinceEpoch(reset) : QDateTime();
}
} // namespace

FeedFetch::FeedFetch(QNetworkAccessManager& network, QList<QUrl> urls, QString currentVersion, QObject* parent)
    : QObject(parent)
    , network_(network)
    , urls_(std::move(urls))
    , currentVersion_(std::move(currentVersion))
{
    next();
}

FeedFetch::~FeedFetch()
{
    if (!reply_)
        return;
    reply_->disconnect(this);
    reply_->abort();
    reply_->deleteLater();
}

void FeedFetch::next()
{
    QNetworkRequest request(urls_.takeFirst());
    request.setRawHeader("Accept", "application/vnd.github+json");
    request.setHeader(QNetworkRequest::UserAgentHeader, QStringLiteral("CloudMus/%1").arg(currentVersion_));
    request.setTransferTimeout(20000);
    qCDebug(lcUpdate).noquote() << "asking" << request.url().toString();
    reply_ = network_.get(request);
    connect(reply_, &QNetworkReply::finished, this, &FeedFetch::handleReply);
}

void FeedFetch::handleReply()
{
    QNetworkReply* reply = reply_;
    reply_ = nullptr;
    reply->deleteLater();

    const int status = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
    if (reply->error() == QNetworkReply::NoError && status >= 200 && status < 300) {
        emit finished(reply->readAll());
        return;
    }
    // The status goes first: over HTTP/2 there's no reason phrase, and
    // errorString() ends at "server replied:".
    QString error;
    if (const std::optional<QDateTime> until = rateLimitedUntil(*reply, status)) {
        error = until->isValid()
            ? UpdateChecker::tr("GitHub is limiting requests from your network address. Try again after %1.")
                  .arg(QLocale().toString(until->toLocalTime().time(), QLocale::ShortFormat))
            : UpdateChecker::tr("GitHub is limiting requests from your network address. Try again later.");
    } else if (status != 0 && (status < 200 || status >= 300)) {
        error = UpdateChecker::tr("The server answered with HTTP %1").arg(status);
    } else {
        error = reply->errorString();
    }
    qCWarning(lcUpdate).noquote() << reply->url().toString() << "failed:" << status << error;
    if (urls_.isEmpty())
        emit failed(error);
    else
        next();
}

UpdateChecker::UpdateChecker(Config::Settings& settings, QObject* parent, QNetworkAccessManager* network)
    : QObject(parent)
    , settings_(settings)
    , network_(network != nullptr ? network : &ownedNetwork_)
{
}

void UpdateChecker::configure(QString currentVersion, QUrl feedUrl, QString assetSuffix, QUrl fallbackUrl)
{
    if (feedUrl.isEmpty()) {
        feedUrl = QUrl(QStringLiteral("https://github.com/cloudmus/cloudmus/releases/latest/download/releases.json"));
        fallbackUrl = QUrl(QStringLiteral("https://api.github.com/repos/cloudmus/cloudmus/releases?per_page=30"));
    }
    currentVersion_ = std::move(currentVersion);
    feedUrl_ = std::move(feedUrl);
    fallbackUrl_ = std::move(fallbackUrl);
    assetSuffix_ = std::move(assetSuffix);
}

FeedFetch* UpdateChecker::fetchFeed(QObject* parent)
{
    QList<QUrl> urls { feedUrl_ };
    if (!fallbackUrl_.isEmpty())
        urls.append(fallbackUrl_);
    return new FeedFetch(*network_, std::move(urls), currentVersion_, parent);
}

bool UpdateChecker::isDevBuild() const
{
    const std::optional<Version> version = parseVersion(currentVersion_);
    return !version || version->dev;
}

void UpdateChecker::check(bool manual)
{
    manual_ = manual_ || manual;
    if (fetch_)
        return;
    qCDebug(lcUpdate).noquote() << "checking for a version after" << currentVersion_
                                << (manual_ ? "(asked for)" : "(scheduled)");
    fetch_ = fetchFeed(this);
    connect(fetch_, &FeedFetch::finished, this, &UpdateChecker::handleFeed);
    connect(fetch_, &FeedFetch::failed, this, &UpdateChecker::fail);
}

void UpdateChecker::skip(const QString& version) { settings_.setSkippedUpdateVersion(version); }

QString UpdateChecker::skippedVersion() const { return settings_.skippedUpdateVersion(); }

bool UpdateChecker::takeManual()
{
    // The check is over: the next one starts a fetch of its own.
    fetch_->deleteLater();
    fetch_ = nullptr;
    return std::exchange(manual_, false);
}

void UpdateChecker::fail(const QString& error)
{
    const bool manual = takeManual();
    qCWarning(lcUpdate).noquote() << "check failed:" << error;
    emit checkFailed(error, manual);
}

void UpdateChecker::handleFeed(const QByteArray& feed)
{
    const bool manual = takeManual();
    const std::optional<QList<Release>> releases = parseReleases(feed, assetSuffix_);
    const std::optional<Version> current = parseVersion(currentVersion_);
    if (!releases || !current) {
        const QString error = !releases ? tr("Unexpected answer from GitHub")
                                        : tr("Unknown version of this build: %1").arg(currentVersion_);
        qCWarning(lcUpdate).noquote() << "check failed:" << error;
        emit checkFailed(error, manual);
        return;
    }
    qCDebug(lcUpdate).noquote() << "the feed has" << releases->size() << "installable releases, the newest"
                                << (releases->isEmpty() ? QStringLiteral("none") : releases->first().name);
    const std::optional<PendingUpdate> update = pendingUpdate(*releases, *current);
    if (!update) {
        qCDebug(lcUpdate).noquote() << currentVersion_ << "is up to date";
        if (manual)
            emit upToDate(releaseOf(*releases, *current));
        return;
    }
    const Release& latest = update->latest();
    if (!manual && latest.name == settings_.skippedUpdateVersion()) {
        qCDebug(lcUpdate).noquote() << latest.name << "is out, but the user skipped it";
        return;
    }
    qCDebug(lcUpdate).noquote() << latest.name << "is out," << update->releases.size() << "release(s) since"
                                << currentVersion_ << "|" << latest.assetName << latest.assetSize << "bytes at"
                                << latest.assetUrl.toString();
    emit updateAvailable(*update, manual);
}

} // namespace Update
