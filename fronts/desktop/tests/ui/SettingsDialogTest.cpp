#include <QCheckBox>
#include <QDialogButtonBox>
#include <QLineEdit>
#include <QListView>
#include <QPushButton>
#include <QTemporaryDir>
#include <QScopeGuard>
#include <QTest>

#include "Analytics.h"
#include "AuthStates.h"
#include "Caching.h"
#include "Core.h"
#include "CoverArtCache.h"
#include "Downloads.h"
#include "FakeBackend.h"
#include "Fonts.h"
#include "Languages.h"
#include "Messages.h"
#include "PlaybackController.h"
#include "Preload.h"
#include "Registry.h"
#include "Settings.h"
#include "SettingsDialog.h"
#include "SourceManager.h"
#include "SourceSession.h"
#include "Spacing.h"
#include "TestSupport.h"
#include "TrackStates.h"
#include "Translator.h"
#include "Typography.h"

namespace Tests {

// The Settings dialog in both ApplyModes: without buttons a change saves
// itself once the burst of edits has gone quiet and closing doesn't lose
// what is still waiting; with them nothing is saved until Apply or Ok.
class SettingsDialogTest : public QObject {
    Q_OBJECT

private:
    // The Interface page's track-change notifications checkbox: a plain
    // bool in Config::Settings, with no side effects beyond it.
    QCheckBox* notificationCheck() const
    {
        for (QCheckBox* check : dialog_->findChildren<QCheckBox*>()) {
            if (check->text() == QLatin1String("Show a notification when the track changes"))
                return check;
        }
        return nullptr;
    }

    // The dialog under test, shown with its first page built.
    void open(Ui::SettingsDialog::ApplyMode mode)
    {
        dialog_ = std::make_unique<Ui::SettingsDialog>(*settings_, *analytics_, *sourceManager_,
            *downloads_, *preload_, *caching_, *hotkeys_, core_->remoteControl(), nullptr, QString(), mode);
        // The first page is built only once shown (Settings::PageStack).
        dialog_->show();
        QTRY_VERIFY(notificationCheck() != nullptr);
    }

    // The dialog opened at the page `id`, shown.
    void openAt(const QString& id)
    {
        dialog_ = std::make_unique<Ui::SettingsDialog>(*settings_, *analytics_, *sourceManager_, *downloads_,
            *preload_, *caching_, *hotkeys_, core_->remoteControl(), nullptr, id,
            Ui::SettingsDialog::ApplyMode::Instant);
        dialog_->show();
    }

    // The first visible button saying `text`.
    QPushButton* buttonTexted(const QString& text) const
    {
        for (QPushButton* found : dialog_->findChildren<QPushButton*>()) {
            if (found->text() == text && found->isVisible())
                return found;
        }
        return nullptr;
    }

    QListView* sidebar() const { return dialog_->findChild<QListView*>(QStringLiteral("settingsSidebar")); }

    // The sidebar row showing `title`; -1 if none does.
    int sidebarRow(const QString& title) const
    {
        for (int row = 0; row < sidebar()->model()->rowCount(); ++row) {
            if (sidebar()->model()->index(row, 0).data().toString() == title)
                return row;
        }
        return -1;
    }

    QPushButton* button(QDialogButtonBox::StandardButton which) const
    {
        return dialog_->findChild<QDialogButtonBox*>()->button(which);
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
    std::unique_ptr<ViewModel::Caching> caching_;
    std::unique_ptr<Hotkeys::Registry> hotkeys_;
    // Only for its RemoteControl, which the dialog's page shows.
    std::unique_ptr<App::Core> core_;
    std::unique_ptr<Ui::SettingsDialog> dialog_;

private slots:
    // A source to have a "Sources" section in the sidebar.
    void initTestCase() { installFakeBackendManifest(); }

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
        caching_ = std::make_unique<ViewModel::Caching>(*playback_, coverArtCache_, *settings_);
        hotkeys_ = std::make_unique<Hotkeys::Registry>(*settings_);
        core_ = std::make_unique<App::Core>();
    }

