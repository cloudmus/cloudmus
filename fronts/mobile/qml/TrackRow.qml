import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Layouts

// A track in a list, marked as on the desktop (TrackRowDelegate): a dot if it's
// downloaded, a line along the bottom while it downloads, a heart if liked or
// disliked, and faded if it can't be played.
ItemDelegate {
    id: row

    // `var`: a replica's rows arrive empty until fetched.
    required property int index
    required property var title
    required property var artist
    required property var durationMs
    required property var coverUrl
    required property var isCurrent
    // Whether it's on disk, or how far its download has got (0..1, else empty).
    required property var cached
    required property var downloadProgress
    required property var liked
    required property var disliked
    required property var unavailable
    // History's rows: when it played.
    required property var playedAt
    property bool showMenu: false
    // Where it comes from, a small icon by its marks: a URL, or empty for none.
    property url sourceIcon
    // A video, not a release of the service: a mark beside the source's.
    property bool isVideo: false
    // A long press picks it out (selectRequested), for something done to
    // several at once; `selected` shows it picked.
    property bool selectable: false
    property bool selected: false
    signal selectRequested()
    // For a list that narrows down to its covers: the width to lay itself out
    // at whatever the row's own is.
    property real layoutWidth: 0
    signal menuRequested()
    readonly property bool downloading: typeof downloadProgress === "number" && downloadProgress >= 0
    readonly property color faintAccent: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.35)
    readonly property bool current: isCurrent === true
    property bool playing: false
    // Played before the one that does: the cover and texts faded.
    property bool dimmed: false
    // The list is edited by dragging: room for the grip at the right end, and
    // the grip itself on the rows that can be moved. The list takes the finger
    // there (QueueReorder), not the row.
    property bool gripSpace: false
    property bool grip: false
    readonly property real gripWidth: Theme.dp(40)
    // Of what fades: an unavailable row has its own fading already.
    readonly property real _dim: dimmed && unavailable !== true ? 0.5 : 1

    // Its list's, or its parent's when something else (a Loader) holds it.
    width: ListView.view ? ListView.view.width : (parent ? parent.width : 0)
    // Scaling with the rest: a column of covers takes them for its margins.
    leftPadding: Theme.dp(10)
    rightPadding: gripSpace ? 0 : Theme.dp(10)
    // Basic's ItemDelegate pads more at the top than at the bottom.
    topPadding: 0
    bottomPadding: 0
    onPressAndHold: {
        if (selectable)
            selectRequested()
        else if (showMenu)
            menuRequested()
    }
    height: Theme.rowHeight + Theme.dp(8)

    background: Rectangle {
        color: row.down && ripple.flat ? Theme.surface300
             : row.selected ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.18)
             : (row.current ? Theme.surface200 : "transparent")
        Behavior on color { ColorAnimation { duration: Theme.durationFast } }
        Ripple {
            id: ripple
            pressed: row.pressed
            pressX: row.pressX
            pressY: row.pressY
        }
        Rectangle {
            visible: row.current
            width: Theme.dp(3)
            height: parent.height - Theme.dp(16)
            anchors.verticalCenter: parent.verticalCenter
            radius: width / 2
            color: Theme.accent
        }
        // Its download, along the bottom edge.
        Rectangle {
            objectName: "downloadBar"
            visible: row.downloading
            // From under the title to the row's right margin.
            x: row.leftPadding + Theme.dp(52) + Theme.dp(14)
            anchors.bottom: parent.bottom
            height: Theme.dp(2)
            radius: height / 2
            width: (parent.width - x - row.rightPadding) * (row.downloading ? Math.min(1, row.downloadProgress) : 0)
            color: row.faintAccent
            Behavior on width { NumberAnimation { duration: Theme.durationFast } }
        }
    }

    contentItem: Item {
        clip: row.width < row.layoutWidth - 1
        RowLayout {
            // At its own width, the row closing over it like a curtain: nothing
            // is laid out anew each frame, and what's cut off can't be pressed.
            width: Math.max(parent.width, row.layoutWidth - row.leftPadding - row.rightPadding)
            height: parent.height
            spacing: Theme.dp(14)
            opacity: row.unavailable === true ? 0.45 : 1
            Cover {
                id: rowCover
                objectName: "rowCover"
                Layout.preferredWidth: Theme.dp(52)
                Layout.preferredHeight: Theme.dp(52)
                source: row.coverUrl || ""
                opacity: row._dim

                // Picked: a check over the cover.
                Rectangle {
                    objectName: "selectedMark"
                    anchors.fill: parent
                    radius: parent.radius
                    visible: row.selected
                    color: Theme.accent
                    IconImage {
                        anchors.centerIn: parent
                        source: "qrc:/icons/check.svg"
                        sourceSize: Qt.size(Theme.dp(28), Theme.dp(28))
                        color: Theme.inkOnAccent
                    }
                }
                // What plays now, over its cover: only on that row.
                Loader {
                    anchors.fill: parent
                    active: row.current && row.playing
                    sourceComponent: Rectangle {
                        radius: rowCover.radius
                        color: "#80000000"
                        EqualizerBars {
                            objectName: "playingBars"
                            anchors.centerIn: parent
                        }
                    }
                }
            }
            ColumnLayout {
                objectName: "rowTexts"
                Layout.fillWidth: true
                spacing: Theme.dp(2)
                opacity: row._dim
                Text {
                    Layout.fillWidth: true
                    text: row.title || ""
                    color: row.current ? Theme.accent : Theme.ink
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
                Text {
                    Layout.fillWidth: true
                    visible: text !== ""
                    text: row.artist || ""
                    color: Theme.inkSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSmall
                    elide: Text.ElideRight
                }
            }
            RowLayout {
                spacing: Theme.dp(8)
                opacity: row._dim
                Rectangle {
                    objectName: "cachedMark"
                    visible: row.cached === true
                    implicitWidth: Theme.dp(6)
                    implicitHeight: Theme.dp(6)
                    radius: width / 2
                    color: row.faintAccent
                }
                IconImage {
                    objectName: "rowVideoIcon"
                    visible: row.isVideo
                    source: "qrc:/icons/videocam.svg"
                    sourceSize.width: Theme.dp(16)
                    sourceSize.height: Theme.dp(16)
                    color: Theme.inkTertiary
                }
                IconImage {
                    objectName: "rowSourceIcon"
                    visible: row.sourceIcon != ""
                    source: row.sourceIcon
                    sourceSize.width: Theme.dp(16)
                    sourceSize.height: Theme.dp(16)
                    color: Theme.inkTertiary
                }
                IconImage {
                    visible: row.liked === true || row.disliked === true
                    source: row.liked === true ? "qrc:/icons/favorite.svg" : "qrc:/icons/heart_off.svg"
                    sourceSize.width: Theme.dp(14)
                    sourceSize.height: Theme.dp(14)
                    color: row.liked === true ? Theme.accent : Theme.inkTertiary
                }
            }
            ColumnLayout {
                spacing: 0
                opacity: row._dim
                Text {
                    Layout.alignment: Qt.AlignRight
                    // Not every list a source has comes with durations.
                    text: row.durationMs > 0 ? Theme.formatTime(row.durationMs) : ""
                    color: Theme.inkTertiary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSmall
                    font.features: { "tnum": 1 }
                }
                Text {
                    Layout.alignment: Qt.AlignRight
                    visible: text !== ""
                    text: Theme.formatPlayedAt(row.playedAt)
                    color: Theme.inkTertiary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSmall
                }
            }
            IconButton {
                visible: row.showMenu
                iconName: "more_horiz"
                color: Theme.inkSecondary
                onClicked: row.menuRequested()
            }
            // Two lines, in a place as wide as a finger needs.
            Item {
                objectName: "rowGrip"
                visible: row.gripSpace
                opacity: row.grip ? 1 : 0
                Layout.preferredWidth: row.gripWidth
                Layout.fillHeight: true
                Layout.leftMargin: -Theme.dp(14)
                Column {
                    anchors.centerIn: parent
                    spacing: Theme.dp(6)
                    Repeater {
                        model: 2
                        Rectangle {
                            width: Theme.dp(16)
                            height: Theme.dp(2)
                            radius: height / 2
                            color: Theme.inkTertiary
                        }
                    }
                }
            }
        }
    }
}
