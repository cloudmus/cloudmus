#include <QCheckBox>
#include <QTemporaryDir>
#include <QTest>

#include "Analytics.h"
#include "AuthStates.h"
#include "CoverArtCache.h"
#include "Downloads.h"
#include "Messages.h"
#include "PlaybackController.h"
#include "Preload.h"
#include "Registry.h"
#include "Settings.h"
#include "SettingsDialog.h"
#include "SourceManager.h"
#include "SourceSession.h"
#include "TestSupport.h"
#include "TrackStates.h"

namespace Tests {

// The Settings dialog without its Apply button: a change saves itself
// once the burst of edits has gone quiet, and closing doesn't lose what
// is still waiting to be saved.
class SettingsDialogTest : public QObject {
    Q_OBJECT

private:
    // The General page's track-change notifications checkbox: a plain
    // bool in Config::Settings, with no side effects beyond it.
    QCheckBox* notificationCheck() const
    {
        for (QCheckBox* check : dialog_->findChildren<QCheckBox*>()) {
            if (check->text() == QLatin1String("Show a notification when the track changes"))
                return check;
        }
        return nullptr;
    }

    QTemporaryDir dir_;
    Rpc::AuthStates authStates_;
    Library::TrackStates trackStates_;
    Covers::CoverArtCache coverArtCache_;
    ViewModel::Messages messages_;
    std::unique_ptr<Config::Settings> settings_;
    std::unique_ptr<App::Analytics> analytics_;
    std::unique_ptr<Rpc::SourceManager> sourceManager_;
    std::unique_ptr<Playback::PlaybackController> playback_;
    std::unique_ptr<App::SourceSession> session_;
    std::unique_ptr<ViewModel::Downloads> downloads_;
    std::unique_ptr<ViewModel::Preload> preload_;
    std::unique_ptr<Hotkeys::Registry> hotkeys_;
    std::unique_ptr<Ui::SettingsDialog> dialog_;

private slots:
    void init()
    {
        settings_ = std::make_unique<Config::Settings>(dir_.filePath(QStringLiteral("config.ini")));
        analytics_ = std::make_unique<App::Analytics>(*settings_);
        sourceManager_ = std::make_unique<Rpc::SourceManager>();
        playback_ = std::make_unique<Playback::PlaybackController>(*sourceManager_);
        session_ = std::make_unique<App::SourceSession>(
            *sourceManager_, *playback_, authStates_, trackStates_, coverArtCache_, messages_);
        downloads_ = std::make_unique<ViewModel::Downloads>(
            *sourceManager_, *session_, trackStates_, coverArtCache_, *settings_, messages_);
        preload_ = std::make_unique<ViewModel::Preload>(*playback_, *settings_);
        hotkeys_ = std::make_unique<Hotkeys::Registry>(*settings_);
        dialog_ = std::make_unique<Ui::SettingsDialog>(
            *settings_, *analytics_, *sourceManager_, authStates_, *downloads_, *preload_, *hotkeys_);
        // The first page is built only once shown (Settings::PageStack).
        dialog_->show();
        QTRY_VERIFY(notificationCheck() != nullptr);
    }

    void cleanup()
    {
        dialog_.reset();
        hotkeys_.reset();
        preload_.reset();
        downloads_.reset();
        session_.reset();
        playback_.reset();
        sourceManager_.reset();
        analytics_.reset();
        settings_.reset();
        QFile::remove(dir_.filePath(QStringLiteral("config.ini")));
    }

    void savesAChangeOnceItHasGoneQuiet()
    {
        const bool wanted = !settings_->trackNotifications();
        notificationCheck()->setChecked(wanted);
        // Not on the click itself — only once the burst has coalesced and
        // the dialog's debounced apply has run.
        QVERIFY(settings_->trackNotifications() != wanted);
        QTRY_COMPARE(settings_->trackNotifications(), wanted);
    }

    void closingSavesWhatIsStillPending()
    {
        const bool wanted = !settings_->trackNotifications();
        notificationCheck()->setChecked(wanted);
        QVERIFY(settings_->trackNotifications() != wanted);
        // Closed before the debounce could fire: what it was still
        // holding applies first, then the dialog closes.
        dialog_->reject();
        QVERIFY(!dialog_->isVisible());
        QCOMPARE(settings_->trackNotifications(), wanted);
    }
};

QObject* makeSettingsDialogTest() { return new SettingsDialogTest; }

} // namespace Tests

#include "SettingsDialogTest.moc"
