#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QVariantList>

#include <functional>
#include <optional>

#include "Feed.h"
#include "ReleaseFeed.h"

namespace Config {
class Settings;
}
namespace I18n {
class Translator;
}
namespace Update {
class UpdateChecker;
class UpdateDownloader;
}

namespace ViewModel {

// An update of the app, for the views, one step after another: what's new
// (install or skip), the download, and the file handed to the platform to
// install. The desktop's update dialog and the mobile front's Update page
// show the same, and the platform does the one step that's its own
// (Update::Installer on the desktop, Android's package installer or a
// store's update flow on Android).
//
// Plain types only, and a notify signal of its own for each property: the
// mobile front reaches it through a Qt Remote Objects replica
// (fronts/mobile/src/Remote/Host.cpp), which carries no other.
class UpdateScreen : public QObject {
    Q_OBJECT
    // Step: what the view shows.
    Q_PROPERTY(int step READ step NOTIFY stepChanged)
    // How this run gets the update (Via).
    Q_PROPERTY(int via READ via NOTIFY viaChanged)
    // The newest version, its release page, the running version ("0.6.0 of
    // 12 September 2026"), and every release's notes since, newest first, as
    // Markdown.
    Q_PROPERTY(QString version READ version NOTIFY versionChanged)
    Q_PROPERTY(QString releasePage READ releasePage NOTIFY releasePageChanged)
    Q_PROPERTY(QString currentVersionText READ currentVersionText NOTIFY currentVersionTextChanged)
    Q_PROPERTY(QString notes READ notes NOTIFY notesChanged)
    // Release highlight slides for the offered releases:
    // [{id, seed, title, text, art}].
    Q_PROPERTY(QVariantList slides READ slides NOTIFY slidesChanged)
    // Why this run can't install by itself (Via::ReleasePage), for the user.
    Q_PROPERTY(QString unavailableReason READ unavailableReason NOTIFY unavailableReasonChanged)
    // An update is known and not skipped, offered or not: a view may point
    // at it (reopen()).
    Q_PROPERTY(bool available READ available NOTIFY availableChanged)
    // The download: 0..1, or -1 until the size is known; "3 MB of 40 MB ·
    // about 20 s left".
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(QString progressText READ progressText NOTIFY progressTextChanged)
    // Step::Ready: the file for the platform to install.
    Q_PROPERTY(QString downloadedFile READ downloadedFile NOTIFY downloadedFileChanged)
    // Step::Failed: what went wrong.
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)
    // A check asked for by hand is under way; its outcome when nothing is
    // offered (up to date, or the check failed): a heading and rich text.
    Q_PROPERTY(bool checking READ checking NOTIFY checkingChanged)
    Q_PROPERTY(QString checkHeading READ checkHeading NOTIFY checkHeadingChanged)
    Q_PROPERTY(QString checkText READ checkText NOTIFY checkTextChanged)
    // That outcome is a failure, not "up to date".
    Q_PROPERTY(bool checkFailed READ checkFailed NOTIFY checkFailedChanged)
    // checkText as plain text.
    Q_PROPERTY(QString checkDetail READ checkDetail NOTIFY checkDetailChanged)
    // Where it all stands, in a line of plain text for the About pages: a check
    // under way, the update known, a check's outcome, or what there is to do.
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)

public:
    enum Step {
        None, // nothing to show
        Offer, // what's new: install or skip
        Downloading,
        Ready, // downloaded, for the platform to install
        Installing, // the platform has it (or the store's flow runs)
        Failed,
    };
    Q_ENUM(Step)

    enum Via {
        Here, // downloaded and installed by the app
        Store, // the store the app came from updates it
        ReleasePage, // the user downloads it from the release page
    };
    Q_ENUM(Via)

    explicit UpdateScreen(Update::UpdateChecker& checker, QObject* parent = nullptr);
    ~UpdateScreen() override;

    // Optional highlights feed and settings (when unset, behaves without slides).
    void setHighlights(Highlights::Feed* feed, Config::Settings& settings, I18n::Translator* translator = nullptr);
    void setTranslator(I18n::Translator* translator);
    void setSlidesWaitMs(int ms) { slidesWaitMs_ = ms; }

    // checkAutomatically() for a build between releases too: one trying an
    // update from a feed of its own.
    void setCheckDevBuilds(bool check) { checkDevBuilds_ = check; }
    bool checkDevBuilds() const { return checkDevBuilds_; }
    // Where a release's file is downloaded to (Via::Here).
    void setDownloadPath(std::function<QString(const Update::Release&)> path) { downloadPath_ = std::move(path); }

    int step() const { return step_; }
    int via() const { return via_; }
    QString version() const;
    QString releasePage() const;
    QString currentVersionText() const;
    QString notes() const { return notes_; }
    QVariantList slides() const { return slides_; }
    QString unavailableReason() const { return unavailableReason_; }
    bool available() const { return update_.has_value(); }
    double progress() const { return progress_; }
    QString progressText() const { return progressText_; }
    QString downloadedFile() const { return downloadedFile_; }
    QString error() const { return error_; }
    bool checking() const { return checking_; }
    QString checkHeading() const { return checkHeading_; }
    QString checkText() const { return checkText_; }
    bool checkFailed() const { return checkFailed_; }
    QString checkDetail() const;
    QString status() const;
    // The offer itself (desktop: the dialog lays the notes out by release).
    const std::optional<Update::PendingUpdate>& pendingUpdate() const { return update_; }

    // "3 October 2026".
    static QString releaseDate(const QDate& date);

