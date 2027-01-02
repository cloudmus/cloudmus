#include <QApplication>
#include <QStandardPaths>

#include <cstring>

#include "FakeBackend.h"
#include "TestRunner.h"

namespace Tests {
QObject* makeAuthCardTest();
QObject* makeWindowHostTest();
QObject* makeSearchPageTest();
QObject* makeThemedToolTipTest();
QObject* makeHoldToQuitTest();
QObject* makeFocusTest();
QObject* makeHotkeysPageTest();
QObject* makeBatteryPageTest();
QObject* makeRemotePageTest();
QObject* makeRemoteGuestsStripTest();
QObject* makeSourcePageTest();
QObject* makePreloadUiTest();
QObject* makeCachingUiTest();
QObject* makeAmbientTickerTest();
QObject* makeAboutDialogTest();
QObject* makeCoverArtCacheTest();
QObject* makeHeroPanelTest();
QObject* makeDisabledLookTest();
QObject* makeAutostartTest();
QObject* makeToastNotifierTest();
QObject* makeQrCodeViewTest();
QObject* makeSettingsDialogTest();
QObject* makeIntroductionOverlayTest();
QObject* makeMenuPlacementTest();
QObject* makeQueueEditingUiTest();
QObject* makeSlideDeckTest();
QObject* makeReleaseDialogsTest();
}

// The window's tests: a QApplication, run offscreen (see CMakeLists.txt's
// add_test()). Like cloudmus-qt-tests, this binary doubles as the fake
// backend the tests start.
int main(int argc, char** argv)
{
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], Tests::kFakeBackendArgument) == 0)
            return Tests::runFakeBackend(argc - i - 1, argv + i + 1);
    }

    Tests::useThrowawayHome();
    QApplication app(argc, argv);
    // Anything a test saves goes to throwaway locations, not the user's.
    QStandardPaths::setTestModeEnabled(true);
    // The same all the year round: the holidays come in the tests about them.
    qputenv("CLOUDMUS_HOLIDAY", "0");
    return Tests::runTests({ Tests::makeWindowHostTest, Tests::makeFocusTest, Tests::makeHotkeysPageTest,
             Tests::makeBatteryPageTest, Tests::makeRemotePageTest, Tests::makeRemoteGuestsStripTest, Tests::makeSourcePageTest, Tests::makePreloadUiTest,
             Tests::makeCachingUiTest, Tests::makeAboutDialogTest,
             Tests::makeCoverArtCacheTest, Tests::makeDisabledLookTest, Tests::makeAutostartTest,
             Tests::makeToastNotifierTest, Tests::makeThemedToolTipTest, Tests::makeQrCodeViewTest,
             Tests::makeAmbientTickerTest, Tests::makeSettingsDialogTest, Tests::makeHoldToQuitTest,
             Tests::makeIntroductionOverlayTest, Tests::makeAuthCardTest, Tests::makeMenuPlacementTest, Tests::makeSearchPageTest, Tests::makeHeroPanelTest,
             Tests::makeQueueEditingUiTest, Tests::makeSlideDeckTest, Tests::makeReleaseDialogsTest }, argc, argv);
}
