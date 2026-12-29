#pragma once

#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <QTimer>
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
class FeedFetch;
class UpdateChecker;
}

namespace ViewModel {

// "What's new" highlights and release notes for the current version: shown
// once after an update (if slides exist) and on demand from the About page.
// Plain types only, with a notify signal per property for Qt Remote Objects.
class HighlightsScreen : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool open READ open NOTIFY openChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY loadingChanged)
    Q_PROPERTY(QString version READ version NOTIFY versionChanged)
    Q_PROPERTY(QVariantList slides READ slides NOTIFY slidesChanged)
    Q_PROPERTY(QString notes READ notes NOTIFY notesChanged)
    Q_PROPERTY(QString error READ error NOTIFY errorChanged)

public:
    HighlightsScreen(
        Highlights::Feed& feed, Update::UpdateChecker& checker, Config::Settings& settings, QObject* parent = nullptr);
    ~HighlightsScreen() override;

    void setTranslator(I18n::Translator* translator);
    // Whether showAfterUpdate() is for a build between releases too.
    void setCheckDevBuildsProvider(std::function<bool()> provider);
    void setSlidesWaitMs(int ms) { slidesWaitMs_ = ms; }

    bool open() const { return open_; }
    bool loading() const { return loading_; }
    QString version() const { return version_; }
    QVariantList slides() const { return slides_; }
    QString notes() const { return notes_; }
    QString error() const { return error_; }

public slots:
    // Called once by the front at startup when its window can show it.
    void showAfterUpdate(bool newInstall);
    // Opened from the About page at any time (dev builds too).
    void show();
    // Last page reached: remembers the version as seen and emits "seen".
    void slidesSeen();
    // Closes the view; remembers the version as seen when content was shown,
    // and cancels any fetch under way.
    void close();
    void retranslate();

signals:
    void openChanged();
    void loadingChanged();
    void versionChanged();
    void slidesChanged();
    void notesChanged();
    void errorChanged();
    // "shown" or "seen".
    void stepTaken(const QString& step);

private:
    enum class Mode {
        Idle,
        AfterUpdate,
        Menu,
    };

    void startFetches(const std::function<bool(const Update::Version&)>& filter);
    void maybeFinish();
    void cancelFetches();
    void setOpen(bool open);
    void emitContentChanged();

    Highlights::Feed& feed_;
    Update::UpdateChecker& checker_;
    Config::Settings& settings_;
    QPointer<I18n::Translator> translator_;
    std::function<bool()> checkDevBuildsProvider_;
    int slidesWaitMs_ = Highlights::Feed::kWaitMs;

    Mode mode_ = Mode::Idle;
    std::optional<Update::Version> pendingVersion_;
    std::function<bool(const Update::Version&)> pendingFilter_;
    QPointer<Highlights::Request> slidesFetch_;
    QPointer<Update::FeedFetch> notesFetch_;
    QTimer notesTimer_;
    bool slidesDone_ = false;
    bool notesDone_ = false;
    QList<Highlights::Slide> pendingSlides_;
    QByteArray pendingNotesJson_;

    bool open_ = false;
    bool loading_ = false;
    QString version_;
    QList<Highlights::Slide> rawSlides_;
    QVariantList slides_;
    QList<Update::Release> releases_;
    QString notes_;
    QString error_;
    bool shownEmitted_ = false;
    bool seenEmitted_ = false;
};

} // namespace ViewModel