public slots:
    // Asked for by hand: an update is offered even if skipped, and the
    // outcome is told (checkHeading/checkText) when there's none.
    void check();
    // At startup, a while in: not for a build between releases, and a
    // skipped version stays quiet.
    void checkAutomatically();
    // This run can't install by itself: the release page instead, `reason`
    // said with the offer (empty: nothing to say).
    void setInstallUnavailable(const QString& reason);
    // The store the app came from has `versionCode` (Android's): that's
    // offered, with the notes of the releases up to it. Via::Store.
    void offerStoreVersion(int versionCode, bool manual);
    // A store's check found nothing (`error` empty) or failed.
    void reportStoreCheck(const QString& error, bool manual);
    // Via::Here: the download. Via::Store: Installing (the view starts the
    // store's flow). Again from Failed.
    void install();
    void skip();
    // The known update, offered again after close().
    void reopen();
    // The view opened the release page (for statistics).
    void releasePageOpened();
    // The user went through the slides, if there are any: remember as seen and emit
    // stepTaken("slides_seen") once per offer.
    void slidesSeen();
    // Retranslates slides and notes into the current language.
    void retranslate();
    // Backs out at any step: a download is cancelled, a file not handed on
    // is removed. The update stays known (available).
    void close();
    // The platform took the file (Installing), or couldn't; or the user
    // turned the system's question down (back to Ready, the file kept;
    // Via::Store: back to Offer).
    void installStarted();
    void installFailed(const QString& error);
    void installCancelled();
    // The outcome of a check is told: forget it.
    void clearCheck();

signals:
    void stepChanged();
    void viaChanged();
    void versionChanged();
    void releasePageChanged();
    void currentVersionTextChanged();
    void notesChanged();
    void slidesChanged();
    void unavailableReasonChanged();
    void availableChanged();
    void progressChanged();
    void progressTextChanged();
    void downloadedFileChanged();
    void errorChanged();
    void checkingChanged();
    void checkHeadingChanged();
    void checkTextChanged();
    void checkDetailChanged();
    void checkFailedChanged();
    void statusChanged();
    // An update for the view to show: found at startup or asked for.
    void offered(bool manual);
    // A step taken, for statistics: "install", "install_launched",
    // "failed", "release_page", "slides_seen".
    void stepTaken(const QString& step);

private:
    struct PendingOffer {
        Update::PendingUpdate update;
        bool fromStore = false;
        bool manual = false;
    };

    void takeUpdate(const Update::PendingUpdate& update, bool manual);
    void finishOffer(const Update::PendingUpdate& update, bool fromStore, bool manual, QList<Highlights::Slide> slides);
    void cancelSlidesFetch();
    void takeCheckOutcome(const QString& heading, const QString& text, bool manual, bool failed);
    void setStep(Step step);
    // Each property of a group its own signal (see the class' comment).
    void emitOfferChanged();
    void emitStepChanged();
    void emitProgressChanged();
    void emitCheckingChanged();
    void showProgress(qint64 received, qint64 total, int secondsLeft);
    void fail(const QString& error);
    void discardDownload();

    Update::UpdateChecker& checker_;
    Update::UpdateDownloader* downloader_ = nullptr;
    QPointer<Highlights::Feed> highlightsFeed_;
    Config::Settings* settings_ = nullptr;
    QPointer<I18n::Translator> translator_;
    QPointer<Highlights::Request> slidesFetch_;
    std::optional<PendingOffer> pendingOffer_;
    int slidesWaitMs_ = Highlights::Feed::kWaitMs;
    std::function<QString(const Update::Release&)> downloadPath_;
    std::optional<Update::PendingUpdate> update_;
    QList<Highlights::Slide> rawSlides_;
    QVariantList slides_;
    bool slidesSeenEmitted_ = false;
    // offerStoreVersion() waits for the feed's notes.
    std::optional<Update::Version> storeVersion_;
    bool storeManual_ = false;
    bool checkDevBuilds_ = false;
    Step step_ = None;
    Via via_ = Here;
    Via defaultVia_ = Here;
    QString notes_;
    QString unavailableReason_;
    double progress_ = -1;
    QString progressText_;
    QString downloadedFile_;
    // Handed to the installer: kept on the way out.
    QString installingFile_;
    QString error_;
    bool checking_ = false;
    QString checkHeading_;
    QString checkText_;
    bool checkFailed_ = false;
};

} // namespace ViewModel
