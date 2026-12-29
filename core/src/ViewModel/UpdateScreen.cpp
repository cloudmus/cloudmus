#include "UpdateScreen.h"

#include <QFile>
#include <QLoggingCategory>
#include <QRegularExpression>

#include <algorithm>
#include <utility>

#include "Rules.h"
#include "Translator.h"
#include "UpdateChecker.h"
#include "UpdateDownloader.h"

namespace ViewModel {

namespace {

Q_LOGGING_CATEGORY(lcUpdate, "cloudmus.update")

QString bold(const QString& text) { return QStringLiteral("<b>%1</b>").arg(text.toHtmlEscaped()); }

bool sameReleaseVersions(const QList<Update::Release>& a, const QList<Update::Release>& b)
{
    return a.size() == b.size()
        && std::equal(a.cbegin(), a.cend(), b.cbegin(),
            [](const Update::Release& lhs, const Update::Release& rhs) { return lhs.version == rhs.version; });
}

} // namespace

UpdateScreen::UpdateScreen(Update::UpdateChecker& checker, QObject* parent)
    : QObject(parent)
    , checker_(checker)
{
    connect(&checker_, &Update::UpdateChecker::updateAvailable, this,
        [this](const Update::PendingUpdate& update, bool manual) {
            if (storeVersion_) {
                // Only what the store has: GitHub may be ahead of it.
                Update::PendingUpdate store = update;
                store.releases.removeIf(
                    [this](const Update::Release& release) { return release.version > *storeVersion_; });
                if (store.releases.isEmpty()) {
                    Update::Release release;
                    release.version = *storeVersion_;
                    release.name = storeVersion_->toString();
                    store.releases.append(release);
                }
                takeUpdate(store, storeManual_);
                return;
            }
            takeUpdate(update, manual);
        });
    connect(&checker_, &Update::UpdateChecker::upToDate, this, [this](const std::optional<Update::Release>& own) {
        if (storeVersion_) {
            // The feed is behind the store, or the store is ahead of a
            // dev build: what the store says, with no notes.
            Update::PendingUpdate store;
            Update::Release release;
            release.version = *storeVersion_;
            release.name = storeVersion_->toString();
            store.releases.append(release);
            if (own)
                store.currentPublished = own->published;
            takeUpdate(store, storeManual_);
            return;
        }
        QString text = tr("Version %1 is the latest one.").arg(bold(checker_.currentVersion()));
        if (own && own->published.isValid()) {
            const QString date = releaseDate(own->published);
            // A build between releases has no date of its own.
            text += checker_.isDevBuild() ? tr(" It's built on %1, released on %2.").arg(bold(own->name), date)
                                          : tr(" Released on %1.").arg(date);
        }
        takeCheckOutcome(tr("CloudMus is up to date"), text, true, false);
    });
    connect(&checker_, &Update::UpdateChecker::checkFailed, this, [this](const QString& error, bool manual) {
        if (storeVersion_) {
            // No notes to be had: the store's version alone.
            Update::PendingUpdate store;
            Update::Release release;
            release.version = *storeVersion_;
            release.name = storeVersion_->toString();
            store.releases.append(release);
            takeUpdate(store, storeManual_);
            return;
        }
        takeCheckOutcome(tr("Couldn't check for updates"), error.toHtmlEscaped(), manual, true);
    });
}

UpdateScreen::~UpdateScreen()
{
    cancelSlidesFetch();
    discardDownload();
}

void UpdateScreen::setHighlights(Highlights::Feed* feed, Config::Settings& settings, I18n::Translator* translator)
{
    highlightsFeed_ = feed;
    settings_ = &settings;
    if (translator != nullptr)
        setTranslator(translator);
}

void UpdateScreen::setTranslator(I18n::Translator* translator)
{
    if (translator_ == translator)
        return;
    if (translator_ != nullptr)
        disconnect(translator_, &I18n::Translator::languageChanged, this, &UpdateScreen::retranslate);
    translator_ = translator;
    if (translator_ != nullptr)
        connect(translator_, &I18n::Translator::languageChanged, this, &UpdateScreen::retranslate);
}

QString UpdateScreen::version() const { return update_ ? update_->latest().name : QString(); }

QString UpdateScreen::releasePage() const { return update_ ? update_->latest().pageUrl.toString() : QString(); }

QString UpdateScreen::currentVersionText() const
{
    const QDate date = update_ ? update_->currentPublished : QDate();
    // Not "%1 of %2", the download's: a date takes other words in a translation.
    return date.isValid() ? tr("%1 from %2").arg(checker_.currentVersion(), releaseDate(date))
                          : checker_.currentVersion();
}

QString UpdateScreen::checkDetail() const
{
    static const QRegularExpression tag(QStringLiteral("<[^>]*>"));
    QString text = checkText_;
    return text.remove(tag)
        .replace(QLatin1String("&lt;"), QLatin1String("<"))
        .replace(QLatin1String("&gt;"), QLatin1String(">"))
        .replace(QLatin1String("&quot;"), QLatin1String("\""))
        .replace(QLatin1String("&amp;"), QLatin1String("&"));
}

QString UpdateScreen::status() const
{
    if (checking_)
        return tr("Checking…");
    if (update_)
        return tr("Version %1 is out").arg(version());
    if (checkFailed_)
        return checkHeading_ + QStringLiteral(". ") + checkDetail();
    if (!checkText_.isEmpty())
        return checkDetail();
    return tr("See if there's a newer version");
}

QString UpdateScreen::releaseDate(const QDate& date) { return Update::releaseDate(date); }

void UpdateScreen::check()
{
    if (step_ == Downloading || step_ == Installing)
        return; // the answer is on screen already
    if (pendingOffer_) {
        pendingOffer_->manual = true;
        checkHeading_.clear();
        checkText_.clear();
        checkFailed_ = false;
        checking_ = true;
        emitCheckingChanged();
        return;
    }
    clearCheck();
    checking_ = true;
    emitCheckingChanged();
    checker_.check(true);
}

void UpdateScreen::checkAutomatically()
{
    if (checker_.isDevBuild() && !checkDevBuilds_) {
        qCDebug(lcUpdate) << "a build between releases: not checked at startup";
        return;
    }
    if (pendingOffer_)
        return;
    checker_.check(false);
}

void UpdateScreen::setInstallUnavailable(const QString& reason)
{
    defaultVia_ = ReleasePage;
    unavailableReason_ = reason;
    if (update_ && via_ == Here) {
        via_ = ReleasePage;
        emitOfferChanged();
    }
}

void UpdateScreen::offerStoreVersion(int versionCode, bool manual)
{
    const std::optional<Update::Version> version = Update::versionFromCode(versionCode);
    const std::optional<Update::Version> current = Update::parseVersion(checker_.currentVersion());
    if (!version || (current && *version <= *current)) {
        reportStoreCheck(QString(), manual);
        return;
    }
    if (pendingOffer_ && pendingOffer_->fromStore && pendingOffer_->update.latest().version == *version) {
        pendingOffer_->manual = pendingOffer_->manual || manual;
        if (pendingOffer_->manual) {
            checkHeading_.clear();
            checkText_.clear();
            checkFailed_ = false;
            checking_ = true;
            emitCheckingChanged();
        }
        return;
    }
    const bool wasManual = pendingOffer_ && pendingOffer_->manual;
    cancelSlidesFetch();
    pendingOffer_.reset();
    qCDebug(lcUpdate).noquote() << "the store has" << version->toString() << "(code" << versionCode << ")";
    const bool samePendingStore = storeVersion_ && *storeVersion_ == *version;
    storeVersion_ = version;
    storeManual_ = (samePendingStore && storeManual_) || manual || wasManual;
    if (storeManual_) {
        checking_ = true;
        emitCheckingChanged();
    }
    // For the notes: manual, so a skipped version is still reported here.
    checker_.check(true);
}

void UpdateScreen::reportStoreCheck(const QString& error, bool manual)
{
    const bool wasManual = pendingOffer_ && pendingOffer_->manual;
    cancelSlidesFetch();
    pendingOffer_.reset();
    const bool effectiveManual = manual || wasManual;
    if (!error.isEmpty()) {
        qCWarning(lcUpdate).noquote() << "the store's check failed:" << error;
        takeCheckOutcome(tr("Couldn't check for updates"), error.toHtmlEscaped(), effectiveManual, true);
        return;
    }
    takeCheckOutcome(tr("CloudMus is up to date"),
        tr("Version %1 is the latest one.").arg(bold(checker_.currentVersion())), effectiveManual, false);
}

void UpdateScreen::takeUpdate(const Update::PendingUpdate& update, bool manual)
{
    const bool fromStore = storeVersion_.has_value();
    storeVersion_.reset();
    storeManual_ = false;
    const Update::Release& latest = update.latest();
    if (fromStore && !manual && latest.name == checker_.skippedVersion()) {
        qCDebug(lcUpdate).noquote() << latest.name << "is in the store, but the user skipped it";
        return;
    }
    const bool busy = step_ == Downloading || step_ == Ready || step_ == Installing;
    if (busy || highlightsFeed_ == nullptr) {
        finishOffer(update, fromStore, manual, { });
        return;
    }

    const bool combinedManual = manual || (pendingOffer_ && pendingOffer_->manual);
    if (pendingOffer_ && pendingOffer_->fromStore == fromStore
        && sameReleaseVersions(pendingOffer_->update.releases, update.releases)) {
        pendingOffer_->manual = combinedManual;
        return;
    }

    cancelSlidesFetch();
    pendingOffer_ = PendingOffer { update, fromStore, combinedManual };

    QList<Update::Version> wantedVersions;
    wantedVersions.reserve(update.releases.size());
    for (const Update::Release& release : update.releases)
        wantedVersions.append(Highlights::baseVersion(release.version));

    slidesFetch_ = highlightsFeed_->fetch(
        [wantedVersions](const Update::Version& version) { return !version.dev && wantedVersions.contains(version); },
        slidesWaitMs_, this);
    connect(
        slidesFetch_, &Highlights::Request::finished, this, [this](QList<Highlights::Slide> slides, bool /*reached*/) {
            if (slidesFetch_ != nullptr) {
                slidesFetch_->deleteLater();
                slidesFetch_ = nullptr;
            }
            if (!pendingOffer_)
                return;
            const PendingOffer offer = *std::exchange(pendingOffer_, std::nullopt);
            finishOffer(offer.update, offer.fromStore, offer.manual, std::move(slides));
        });
}

void UpdateScreen::finishOffer(
    const Update::PendingUpdate& update, bool fromStore, bool manual, QList<Highlights::Slide> slides)
{
    if (checking_) {
        checking_ = false;
        emitCheckingChanged();
    }
    // A download under way or done stays: it's this offer's, or one the
    // user is already looking at.
    if (step_ == Downloading || step_ == Ready || step_ == Installing) {
        if (manual)
            emit offered(manual);
        return;
    }
    update_ = update;
    via_ = fromStore ? Store : defaultVia_;
    notes_ = Update::formatReleaseNotes(update.releases);
    rawSlides_ = std::move(slides);
    slides_ = Highlights::toVariantList(rawSlides_, Highlights::resolveSlideLanguage(translator_));
    slidesSeenEmitted_ = false;
    error_.clear();
    emitOfferChanged();
    setStep(Offer);
    emit offered(manual);
}

void UpdateScreen::cancelSlidesFetch()
{
    if (slidesFetch_ == nullptr)
        return;
    slidesFetch_->disconnect(this);
    delete slidesFetch_.data();
    slidesFetch_ = nullptr;
}

void UpdateScreen::takeCheckOutcome(const QString& heading, const QString& text, bool manual, bool failed)
{
    storeVersion_.reset();
    storeManual_ = false;
    if (!manual)
        return;
    checking_ = false;
    checkHeading_ = heading;
    checkText_ = text;
    checkFailed_ = failed;
    emitCheckingChanged();
}

void UpdateScreen::clearCheck()
{
    if (!checking_ && checkHeading_.isEmpty() && checkText_.isEmpty())
        return;
    checking_ = false;
    checkHeading_.clear();
    checkText_.clear();
    checkFailed_ = false;
    emitCheckingChanged();
}

void UpdateScreen::install()
{
    if (!update_ || (step_ != Offer && step_ != Failed))
        return;
    if (via_ == ReleasePage) {
        releasePageOpened(); // the view opens it
        return;
    }
    emit stepTaken(QStringLiteral("install"));
    if (via_ == Store) {
        setStep(Installing);
        return;
    }
    const Update::Release& latest = update_->latest();
    if (!downloadPath_) {
        fail(tr("This build can't install updates by itself"));
        return;
    }
    if (downloader_ == nullptr) {
        downloader_ = new Update::UpdateDownloader(*checker_.network(), this);
        connect(downloader_, &Update::UpdateDownloader::progress, this, &UpdateScreen::showProgress);
        connect(downloader_, &Update::UpdateDownloader::finished, this, [this](const QString& filePath) {
            downloadedFile_ = filePath;
            qCDebug(lcUpdate).noquote() << "downloaded" << version() << "to" << filePath;
            setStep(Ready);
        });
        connect(downloader_, &Update::UpdateDownloader::failed, this, &UpdateScreen::fail);
    }
    progress_ = -1;
    progressText_ = tr("Connecting…");
    emitProgressChanged();
    error_.clear();
    setStep(Downloading);
    downloader_->start(latest.assetUrl, latest.assetSize, downloadPath_(latest));
}

void UpdateScreen::releasePageOpened() { emit stepTaken(QStringLiteral("release_page")); }

void UpdateScreen::slidesSeen()
{
    // Without slides nothing was seen: they may be there after the update.
    if (!update_ || slides_.isEmpty() || slidesSeenEmitted_)
        return;
    slidesSeenEmitted_ = true;
    if (settings_ != nullptr)
        Highlights::rememberSeen(*settings_, update_->latest().version);
    emit stepTaken(QStringLiteral("slides_seen"));
}

void UpdateScreen::retranslate()
{
    emit statusChanged();
    if (!update_)
        return;
    const QVariantList nextSlides
        = Highlights::toVariantList(rawSlides_, Highlights::resolveSlideLanguage(translator_));
    if (nextSlides != slides_) {
        slides_ = nextSlides;
        emit slidesChanged();
    }
    const QString nextNotes = Update::formatReleaseNotes(update_->releases);
    if (nextNotes != notes_) {
        notes_ = nextNotes;
        emit notesChanged();
    }
    emit currentVersionTextChanged();
}

void UpdateScreen::skip()
{
    if (update_)
        checker_.skip(update_->latest().name);
    close();
    // Not pointed at any more (available).
    update_.reset();
    rawSlides_.clear();
    slides_.clear();
    notes_.clear();
    emitOfferChanged();
}

void UpdateScreen::reopen()
{
    if (update_ && step_ == None)
        setStep(Offer);
}

void UpdateScreen::close()
{
    if (pendingOffer_) {
        cancelSlidesFetch();
        pendingOffer_.reset();
        if (checking_) {
            checking_ = false;
            emitCheckingChanged();
        }
    }
    if (step_ == Installing) {
        // The installer has the file (and may still answer); if it never
        // does, this is the way out. A file it left is cleared at the next
        // start (the mobile front) or replaced by the next download.
        installingFile_.clear();
        setStep(None);
        return;
    }
    discardDownload();
    setStep(None);
}

void UpdateScreen::installStarted()
{
    if (step_ != Ready && step_ != Installing)
        return;
    qCDebug(lcUpdate).noquote() << "the installer has" << version();
    // From here on the file is the installer's: not removed on the way out.
    installingFile_ = std::exchange(downloadedFile_, QString());
    emit stepTaken(QStringLiteral("install_launched"));
    setStep(Installing);
}

void UpdateScreen::installCancelled()
{
    if (step_ != Installing)
        return;
    qCDebug(lcUpdate).noquote() << "the install of" << version() << "was turned down";
    if (via_ == Store || installingFile_.isEmpty() || !QFile::exists(installingFile_)) {
        installingFile_.clear();
        setStep(Offer);
        return;
    }
    downloadedFile_ = std::exchange(installingFile_, QString());
    setStep(Ready);
}

void UpdateScreen::installFailed(const QString& error)
{
    qCWarning(lcUpdate).noquote() << "couldn't install" << version() << ":" << error;
    if (!installingFile_.isEmpty())
        QFile::remove(std::exchange(installingFile_, QString()));
    discardDownload();
    fail(error);
}

void UpdateScreen::setStep(Step step)
{
    if (step == step_)
        return;
    step_ = step;
    emitStepChanged();
}

void UpdateScreen::emitOfferChanged()
{
    emit viaChanged();
    emit versionChanged();
    emit releasePageChanged();
    emit currentVersionTextChanged();
    emit notesChanged();
    emit slidesChanged();
    emit unavailableReasonChanged();
    emit statusChanged();
    emit availableChanged();
}

void UpdateScreen::emitStepChanged()
{
    // The step last: a replica has the file and the error by then.
    emit downloadedFileChanged();
    emit errorChanged();
    emit stepChanged();
}

void UpdateScreen::emitProgressChanged()
{
    emit progressChanged();
    emit progressTextChanged();
}

void UpdateScreen::emitCheckingChanged()
{
    // `checking` last: a replica has the outcome when it sees the check over.
    emit checkHeadingChanged();
    emit checkTextChanged();
    emit checkDetailChanged();
    emit checkFailedChanged();
    emit statusChanged();
    emit checkingChanged();
}

void UpdateScreen::showProgress(qint64 received, qint64 total, int secondsLeft)
{
    const QLocale locale;
    if (total > 0) {
        progress_ = double(received) / double(total);
        progressText_ = tr("%1 of %2").arg(locale.formattedDataSize(received), locale.formattedDataSize(total));
    } else {
        progress_ = -1;
        progressText_ = locale.formattedDataSize(received);
    }
    if (secondsLeft >= 0) {
        // The counts computed outside tr(): lupdate (Qt 6.9) loops forever
        // on qMax(a, b) among its arguments, and drops the text for
        // (a + b) / c.
        const int secondsShown = qMax(secondsLeft, 1);
        const int minutesShown = (secondsLeft + 59) / 60;
        progressText_ += QStringLiteral(" · ")
            + (secondsLeft < 60 ? tr("about %n s left", nullptr, secondsShown)
                                : tr("about %n min left", nullptr, minutesShown));
    }
    emitProgressChanged();
}

void UpdateScreen::fail(const QString& error)
{
    emit stepTaken(QStringLiteral("failed"));
    error_ = error;
    if (step_ == Failed)
        emitStepChanged(); // the new error
    setStep(Failed);
}

void UpdateScreen::discardDownload()
{
    if (downloader_ != nullptr && downloader_->isRunning())
        downloader_->cancel();
    if (!downloadedFile_.isEmpty()) {
        QFile::remove(downloadedFile_);
        downloadedFile_.clear();
    }
}

} // namespace ViewModel
