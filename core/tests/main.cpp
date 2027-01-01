#include <QCoreApplication>
#include <QStandardPaths>
#include <QTest>

#include <cstring>
#include <memory>

#include "FakeBackend.h"

namespace Tests {
QObject* makeActivePlaylistTest();
QObject* makeAlbumAboutTest();
QObject* makeAnalyticsTest();
QObject* makeAudioFileProbeTest();
QObject* makeAudioPulseTest();
QObject* makeCachingTest();
QObject* makeCalibrationSignalTest();
QObject* makeCalibrationTuningTest();
QObject* makeConnectivityTest();
QObject* makeCoverArtCacheTest();
QObject* makeDeliveryLoadTest();
QObject* makeDownloadsTest();
QObject* makeHiddenCodeTest();
QObject* makeHighlightsFeedTest();
QObject* makeHighlightsScreenTest();
QObject* makeI18nTest();
QObject* makeImageCaptionTest();
QObject* makeIntroSlidesTest();
QObject* makeLottieAnimationTest();
QObject* makeNowPlayingTest();
QObject* makeOutboxTest();
QObject* makeParallelDownloadTest();
QObject* makePathsTest();
QObject* makePcmDecoderTest();
QObject* makePlaybackPreloadTest();
QObject* makePlaylistEditingTest();
QObject* makePowerSaverTest();
QObject* makeLoaderStyleTest();
QObject* makeSwipeOutTest();
QObject* makeHolidayTest();
QObject* makePowerTimingTest();
QObject* makePreloaderTest();
QObject* makePreloadTest();
QObject* makeProxyTunnelTest();
QObject* makeQrPictureTest();
QObject* makeQueueEditingTest();
QObject* makeRemotingTest();
QObject* makeRpcClientTest();
QObject* makeSavedItemsTest();
QObject* makeSearchTest();
QObject* makeSequenceTest();
QObject* makeSoundTimelineTest();
QObject* makeSourceSessionTest();
QObject* makeSourceSettingsTest();
QObject* makeSourcesTest();
QObject* makeStreamRelayTest();
QObject* makeTimingTest();
QObject* makeTrackCacheTest();
QObject* makeTrackFileTest();
QObject* makeTrackListUpdateTest();
QObject* makeTrackStatesTest();
QObject* makeUpdateScreenTest();
QObject* makeWebRemoteAccessTest();
QObject* makeWebRemoteApiTest();
QObject* makeWebRemoteServerTest();
}

int main(int argc, char** argv)
{
    // The same binary doubles as the backend the tests start — see
    // FakeBackend.h.
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], Tests::kFakeBackendArgument) == 0)
            return Tests::runFakeBackend(argc - i - 1, argv + i + 1);
    }

    QCoreApplication app(argc, argv);
    // Anything a test saves goes to throwaway locations, not the user's.
    QStandardPaths::setTestModeEnabled(true);
    int failures = 0;
    for (auto make : { Tests::makeActivePlaylistTest, Tests::makeAlbumAboutTest,
             Tests::makeAnalyticsTest,
             Tests::makeAudioFileProbeTest,
             Tests::makeAudioPulseTest,
             Tests::makeCachingTest,
             Tests::makeCalibrationSignalTest,
             Tests::makeCalibrationTuningTest,
             Tests::makeConnectivityTest,
             Tests::makeCoverArtCacheTest,
             Tests::makeDeliveryLoadTest,
             Tests::makeDownloadsTest,
             Tests::makeHiddenCodeTest,
             Tests::makeHighlightsFeedTest,
             Tests::makeHighlightsScreenTest,
             Tests::makeI18nTest,
             Tests::makeImageCaptionTest,
             Tests::makeIntroSlidesTest,
             Tests::makeLottieAnimationTest,
             Tests::makeNowPlayingTest,
             Tests::makeOutboxTest,
             Tests::makeParallelDownloadTest,
             Tests::makePathsTest,
             Tests::makePcmDecoderTest,
             Tests::makePlaybackPreloadTest,
             Tests::makePlaylistEditingTest,
             Tests::makePowerSaverTest,
             Tests::makeLoaderStyleTest,
             Tests::makeSwipeOutTest,
             Tests::makeHolidayTest,
             Tests::makePowerTimingTest,
             Tests::makePreloaderTest,
             Tests::makePreloadTest,
             Tests::makeProxyTunnelTest,
             Tests::makeQrPictureTest,
             Tests::makeQueueEditingTest,
             Tests::makeRemotingTest,
             Tests::makeRpcClientTest,
             Tests::makeSavedItemsTest,
             Tests::makeSearchTest,
             Tests::makeSequenceTest,
             Tests::makeSoundTimelineTest,
             Tests::makeSourceSessionTest,
             Tests::makeSourceSettingsTest,
             Tests::makeSourcesTest,
             Tests::makeStreamRelayTest,
             Tests::makeTimingTest,
             Tests::makeTrackCacheTest,
             Tests::makeTrackFileTest,
             Tests::makeTrackListUpdateTest,
             Tests::makeTrackStatesTest,
             Tests::makeUpdateScreenTest,
             Tests::makeWebRemoteAccessTest,
             Tests::makeWebRemoteApiTest,
             Tests::makeWebRemoteServerTest }) {
        std::unique_ptr<QObject> test(make());
        failures += QTest::qExec(test.get(), argc, argv);
    }
    return failures == 0 ? 0 : 1;
}
