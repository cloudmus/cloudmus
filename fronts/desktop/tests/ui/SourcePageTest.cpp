#include <QSpinBox>
#include <QTemporaryDir>
#include <QTest>

#include "AuthStates.h"
#include "BackendManifest.h"
#include "Settings.h"
#include "Settings/RestartRequests.h"
#include "Settings/SourcePage.h"
#include "SourceSettings.h"
#include "SourceManager.h"
#include "TestSupport.h"
#include "ToastNotifier.h"

namespace Tests {

// A source's page in Settings, for a source that isn't running.
class SourcePageTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        settings_ = std::make_unique<Config::Settings>(dir_.filePath(QStringLiteral("config.ini")));
        sourceManager_ = std::make_unique<Rpc::SourceManager>();
        sourceSettings_ = std::make_unique<ViewModel::SourceSettings>(*sourceManager_, *settings_);
        widget_ = std::make_unique<QWidget>();
        toasts_ = std::make_unique<Ui::ToastNotifier>(widget_.get());
        Rpc::BackendManifest manifest;
        manifest.id = QStringLiteral("fake");
        manifest.name = QStringLiteral("Fake");
        page_ = std::make_unique<Ui::Settings::SourcePage>(
            *settings_, *sourceManager_, *sourceSettings_, authStates_, *toasts_, restarts_, manifest);
        // Says dirtyChanged() while still building itself, and is asked
        // isDirty() right then — as the Settings dialog does.
        connect(page_.get(), &Ui::Settings::Page::dirtyChanged, this, [this]() { page_->isDirty(); });
        page_->createWidget(widget_.get());
    }

    void cleanup()
    {
        page_.reset();
        toasts_.reset();
        widget_.reset();
        sourceManager_.reset();
        settings_.reset();
        QFile::remove(dir_.filePath(QStringLiteral("config.ini")));
    }

    void startsAsSaved() { QVERIFY(!page_->isDirty()); }

    void theRadioRepeatGapIsSavedOnApply()
    {
        auto* spin = spinBoxes().value(0);
        QVERIFY(spin != nullptr);
        QCOMPARE(spin->value(), Config::Settings::kDefaultRadioRepeatGap);
        QCOMPARE(spin->maximum(), Config::Settings::kMaxRadioRepeatGap);

        spin->setValue(250);
        QVERIFY(page_->isDirty());
        QVERIFY(await(page_->apply()));
        QCOMPARE(settings_->sourceRadioRepeatGap(QStringLiteral("fake")), 250);
        QVERIFY(!page_->isDirty());
    }

    void theRadioRepeatDaysAreSavedOnApply()
    {
        auto* spin = spinBoxes().value(1);
        QVERIFY(spin != nullptr);
        QCOMPARE(spin->value(), 0); // off
        QCOMPARE(spin->maximum(), Config::Settings::kMaxRadioRepeatDays);

        spin->setValue(3);
        QVERIFY(page_->isDirty());
        QVERIFY(await(page_->apply()));
        QCOMPARE(settings_->sourceRadioRepeatDays(QStringLiteral("fake")), 3);
        QVERIFY(!page_->isDirty());
    }

    void theDownloadConnectionsAreSavedOnApply()
    {
        auto* spin = spinBoxes().value(2);
        QVERIFY(spin != nullptr);
        QCOMPARE(spin->value(), 0); // as the source suggests
        QCOMPARE(spin->maximum(), Config::Settings::kMaxDownloadConnections);

        spin->setValue(3);
        QVERIFY(page_->isDirty());
        QVERIFY(await(page_->apply()));
        QCOMPARE(settings_->sourceDownloadConnections(QStringLiteral("fake")), 3);
        QVERIFY(!page_->isDirty());

        spin->setValue(0);
        QVERIFY(await(page_->apply()));
        QCOMPARE(settings_->sourceDownloadConnections(QStringLiteral("fake")), 0);
    }

    void theStartTimeoutIsSavedOnApply()
    {
        auto* spin = spinBoxes().value(3);
        QVERIFY(spin != nullptr);
        QCOMPARE(spin->value(), Config::Settings::kDefaultStartTimeout);
        QCOMPARE(spin->minimum(), Config::Settings::kMinStartTimeout);
        QCOMPARE(spin->maximum(), Config::Settings::kMaxStartTimeout);

        spin->setValue(45);
        QVERIFY(page_->isDirty());
        QVERIFY(await(page_->apply()));
        QCOMPARE(settings_->sourceStartTimeout(QStringLiteral("fake")), 45);
        QVERIFY(!page_->isDirty());

        spin->setValue(Config::Settings::kDefaultStartTimeout);
        QVERIFY(await(page_->apply()));
        QCOMPARE(settings_->sourceStartTimeout(QStringLiteral("fake")), Config::Settings::kDefaultStartTimeout);
    }

private:
    // In the page's order: radio repeat gap, radio days, download
    // connections, start timeout.
    QList<QSpinBox*> spinBoxes() const { return widget_->findChildren<QSpinBox*>(); }

    QTemporaryDir dir_;
    Rpc::AuthStates authStates_;
    Ui::Settings::RestartRequests restarts_;
    std::unique_ptr<Config::Settings> settings_;
    std::unique_ptr<Rpc::SourceManager> sourceManager_;
    std::unique_ptr<ViewModel::SourceSettings> sourceSettings_;
    std::unique_ptr<QWidget> widget_;
    std::unique_ptr<Ui::ToastNotifier> toasts_;
    std::unique_ptr<Ui::Settings::SourcePage> page_;
};

QObject* makeSourcePageTest() { return new SourcePageTest; }

} // namespace Tests

#include "SourcePageTest.moc"
