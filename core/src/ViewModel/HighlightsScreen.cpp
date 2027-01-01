#include "HighlightsScreen.h"

#include <QLoggingCategory>

#include <utility>

#include "Rules.h"
#include "Settings.h"
#include "Translator.h"
#include "UpdateChecker.h"

namespace ViewModel {

namespace {
Q_LOGGING_CATEGORY(lcHighlightsScreen, "cloudmus.highlights.screen")
}

HighlightsScreen::HighlightsScreen(
    Highlights::Feed& feed, Update::UpdateChecker& checker, Config::Settings& settings, QObject* parent)
    : QObject(parent)
    , feed_(feed)
    , checker_(checker)
    , settings_(settings)
{
    notesTimer_.setSingleShot(true);
    connect(&notesTimer_, &QTimer::timeout, this, [this]() {
        if (notesFetch_ != nullptr) {
            notesFetch_->disconnect(this);
            delete notesFetch_.data();
            notesFetch_ = nullptr;
        }
        if (mode_ == Mode::Idle || notesDone_)
            return;
        notesDone_ = true;
        maybeFinish();
    });
}

HighlightsScreen::~HighlightsScreen() { cancelFetches(); }

void HighlightsScreen::setTranslator(I18n::Translator* translator)
{
    if (translator_ == translator)
        return;
    if (translator_ != nullptr)
        disconnect(translator_, &I18n::Translator::languageChanged, this, &HighlightsScreen::retranslate);
    translator_ = translator;
    if (translator_ != nullptr)
        connect(translator_, &I18n::Translator::languageChanged, this, &HighlightsScreen::retranslate);
}

void HighlightsScreen::setCheckDevBuildsProvider(std::function<bool()> provider)
{
    checkDevBuildsProvider_ = std::move(provider);
}

void HighlightsScreen::showAfterUpdate(bool newInstall)
{
    const std::optional<Update::Version> current = Update::parseVersion(checker_.currentVersion());
    const std::optional<Update::Version> seen = Update::parseVersion(settings_.highlightsSeenVersion());
    const bool checkDevBuilds = checkDevBuildsProvider_ && checkDevBuildsProvider_();
    switch (Highlights::startupAction(current, seen, newInstall, checkDevBuilds)) {
        case Highlights::StartupAction::Ignore:
            return;
        case Highlights::StartupAction::RememberOnly:
            Highlights::rememberSeen(settings_, *current);
            return;
        case Highlights::StartupAction::Fetch:
            break;
    }
    if (open_ || mode_ != Mode::Idle)
        return;

    seenEmitted_ = false;
    shownEmitted_ = false;
    mode_ = Mode::AfterUpdate;
    pendingVersion_ = Highlights::baseVersion(*current);
    pendingFilter_ = Highlights::afterUpdateFilter(*current, seen);
    startFetches(pendingFilter_);
}

void HighlightsScreen::show()
{
    cancelFetches();
    seenEmitted_ = false;
    shownEmitted_ = false;

    const std::optional<Update::Version> current = Update::parseVersion(checker_.currentVersion());
    mode_ = current ? Mode::Menu : Mode::Idle;
    pendingVersion_ = current ? std::optional(Highlights::baseVersion(*current)) : std::nullopt;
    version_ = pendingVersion_ ? pendingVersion_->toString() : QString();
    rawSlides_.clear();
    slides_.clear();
    releases_.clear();
    notes_.clear();
    error_ = current ? QString() : tr("Unknown version of this build: %1").arg(checker_.currentVersion());
    loading_ = current.has_value();
    emitContentChanged();
    setOpen(true);
    if (!current)
        return;

    pendingFilter_ = Highlights::minorSeriesFilter(*current);
    startFetches(pendingFilter_);
}

void HighlightsScreen::startFetches(const std::function<bool(const Update::Version&)>& filter)
{
    slidesDone_ = false;
    notesDone_ = false;
    pendingSlides_.clear();
    pendingNotesJson_.clear();

    slidesFetch_ = feed_.fetch(filter, slidesWaitMs_, this);
    connect(slidesFetch_, &Highlights::Request::finished, this, [this](QList<Highlights::Slide> slides, bool complete) {
        if (slidesFetch_ != nullptr) {
            slidesFetch_->deleteLater();
            slidesFetch_ = nullptr;
        }
        if (mode_ == Mode::Idle)
            return;
        slidesDone_ = true;
        pendingSlides_ = std::move(slides);
        if (mode_ == Mode::AfterUpdate && pendingSlides_.isEmpty()) {
            const bool shouldRemember = complete && pendingVersion_.has_value();
            const std::optional<Update::Version> version = pendingVersion_;
            cancelFetches();
            mode_ = Mode::Idle;
            if (shouldRemember)
                Highlights::rememberSeen(settings_, *version);
            return;
        }
        maybeFinish();
    });

    if (checker_.feedUrl().isEmpty()) {
        notesDone_ = true;
        return;
    }

    notesFetch_ = checker_.fetchFeed(this);
    notesTimer_.start(slidesWaitMs_);
    connect(notesFetch_, &Update::FeedFetch::finished, this, [this](const QByteArray& feed) {
        notesTimer_.stop();
        if (notesFetch_ != nullptr) {
            notesFetch_->deleteLater();
            notesFetch_ = nullptr;
        }
        if (mode_ == Mode::Idle)
            return;
        notesDone_ = true;
        pendingNotesJson_ = feed;
        maybeFinish();
    });
    connect(notesFetch_, &Update::FeedFetch::failed, this, [this](const QString& error) {
        notesTimer_.stop();
        if (notesFetch_ != nullptr) {
            notesFetch_->deleteLater();
            notesFetch_ = nullptr;
        }
        qCDebug(lcHighlightsScreen).noquote() << "release notes fetch failed:" << error;
        if (mode_ == Mode::Idle)
            return;
        notesDone_ = true;
        maybeFinish();
    });
}

void HighlightsScreen::maybeFinish()
{
    if (!slidesDone_ || !notesDone_ || mode_ == Mode::Idle)
        return;

    mode_ = Mode::Idle;

    QList<Update::Release> filteredReleases;
    if (!pendingNotesJson_.isEmpty()) {
        if (const std::optional<QList<Update::Release>> parsed
            = Update::parseReleases(pendingNotesJson_, Update::platformAssetSuffix())) {
            for (const Update::Release& release : *parsed) {
                if (pendingFilter_ && pendingFilter_(release.version))
                    filteredReleases.append(release);
            }
        }
    }
    pendingNotesJson_.clear();

    rawSlides_ = std::move(pendingSlides_);
    slides_ = Highlights::toVariantList(rawSlides_, Highlights::resolveSlideLanguage(translator_));
    releases_ = std::move(filteredReleases);
    notes_ = Update::formatReleaseNotes(releases_);

    version_ = pendingVersion_ ? pendingVersion_->toString() : QString();
    // After an update it comes here with slides only.
    error_ = slides_.isEmpty() && notes_.isEmpty() ? tr("Couldn't load what's new.") : QString();
    loading_ = false;
    emitContentChanged();
    setOpen(true);
    if (error_.isEmpty() && !shownEmitted_) {
        shownEmitted_ = true;
        emit stepTaken(QStringLiteral("shown"));
    }
}

void HighlightsScreen::slidesSeen()
{
    if (!open_ || loading_ || !error_.isEmpty())
        return;
    if (pendingVersion_)
        Highlights::rememberSeen(settings_, *pendingVersion_);
    if (!seenEmitted_) {
        seenEmitted_ = true;
        emit stepTaken(QStringLiteral("seen"));
    }
}

void HighlightsScreen::close()
{
    const bool hadContent = open_ && !loading_ && error_.isEmpty() && (!rawSlides_.isEmpty() || !notes_.isEmpty());
    cancelFetches();
    mode_ = Mode::Idle;
    if (hadContent && pendingVersion_)
        Highlights::rememberSeen(settings_, *pendingVersion_);
    if (loading_) {
        loading_ = false;
        emit loadingChanged();
    }
    setOpen(false);
}

void HighlightsScreen::setOpen(bool open)
{
    if (open_ == open)
        return;
    open_ = open;
    emit openChanged();
}

void HighlightsScreen::emitContentChanged()
{
    emit versionChanged();
    emit slidesChanged();
    emit notesChanged();
    emit errorChanged();
    emit loadingChanged();
}

void HighlightsScreen::retranslate()
{
    const QVariantList nextSlides
        = Highlights::toVariantList(rawSlides_, Highlights::resolveSlideLanguage(translator_));
    if (nextSlides != slides_) {
        slides_ = nextSlides;
        emit slidesChanged();
    }
    const QString nextNotes = Update::formatReleaseNotes(releases_);
    if (nextNotes != notes_) {
        notes_ = nextNotes;
        emit notesChanged();
    }
}

void HighlightsScreen::cancelFetches()
{
    notesTimer_.stop();
    if (slidesFetch_ != nullptr) {
        slidesFetch_->disconnect(this);
        delete slidesFetch_.data();
        slidesFetch_ = nullptr;
    }
    if (notesFetch_ != nullptr) {
        notesFetch_->disconnect(this);
        delete notesFetch_.data();
        notesFetch_ = nullptr;
    }
}

} // namespace ViewModel
