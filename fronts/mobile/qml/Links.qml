pragma Singleton
import QtQuick

// A link to open in a browser, from wherever it's tapped: Main takes it to
// the platform (Platform::openUrl), which finds a browser for it or has
// BrowserOffer ask to fetch one. Never Qt.openUrlExternally: on a device with
// no browser (a head unit) it does nothing, and says nothing.
QtObject {
    // The app's look as a browser outside it has to wear it: the theme the
    // user picked (light or dark), as JSON (CloudMus Sign-in's BrowserTheme).
    readonly property string theme: JSON.stringify({
        dark: Theme.dark,
        window: Theme.windowBackground.toString(),
        bar: Theme.surface100.toString(),
        field: Theme.surface300.toString(),
        menu: (Theme.dark ? Theme.surface300 : Theme.surface200).toString(),
        ink: Theme.ink.toString(),
        inkTertiary: Theme.inkTertiary.toString(),
        accent: Theme.accent.toString()
    })
    signal requested(string url)
    function open(url) {
        if (url !== "")
            requested(url)
    }
}