    void cleanup()
    {
        dialog_.reset();
        core_.reset();
        hotkeys_.reset();
        caching_.reset();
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
        open(Ui::SettingsDialog::ApplyMode::Instant);
        QVERIFY(dialog_->findChild<QDialogButtonBox*>() == nullptr);
        const bool wanted = !settings_->trackNotifications();
        notificationCheck()->setChecked(wanted);
        // Not on the click itself — only once the burst has coalesced and
        // the dialog's debounced apply has run.
        QVERIFY(settings_->trackNotifications() != wanted);
        QTRY_COMPARE(settings_->trackNotifications(), wanted);
    }

    void holidayMoodIsOfferedOnlyInSeason()
    {
        const auto cleanup = qScopeGuard([]() { qputenv("CLOUDMUS_HOLIDAY", "0"); });
        for (const bool season : { false, true }) {
            qputenv("CLOUDMUS_HOLIDAY", season ? "1" : "0");
            openAt(QStringLiteral("interface"));
            // Built once shown.
            QTRY_VERIFY(dialog_->findChild<QCheckBox*>(QStringLiteral("holidayMood")) != nullptr);
            auto* check = dialog_->findChild<QCheckBox*>(QStringLiteral("holidayMood"));
            QCOMPARE(check->isVisible(), season);
            QVERIFY(check->isChecked());
        }
    }

    void closingSavesWhatIsStillPending()
    {
        open(Ui::SettingsDialog::ApplyMode::Instant);
        const bool wanted = !settings_->trackNotifications();
        notificationCheck()->setChecked(wanted);
        QVERIFY(settings_->trackNotifications() != wanted);
        // Closed before the debounce could fire: what it was still
        // holding applies first, then the dialog closes.
        dialog_->reject();
        QVERIFY(!dialog_->isVisible());
        QCOMPARE(settings_->trackNotifications(), wanted);
    }

    void applyButtonSavesWhatChanged()
    {
        open(Ui::SettingsDialog::ApplyMode::Buttons);
        QVERIFY(!button(QDialogButtonBox::Apply)->isEnabled());
        const bool wanted = !settings_->trackNotifications();
        notificationCheck()->setChecked(wanted);
        QVERIFY(button(QDialogButtonBox::Apply)->isEnabled());
        // Longer than the Instant mode's debounce: nothing saves itself.
        QTest::qWait(700);
        QVERIFY(settings_->trackNotifications() != wanted);
        button(QDialogButtonBox::Apply)->click();
        QCOMPARE(settings_->trackNotifications(), wanted);
        QVERIFY(!button(QDialogButtonBox::Apply)->isEnabled());
        QVERIFY(dialog_->isVisible());
    }

    void okSavesAndCloses()
    {
        open(Ui::SettingsDialog::ApplyMode::Buttons);
        const bool wanted = !settings_->trackNotifications();
        notificationCheck()->setChecked(wanted);
        button(QDialogButtonBox::Ok)->click();
        QCOMPARE(settings_->trackNotifications(), wanted);
        QVERIFY(!dialog_->isVisible());
        QCOMPARE(dialog_->result(), int(QDialog::Accepted));
    }

    void cancelDropsWhatWasNotApplied()
    {
        open(Ui::SettingsDialog::ApplyMode::Buttons);
        const bool before = settings_->trackNotifications();
        notificationCheck()->setChecked(!before);
        button(QDialogButtonBox::Cancel)->click();
        QVERIFY(!dialog_->isVisible());
        QCOMPARE(settings_->trackNotifications(), before);
    }

    void opensAtTheBatteryPage()
    {
        openAt(QStringLiteral("battery"));
        QTRY_COMPARE(sidebar()->currentIndex().data().toString(), QStringLiteral("Battery saver"));
    }

    void opensAtThePrivacyPage()
    {
        openAt(QStringLiteral("privacy"));
        QTRY_COMPARE(sidebar()->currentIndex().data().toString(), QStringLiteral("Privacy"));
    }

    void opensAtTheRemotePage()
    {
        openAt(QStringLiteral("remote"));
        QTRY_COMPARE(sidebar()->currentIndex().data().toString(), QStringLiteral("Remote and speakers"));
    }

