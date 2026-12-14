#pragma once

#include <QList>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

#include "ReleaseFeed.h"

class QNetworkReply;

namespace Config {
class Settings;
}

namespace Update {

// One download of the releases feed: the URLs in order, until one answers.
// Deleting it cancels.
class FeedFetch : public QObject {
    Q_OBJECT

public:
    FeedFetch(QNetworkAccessManager& network, QList<QUrl> urls, QString currentVersion, QObject* parent);
    ~FeedFetch() override;

signals:
    void finished(const QByteArray& feed);
    // Why the last URL failed, to show to the user.
    void failed(const QString& error);

private:
    void next();
    void handleReply();

    QNetworkAccessManager& network_;
    QList<QUrl> urls_;
    QString currentVersion_;
    QPointer<QNetworkReply> reply_;
};

// Asks GitHub's releases whether there is something newer than the running
// version. An automatic check (at startup) stays quiet unless it finds an
// update the user hasn't skipped; a manual one (the menu) reports every
// outcome, a skipped version included.
class UpdateChecker : public QObject {
    Q_OBJECT

public:
    explicit UpdateChecker(
        Config::Settings& settings, QObject* parent = nullptr, QNetworkAccessManager* network = nullptr);

    // No `feedUrl`: GitHub's releases. That is the releases.json the latest
    // release carries (.github/workflows/release.yml), since a file download
    // doesn't count against the API's 60 requests an hour per address, which
    // others behind the same address can use up; the API when there's no
    // such file. `fallbackUrl` is asked when `feedUrl` fails.
    void configure(QString currentVersion, QUrl feedUrl = { }, QString assetSuffix = platformAssetSuffix(),
        QUrl fallbackUrl = { });
    // The feed, from wherever configure() said. The caller deletes it.
    FeedFetch* fetchFeed(QObject* parent);

    QString currentVersion() const { return currentVersion_; }
    QUrl feedUrl() const { return feedUrl_; }
    // Built between release tags (see Update::Version): not checked at
    // startup, as a developer's own build would always be "outdated".
    bool isDevBuild() const;
    QNetworkAccessManager* network() const { return network_; }

    // A check already running is not started again; its outcome then goes
    // out as manual if either asked for that.
    void check(bool manual);
    // Not offered at startup any more; a newer version will be.
    void skip(const QString& version);
    QString skippedVersion() const;

signals:
    void updateAvailable(const Update::PendingUpdate& update, bool manual);
    // Manual checks only. `own`: the release this version is, or was built
    // on top of, if the feed has it.
    void upToDate(const std::optional<Update::Release>& own);
    void checkFailed(const QString& error, bool manual);

private:
    void handleFeed(const QByteArray& feed);
    void fail(const QString& error);
    bool takeManual();

    Config::Settings& settings_;
    QNetworkAccessManager ownedNetwork_;
    QNetworkAccessManager* network_;
    QString currentVersion_;
    QUrl feedUrl_;
    QUrl fallbackUrl_;
    QString assetSuffix_;
    QPointer<FeedFetch> fetch_;
    bool manual_ = false;
};

} // namespace Update
