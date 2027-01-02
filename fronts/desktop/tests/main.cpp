#include <QCoreApplication>
#include <QStandardPaths>

#include <cstring>

#include "FakeBackend.h"
#include "TestRunner.h"

namespace Tests {
QObject* makeBrowseTest();
QObject* makeBrowserSignInTest();
QObject* makeCrashReporterTest();
QObject* makeHotkeysTest();
QObject* makeIntroductionTest();
QObject* makeSingleInstanceTest();
QObject* makeStarPromptTest();
QObject* makeUpdateTest();
int runCrashReporterChildIfAsked(int argc, char** argv);
}

int main(int argc, char** argv)
{
    // The same binary doubles as the backend the tests start — see
    // FakeBackend.h.
    for (int i = 1; i < argc; ++i) {
        if (std::strcmp(argv[i], Tests::kFakeBackendArgument) == 0)
            return Tests::runFakeBackend(argc - i - 1, argv + i + 1);
    }

    // ...and as the crashing program CrashReporterTest needs.
    if (const int code = Tests::runCrashReporterChildIfAsked(argc, argv); code >= 0)
        return code;

    Tests::useThrowawayHome();
    QCoreApplication app(argc, argv);
    // Anything a test saves goes to throwaway locations, not the user's.
    QStandardPaths::setTestModeEnabled(true);
    return Tests::runTests({ Tests::makeBrowseTest,
             Tests::makeBrowserSignInTest,
             Tests::makeCrashReporterTest,
             Tests::makeHotkeysTest,
             Tests::makeIntroductionTest,
             Tests::makeSingleInstanceTest,
             Tests::makeStarPromptTest,
             Tests::makeUpdateTest }, argc, argv);
}
