import QtQuick
import QtQuick.Window
import QtQuick.Controls.impl

// A track's cover with rounded corners, or a note on a surface when it has
// none. The pictures are square, the corners cut as they're drawn: they're
// this item's radius at any size, whatever size the picture under them is.
//
// Nothing blinks: see CrossfadeImage. While the size changes, what's there
// stretches; once it has settled, a picture of the new size comes that way.
Rectangle {
    id: cover

    property string source
    // With no cover: generated art from this, as on the desktop, if set.
    property string seed
    // With no cover: the glyph for it (Playlist.coverIcon, or the one
    // ViewModel::playlistCoverIcon() picks for its kind), drawn over the
    // generated art. The names: as ViewModel::coverIconSymbol().
    property string icon
    // The glyph (an icon's file name) when the source names none: a track's
    // note, say.
    property string fallbackIcon
    readonly property string _glyph: ({
        wave: "radio", saved: "file_download", device: "smartphone", folder: "folder", album: "album",
        removable: "usb_drive", playlist: "playlist_play", liked: "favorite", history: "history", person: "person", search: "search"
    })[icon] || fallbackIcon
    // A picture that isn't square fills it, cut at its edges, rather than lying
    // over a blurred copy of itself.
    property bool crop: false
    // An accent line around it, for the one that's active.
    property bool outlined: false
    // Another cover comes as on the desktop's hero: see CrossfadeImage.
    property bool zoomOnChange: false
    readonly property bool changing: picture.changing
    readonly property real enteringScale: picture.enteringScale

    radius: Theme.coverRadius
    color: _showing ? "transparent" : Theme.surface300

    // What's to be shown, drawn at the size it is shown at: sharp, and no more
    // memory than that takes.
    property int _side: 0
    readonly property string _wanted: {
        if (_side <= 0 || (source === "" && seed === ""))
            return ""
        return "image://cover/" + (source !== "" ? (crop ? "c" : "f") + encodeURIComponent(source) : "s" + encodeURIComponent(seed))
    }
    // The picture on screen, and whether there is one.
    readonly property string shownSource: picture.shownSource
    readonly property int shownSide: picture.shownWidth
    readonly property bool _showing: picture.showing

    // What's shown goes at once: see CrossfadeImage.clear().
    function clear() { picture.clear() }

    function _pixels() { return Math.round(width * Screen.devicePixelRatio) }
    function _settleSize() {
        const pixels = _pixels()
        if (pixels > 0 && Math.abs(pixels - _side) > 2)
            _side = pixels
    }
    onWidthChanged: {
        // The first size goes at once, a change waits for the last of it.
        if (_side === 0)
            firstSize.restart()
        else
            settling.restart()
    }
    Component.onCompleted: _settleSize()
    // Next turn of the event loop, once a layout has had its say. A timer, not
    // Qt.callLater(): it goes with the cover if a list drops it meanwhile.
    Timer {
        id: firstSize
        interval: 0
        onTriggered: cover._settleSize()
    }
    Timer {
        id: settling
        interval: 300
        onTriggered: cover._settleSize()
    }
    // Nothing to show (yet): the glyph, or a note, on the plain surface.
    IconImage {
        anchors.centerIn: parent
        visible: !cover._showing
        source: "qrc:/icons/" + (cover._glyph || "music_note") + ".svg"
        sourceSize.width: Math.round(cover.width * 0.45)
        sourceSize.height: Math.round(cover.width * 0.45)
        color: Theme.inkTertiary
    }

    // Over the generated art.
    IconImage {
        anchors.centerIn: parent
        z: 1
        visible: cover.source === "" && cover.seed !== "" && cover._glyph !== ""
        source: cover._glyph !== "" ? "qrc:/icons/" + cover._glyph + ".svg" : ""
        sourceSize.width: Math.round(cover.width * 0.5)
        sourceSize.height: Math.round(cover.width * 0.5)
        color: "#E6FFFFFF"
    }

    CrossfadeImage {
        id: picture
        anchors.fill: parent
        target: cover._wanted
        pixels: Qt.size(cover._side, cover._side)
        radius: cover.radius
        zoomOnChange: cover.zoomOnChange
    }

    // Reaching a little past the picture: right on its edge, the picture's
    // antialiased corners showed outside the line's.
    Rectangle {
        anchors.fill: parent
        anchors.margins: -Theme.dp(1)
        z: 2
        visible: cover.outlined
        radius: cover.radius + Theme.dp(1)
        color: "transparent"
        border.width: Theme.dp(3)
        border.color: Theme.accent
    }
}
