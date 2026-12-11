#include <QDir>
#include <QFile>
#include <QProgressBar>
#include <QSpinBox>
#include <QStandardPaths>
#include <QTemporaryDir>
#include <QTest>

#include <memory>

#include "Caching.h"
#include "CoverArtCache.h"
#include "DiskSpace.h"
#include "PlaybackController.h"
#include "Settings.h"
#include "Settings/CachingPage.h"
#include "SourceManager.h"
#include "TestSupport.h"
#include "TrackCache.h"

namespace Tests {

// The Caching settings page: what ViewModel::Caching has, shown and saved.
class CachingUiTest : public QObject {
    Q_OBJECT

private slots:
    void init()
    {
        settings_ = std::make_unique<Config::Settings>(dir_.filePath(QStringLiteral("config.ini")));
        sourceManager_ = std::make_unique<Rpc::SourceManager>();
        playback_ = std::make_unique<Playback::PlaybackController>(*sourceManager_);
        covers_ = std::make_unique<Covers::CoverArtCache>();
        caching_ = std::make_unique<ViewModel::Caching>(*playback_, *covers_, *settings_);
        host_ = std::make_unique<QWidget>();
        host_->resize(600, 100);
        host_->show();
    }

    void cleanup()
    {
        // Global, and the page's apply sets it.
        Playback::DiskSpace::setReserveBytes(qint64(Playback::DiskSpace::kDefaultReserveMb) * 1024 * 1024);
        host_.reset();
        QDir(coversFilesDir()).removeRecursively();
        caching_.reset();
        covers_.reset();
        playback_.reset();
        sourceManager_.reset();
        settings_.reset();
        QFile::remove(dir_.filePath(QStringLiteral("config.ini")));
    }

    void theSettingsPageShowsAndSavesWhatTheViewModelHas()
    {
        Ui::Settings::CachingPage page(*caching_);
        QVERIFY(!page.isDirty()); // not built yet: nothing to be dirty about
        page.createWidget(host_.get());
        const QList<QSpinBox*> spins = host_->findChildren<QSpinBox*>();
        QCOMPARE(spins.size(), 4);
        QCOMPARE(spins.at(0)->value(), 1024); // the tracks' disk space
        QCOMPARE(spins.at(1)->value(), 200); // the covers' disk space
        QCOMPARE(spins.at(2)->value(), 64); // the covers' memory
        QCOMPARE(spins.at(3)->value(), caching_->reserveMb());
        QCOMPARE(spins.at(2)->minimum(), ViewModel::Caching::kMinCoversMemoryMb);
        QCOMPARE(spins.at(0)->maximum(), 1024 * 1024);
        QVERIFY(!page.isDirty());

        spins.at(0)->setValue(256);
        spins.at(1)->setValue(300);
        spins.at(2)->setValue(128);
        spins.at(3)->setValue(512);
        QVERIFY(page.isDirty());
        QCOMPARE(caching_->tracksMaxMb(), 1024); // not before Apply
        QVERIFY(await(page.apply()));
        QVERIFY(!page.isDirty());
        QCOMPARE(caching_->tracksMaxMb(), 256);
        QCOMPARE(playback_->trackCache().maxBytes(), qint64(256) * 1024 * 1024);
        QCOMPARE(settings_->preloadCacheMaxMb(), 256);
        QCOMPARE(caching_->reserveMb(), 512);
        QCOMPARE(settings_->diskReserveMb(), 512);
        QCOMPARE(caching_->coversDiskMaxMb(), 300);
        QCOMPARE(settings_->coversDiskMaxMb(), 300);
        QCOMPARE(caching_->coversMemoryMb(), 128);
        QCOMPARE(covers_->memoryLimit(), qint64(128) * 1024 * 1024);
        QCOMPARE(settings_->coversMemoryMb(), 128);
        // The bars follow the applied limits: nothing cached, nothing filled.
        const QList<QProgressBar*> bars = host_->findChildren<QProgressBar*>();
        QCOMPARE(bars.size(), 2); // tracks, covers
        for (const QProgressBar* bar : bars) {
            QCOMPARE(bar->value(), 0);
            QVERIFY(!bar->property("nearlyFull").toBool());
        }
    }

    // What the covers take is walked on demand: the bar shows it once asked.
    void theCoversBarFillsAfterARefresh()
    {
        Ui::Settings::CachingPage page(*caching_);
        page.createWidget(host_.get());
        const QList<QProgressBar*> bars = host_->findChildren<QProgressBar*>();
        QCOMPARE(bars.size(), 2);
        QProgressBar* coversBar = bars.at(1);
        QCOMPARE(coversBar->value(), 0);

        // A sparse file of nearly the whole 200 MB set aside.
        QDir().mkpath(coversFilesDir());
        QFile file(coversFilesDir() + QStringLiteral("/a.jpg"));
        QVERIFY(file.open(QIODevice::WriteOnly));
        QVERIFY(file.resize(qint64(190) * 1024 * 1024));
        file.close();
        QCOMPARE(coversBar->value(), 0); // not on its own
        caching_->refreshUsage();
        QCOMPARE(coversBar->value(), qRound(caching_->coversDiskUsedFraction() * coversBar->maximum()));
        QVERIFY(coversBar->value() > 900);
        QVERIFY(coversBar->property("nearlyFull").toBool());
        QCOMPARE(bars.at(0)->value(), 0); // the tracks' own is not touched
    }

private:
    // Where CoverArtCache keeps the files localFile() writes.
    static QString coversFilesDir()
    {
        return QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
            + QStringLiteral("/cloudmus/cover-files");
    }

    QTemporaryDir dir_;
    std::unique_ptr<Config::Settings> settings_;
    std::unique_ptr<Rpc::SourceManager> sourceManager_;
    std::unique_ptr<Playback::PlaybackController> playback_;
    std::unique_ptr<Covers::CoverArtCache> covers_;
    std::unique_ptr<ViewModel::Caching> caching_;
    std::unique_ptr<QWidget> host_;
};

QObject* makeCachingUiTest() { return new CachingUiTest; }

} // namespace Tests

#include "CachingUiTest.moc"
