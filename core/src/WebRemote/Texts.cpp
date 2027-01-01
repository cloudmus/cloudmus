#include "Texts.h"

#include <QCoreApplication>
#include <QList>
#include <QPair>

#include <algorithm>
#include <iterator>

#include "Languages.h"
#include "Translator.h"

namespace WebRemote {

namespace {

// Every t("…") of core/resources/web/app.js, for lupdate to find.
constexpr const char* kTexts[] = {
    QT_TRANSLATE_NOOP("WebRemote", "Access blocked"),
    QT_TRANSLATE_NOOP("WebRemote", "Add to the end"),
    QT_TRANSLATE_NOOP("WebRemote", "Added to the queue: %1"),
    QT_TRANSLATE_NOOP("WebRemote", "Album"),
    QT_TRANSLATE_NOOP("WebRemote", "Albums"),
    QT_TRANSLATE_NOOP("WebRemote", "Artist page"),
    QT_TRANSLATE_NOOP("WebRemote", "Artists"),
    QT_TRANSLATE_NOOP("WebRemote", "Back"),
    QT_TRANSLATE_NOOP("WebRemote", "Choose your animal"),
    QT_TRANSLATE_NOOP("WebRemote", "Clear"),
    QT_TRANSLATE_NOOP("WebRemote", "Close"),
    QT_TRANSLATE_NOOP("WebRemote", "CloudMus was restarted since. Find it again by searching."),
    QT_TRANSLATE_NOOP("WebRemote", "Couldn't do that. Try again."),
    QT_TRANSLATE_NOOP("WebRemote", "Couldn't load this"),
    QT_TRANSLATE_NOOP("WebRemote", "Couldn't search in: %1"),
    QT_TRANSLATE_NOOP("WebRemote", "Duration"),
    QT_TRANSLATE_NOOP("WebRemote", "Explicit"),
    QT_TRANSLATE_NOOP("WebRemote", "Drag to move"),
    QT_TRANSLATE_NOOP("WebRemote", "Find a track above and tap it to play it."),
    QT_TRANSLATE_NOOP("WebRemote", "More"),
    QT_TRANSLATE_NOOP("WebRemote", "More tracks"),
    QT_TRANSLATE_NOOP("WebRemote", "Next"),
    QT_TRANSLATE_NOOP("WebRemote", "No connection to CloudMus. Looking for it… If it doesn't come back, check that this device is on the same network and scan the code again."),
    QT_TRANSLATE_NOOP("WebRemote", "Nothing found"),
    QT_TRANSLATE_NOOP("WebRemote", "Nothing is playing"),
    QT_TRANSLATE_NOOP("WebRemote", "Official site"),
    QT_TRANSLATE_NOOP("WebRemote", "Only the first tracks are shown."),
    QT_TRANSLATE_NOOP("WebRemote", "Open the player"),
    QT_TRANSLATE_NOOP("WebRemote", "Open the remote by its code"),
    QT_TRANSLATE_NOOP("WebRemote", "Open track page"),
    QT_TRANSLATE_NOOP("WebRemote", "Pause"),
    QT_TRANSLATE_NOOP("WebRemote", "Play"),
    QT_TRANSLATE_NOOP("WebRemote", "Play %1"),
    QT_TRANSLATE_NOOP("WebRemote", "Play next"),
    QT_TRANSLATE_NOOP("WebRemote", "Player"),
    QT_TRANSLATE_NOOP("WebRemote", "Plays next: %1"),
    QT_TRANSLATE_NOOP("WebRemote", "Popular tracks"),
    QT_TRANSLATE_NOOP("WebRemote", "Position"),
    QT_TRANSLATE_NOOP("WebRemote", "Previous"),
    QT_TRANSLATE_NOOP("WebRemote", "Quality"),
    QT_TRANSLATE_NOOP("WebRemote", "Queue"),
    QT_TRANSLATE_NOOP("WebRemote", "Read more"),
    QT_TRANSLATE_NOOP("WebRemote", "Reconnect"),
    QT_TRANSLATE_NOOP("WebRemote", "Remove from the queue"),
    QT_TRANSLATE_NOOP("WebRemote", "Repeat"),
    QT_TRANSLATE_NOOP("WebRemote", "Repeat: list"),
    QT_TRANSLATE_NOOP("WebRemote", "Repeat: off"),
    QT_TRANSLATE_NOOP("WebRemote", "Repeat: track"),
    QT_TRANSLATE_NOOP("WebRemote", "Scan the code in CloudMus again: Settings, Remote and speakers."),
    QT_TRANSLATE_NOOP("WebRemote", "Scan the code in CloudMus: Settings, Remote and speakers."),
    QT_TRANSLATE_NOOP("WebRemote", "Search"),
    QT_TRANSLATE_NOOP("WebRemote", "Show the picture"),
    QT_TRANSLATE_NOOP("WebRemote", "Shuffle"),
    QT_TRANSLATE_NOOP("WebRemote", "Similar artists"),
    QT_TRANSLATE_NOOP("WebRemote", "Source"),
    QT_TRANSLATE_NOOP("WebRemote", "The music service didn't answer."),
    QT_TRANSLATE_NOOP("WebRemote", "The owner blocked this device from controlling CloudMus."),
    QT_TRANSLATE_NOOP("WebRemote", "The owner disconnected this device."),
    QT_TRANSLATE_NOOP("WebRemote", "The queue has changed. Try again."),
    QT_TRANSLATE_NOOP("WebRemote", "The queue is empty"),
    QT_TRANSLATE_NOOP("WebRemote", "This link doesn't work any more"),
    QT_TRANSLATE_NOOP("WebRemote", "This list is out of date. Open it again."),
    QT_TRANSLATE_NOOP("WebRemote", "This page is out of date"),
    QT_TRANSLATE_NOOP("WebRemote", "To the current track"),
    QT_TRANSLATE_NOOP("WebRemote", "Tracks"),
    QT_TRANSLATE_NOOP("WebRemote", "Tracks, artists, albums"),
    QT_TRANSLATE_NOOP("WebRemote", "Try again"),
    QT_TRANSLATE_NOOP("WebRemote", "Video"),
    QT_TRANSLATE_NOOP("WebRemote", "Volume"),
    QT_TRANSLATE_NOOP("WebRemote", "You were disconnected"),
    QT_TRANSLATE_NOOP("WebRemote", "Your icon"),
    QT_TRANSLATE_NOOP("WebRemote", "%1 ms"),
    QT_TRANSLATE_NOOP("WebRemote", "Center"),
    QT_TRANSLATE_NOOP("WebRemote", "Correction"),
    QT_TRANSLATE_NOOP("WebRemote", "Earlier"),
    QT_TRANSLATE_NOOP("WebRemote", "Front"),
    QT_TRANSLATE_NOOP("WebRemote", "Front left"),
    QT_TRANSLATE_NOOP("WebRemote", "Front right"),
    QT_TRANSLATE_NOOP("WebRemote", "Getting in step…"),
    QT_TRANSLATE_NOOP("WebRemote", "If this speaker is heard late, move towards the minus until the echo is gone. Bluetooth speakers need it."),
    QT_TRANSLATE_NOOP("WebRemote", "Later"),
    QT_TRANSLATE_NOOP("WebRemote", "Place in the room"),
    QT_TRANSLATE_NOOP("WebRemote", "Play on this device"),
    QT_TRANSLATE_NOOP("WebRemote", "Playing together with the player"),
    QT_TRANSLATE_NOOP("WebRemote", "Rear"),
    QT_TRANSLATE_NOOP("WebRemote", "Rear left"),
    QT_TRANSLATE_NOOP("WebRemote", "Rear right"),
    QT_TRANSLATE_NOOP("WebRemote", "Stereo"),
    QT_TRANSLATE_NOOP("WebRemote", "Stop"),
    QT_TRANSLATE_NOOP("WebRemote", "Subwoofer"),
    QT_TRANSLATE_NOOP("WebRemote", "The music plays here too, together with the player. Keep this page open."),
    QT_TRANSLATE_NOOP("WebRemote", "This browser can't play the sound"),
    QT_TRANSLATE_NOOP("WebRemote", "This device as a speaker"),
    QT_TRANSLATE_NOOP("WebRemote", "This device is no longer a speaker"),
    QT_TRANSLATE_NOOP("WebRemote", "The player asks this device to play the music too. The browser needs a tap for that."),
    QT_TRANSLATE_NOOP("WebRemote", "This device is too quiet next to the others. Turn up its own volume and check again."),
    QT_TRANSLATE_NOOP("WebRemote", "Check again"),
    QT_TRANSLATE_NOOP("WebRemote", "Checking… The speakers play all at once."),
    QT_TRANSLATE_NOOP("WebRemote", "Loud enough now"),
    QT_TRANSLATE_NOOP("WebRemote", "Play a test sound"),
};

// "ru-RU,ru;q=0.9,en;q=0.8" as a list, the most wanted first.
QStringList languagesOf(const QByteArray& acceptLanguage)
{
    QList<QPair<double, QString>> wanted;
    for (const QByteArray& part : acceptLanguage.left(512).split(',')) {
        const QList<QByteArray> fields = part.split(';');
        double weight = 1;
        for (const QByteArray& field : fields.mid(1)) {
            if (field.trimmed().startsWith("q="))
                weight = field.trimmed().mid(2).toDouble();
        }
        if (const QString code = QString::fromLatin1(fields.first().trimmed()); !code.isEmpty() && weight > 0)
            wanted.append({ weight, code });
    }
    std::stable_sort(wanted.begin(), wanted.end(), [](const auto& a, const auto& b) { return a.first > b.first; });
    QStringList codes;
    for (const auto& language : std::as_const(wanted))
        codes.append(language.second);
    return codes;
}

} // namespace

QStringList pageTexts()
{
    QStringList all;
    for (const char* text : kTexts)
        all.append(QString::fromUtf8(text));
    return all;
}

QJsonObject translatedTexts(const QByteArray& acceptLanguage)
{
    // The guest's language, whatever the app itself is in.
    const QString code = I18n::resolveLanguage({ }, languagesOf(acceptLanguage));
    QJsonObject texts;
    I18n::Catalog catalog;
    if (code != QLatin1String("en")
        && catalog.load(QStringLiteral("cloudmus_%1.qm").arg(code), QStringLiteral(":/i18n"))) {
        for (const char* text : kTexts) {
            if (const QString translated = catalog.translate("WebRemote", text, nullptr, -1); !translated.isEmpty())
                texts.insert(QString::fromUtf8(text), translated);
        }
    }
    return { { QStringLiteral("language"), code }, { QStringLiteral("texts"), texts } };
}

} // namespace WebRemote