    // In every language: the sidebar widens for a long one, up to a point.
    void theRemotePagesTitleFitsTheSidebar_data()
    {
        QTest::addColumn<QString>("code");
        for (const I18n::Language& language : I18n::supportedLanguages())
            QTest::newRow(qPrintable(language.code)) << language.code;
    }
    void theRemotePagesTitleFitsTheSidebar()
    {
        QFETCH(QString, code);
        // In the app's own font: the system's may be wider.
        Theme::registerApplicationFonts();
        I18n::Catalog catalog;
        if (code != QLatin1String("en"))
            QVERIFY(catalog.load(QStringLiteral("cloudmus_%1.qm").arg(code), QStringLiteral(":/i18n")));
        qApp->installTranslator(&catalog);
        const auto remove = qScopeGuard([&]() { qApp->removeTranslator(&catalog); });
        openAt(QStringLiteral("remote"));
        QTRY_VERIFY(sidebar()->currentIndex().isValid());
        const QString title = sidebar()->currentIndex().data().toString();
        QCOMPARE(title != QStringLiteral("Remote and speakers"), code != QLatin1String("en"));
        QFont font = Theme::font(Theme::TextStyle::Body);
        font.setWeight(QFont::DemiBold);
        // The icon and the gaps around it: NavItemDelegate.
        const int room = sidebar()->visualRect(sidebar()->currentIndex()).width() - 16 - 3 * Theme::Spacing::space2;
        QVERIFY2(QFontMetrics(font).horizontalAdvance(title) <= room, qPrintable(title));
        if (const QString dir = qEnvironmentVariable("CLOUDMUS_REMOTE_SHOTS"); !dir.isEmpty())
            dialog_->grab().save(dir + QStringLiteral("/settings-") + code + QStringLiteral(".png"));
    }

    // A proxy just added has no host yet: it waits for one, and doesn't
    // hold back what else changes meanwhile.
    void anUnfinishedProxyWaitsForItsHost()
    {
        settings_->setProxies({ { QStringLiteral("old"), QStringLiteral("Old"), Config::ProxyConfig::Type::Http,
            QStringLiteral("10.0.0.1"), 8080, QString(), QString() } });
        openAt(QStringLiteral("network"));
        QTRY_VERIFY(buttonTexted(QStringLiteral("Add proxy")) != nullptr);
        buttonTexted(QStringLiteral("Add proxy"))->click();
        buttonTexted(QStringLiteral("Remove"))->click(); // the saved one's
        QTRY_VERIFY(settings_->proxies().isEmpty());

        QLineEdit* host = nullptr;
        for (QLineEdit* edit : dialog_->findChildren<QLineEdit*>()) {
            if (edit->placeholderText() == QLatin1String("e.g. 192.168.1.10") && edit->isVisible())
                host = edit;
        }
        QVERIFY(host != nullptr);
        host->setText(QStringLiteral("10.0.0.2"));
        QTRY_COMPARE(settings_->proxies().size(), 1);
        QCOMPARE(settings_->proxies().first().host, QStringLiteral("10.0.0.2"));
    }

    // Its proxies are applied first, so a source that picks one finds it.
    void theNetworkPageComesBeforeTheSources()
    {
        open(Ui::SettingsDialog::ApplyMode::Instant);
        const int network = sidebarRow(QStringLiteral("Network"));
        QVERIFY(network >= 0);
        // A section heading is a row of its own, in capitals.
        const int sources = sidebarRow(QStringLiteral("SOURCES"));
        QVERIFY(sources >= 0);
        QVERIFY(network < sources);
    }

#ifdef Q_OS_LINUX
    void linuxModeFollowsTheDesktop()
    {
        const bool had = qEnvironmentVariableIsSet("XDG_CURRENT_DESKTOP");
        const QByteArray old = qgetenv("XDG_CURRENT_DESKTOP");
        qputenv("XDG_CURRENT_DESKTOP", "ubuntu:GNOME");
        const auto gnome = Ui::SettingsDialog::platformApplyMode();
        qputenv("XDG_CURRENT_DESKTOP", "KDE");
        const auto kde = Ui::SettingsDialog::platformApplyMode();
        if (had)
            qputenv("XDG_CURRENT_DESKTOP", old);
        else
            qunsetenv("XDG_CURRENT_DESKTOP");
        QVERIFY(gnome == Ui::SettingsDialog::ApplyMode::Instant);
        QVERIFY(kde == Ui::SettingsDialog::ApplyMode::Buttons);
    }
#endif
};

QObject* makeSettingsDialogTest() { return new SettingsDialogTest; }

} // namespace Tests

#include "SettingsDialogTest.moc"
