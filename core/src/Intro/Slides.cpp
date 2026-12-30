#include "Slides.h"

#include <QCoreApplication>

namespace Intro {

QList<Slide> slides(Device device)
{
    const bool phone = device == Device::Phone;
    const QString suffix = phone ? QStringLiteral("phone") : QStringLiteral("computer");
    return {
        { QStringLiteral(":/intro/logo.json"), QStringLiteral("CloudMus · Welcome"),
            QCoreApplication::translate("Intro", "Welcome to CloudMus"),
            QCoreApplication::translate("Intro", "All your music in one player") },
        { QStringLiteral(":/intro/sources.json"), QStringLiteral("CloudMus · Sources"),
            QCoreApplication::translate("Intro", "Every source in one place"),
            phone ? QCoreApplication::translate("Intro", "Music services and the files on your phone")
                  : QCoreApplication::translate("Intro", "Music services and the files on your computer") },
        { QStringLiteral(":/intro/wave.json"), QStringLiteral("CloudMus · Waves"),
            QCoreApplication::translate("Intro", "Endless waves"),
            QCoreApplication::translate("Intro", "Music picked for you that never runs out") },
        { QStringLiteral(":/intro/offline-%1.json").arg(suffix), QStringLiteral("CloudMus · Offline"),
            QCoreApplication::translate("Intro", "Offline too"),
            QCoreApplication::translate("Intro", "Save playlists and listen without the internet") },
        { QStringLiteral(":/intro/start-%1.json").arg(suffix), QStringLiteral("CloudMus · Start"),
            QCoreApplication::translate("Intro", "Getting started"),
            phone ? QCoreApplication::translate("Intro", "Open the Library, pick a source and sign in")
                  : QCoreApplication::translate("Intro", "Pick a source on the left and sign in") },
    };
}

} // namespace Intro
