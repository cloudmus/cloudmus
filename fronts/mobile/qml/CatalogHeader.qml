import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Cloudmus.Mobile

// The header of an album, a playlist, a folder and an artist: one for all of
// them. Back and the filter's button in the top row, a picture (square, or
// round for a person) with the title, a line under it and a row of actions,
// and Play, over art generated from the title. The filter's field comes out
// under it (on a wide screen it takes the title's place, in the top row) and
// is shut again by the same button.
//
// The page puts the actions in as children and does what the filter and the
// buttons ask. The picture has the room under Back, and the text beside it
// rises into the top row's empty middle, so it takes no more height than a
// header with the picture beside Back would.
ColumnLayout {
    id: header
    spacing: 0

    // The page is wider than it's tall: a phone on its side, a head unit.
    property bool wide: false
    property string seed
    property string title
    property string subtitle
    property bool subtitleTappable: false
    readonly property Item subtitleItem: subtitleText
    property string coverSource
    property string coverIcon
    property string largeCoverSource
    property var captionLines: []
    property bool round: false
    property bool loading: false
    property bool canPlay: true
    // A station has no list to filter.
    property bool canFilter: true
    // What a page puts in: the buttons under the subtitle.
    default property alias actions: actionRow.data
    readonly property int actionSize: Theme.dp(40)
    // Where the page's own cover over the header (picked rows) goes.
    readonly property Item bar: bar

    signal backRequested()
    signal playRequested()
    signal titleHeld()
    signal subtitleClicked()
    signal largeCoverRequested()
    signal captionClicked(string target)
    signal searchEverywhereRequested(string query)
    // The filter's text changed, by typing or by the cross.
    signal filterEdited(string text)

    property string filterObjectName: "filter"
    readonly property alias filterField: filterField
    property bool filterOpen: false
    readonly property real _margin: Theme.dp(8)
    // The picture lies under Back on a phone held upright, beside it on a wide screen.
    readonly property real _pictureSide: wide ? Theme.dp(88) : Theme.dp(72)

    function openFilter() {
        filterOpen = true
        // The field is shown with the panel, a moment on.
        Qt.callLater(() => { if (header.filterOpen) filterField.forceActiveFocus() })
    }
    // Emptied and gone; the keyboard with it.
    function closeFilter() {
        filterOpen = false
        Qt.inputMethod.reset()
        filterField.clear()
        filterField.focus = false
        Qt.inputMethod.hide()
    }
    function toggleFilter() {
        if (filterOpen)
            closeFilter()
        else
            openFilter()
    }
    // Back shuts the filter first; true if it did (the page stays).
    function backInside() {
        if (!filterOpen)
            return false
        closeFilter()
        return true
    }

    Item {
        id: bar
        Layout.fillWidth: true
        implicitHeight: Theme.dp(header.wide ? 112 : 136)

        AuraBackground {
            anchors.fill: parent
            anchors.topMargin: -Theme.insetTop
            seed: header.seed
            edgeFade: Theme.dp(16)
        }

        IconButton {
            id: back
            objectName: "headerBack"
            x: header._margin
            y: header._margin
            iconName: "arrow_back"
            color: "#FFFFFF"
            onClicked: header.backRequested()
        }
        IconButton {
            id: search
            objectName: "headerSearch"
            visible: header.canFilter
            x: bar.width - width - header._margin
            y: header._margin
            iconName: header.filterOpen ? "close" : "search"
            color: "#FFFFFF"
            onClicked: header.toggleFilter()
        }

        Cover {
            id: headerCover
            objectName: "headerCover"
            x: header.wide ? back.x + back.width + Theme.dp(10) : header._margin
            y: header.wide ? Math.round((bar.height - height) / 2) : back.y + back.height
            width: header._pictureSide
            height: width
            crop: header.round
            radius: header.round ? width / 2 : Theme.coverRadius
            source: header.coverSource
            icon: header.coverIcon
            seed: header.seed
            // The one over the screen is this one, moved.
            opacity: headerPicture.away ? 0 : 1
            // A picture of its own opens over the screen.
            TapHandler {
                enabled: headerCover.source !== ""
                onTapped: {
                    header.largeCoverRequested()
                    headerPicture.open()
                }
            }
            FullScreenPicture {
                id: headerPicture
                objectName: "headerPicture"
                origin: headerCover
                originRadius: headerCover.radius
                zoomable: true
                picture: headerCover.source
                largePicture: header.largeCoverSource
                captionLines: header.captionLines
                onCaptionClicked: (target) => header.captionClicked(target)
            }
            // Loading shows on the cover: the buttons keep their places and
            // Play stays readable as Play.
            Rectangle {
                objectName: "loadingCover"
                anchors.fill: parent
                radius: parent.radius
                z: 3
                visible: header.loading
                color: "#33000000"
                CircularLoader {
                    // A round cover is circled along its edge.
                    anchors.centerIn: parent
                    width: header.round ? parent.width : Math.round(parent.width * 0.8)
                    height: width
                    running: header.loading
                    lineWidth: header.round ? LoaderStyle.lineWidth(width) : Theme.dp(3)
                    color: "#FFFFFF"
                }
            }
        }

        IconButton {
            id: play
            objectName: "headerPlay"
            // Under the filter's button; on a wide screen beside it, as
            // there's no room under.
            x: header.wide ? search.x - width - Theme.dp(4) : bar.width - width - header._margin
            y: header.wide ? Math.round((bar.height - height) / 2)
                           : Math.round((back.y + back.height + bar.height - header._margin - height) / 2)
            iconName: "play_arrow"
            filled: true
            size: Theme.touchLarge
            enabled: header.canPlay
            onClicked: header.playRequested()
        }

        // What it's called, under the title what it is, and the actions.
        ColumnLayout {
            id: texts
            readonly property real startX: headerCover.x + headerCover.width + Theme.dp(10)
            x: startX
            width: play.x - Theme.dp(10) - startX
            // A phone has it start level with Back; a wide screen centers it.
            y: header.wide ? Math.round((bar.height - height) / 2) : header._margin + Theme.dp(4)
            spacing: Theme.dp(2)
            opacity: header.wide && header.filterOpen ? 0 : 1
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: Theme.durationFast } }
            ShadowText {
                Layout.fillWidth: true
                text: header.title
                textFormat: Text.PlainText
                color: "#FFFFFF"
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontTitle + Theme.dp(3)
                font.weight: Font.Bold
                elide: Text.ElideRight
                // The room is one line's, with the actions under it.
                maximumLineCount: header.wide ? 1 : 2
                wrapMode: Text.Wrap
                TapHandler { onLongPressed: header.titleHeld() }
            }
            ShadowText {
                id: subtitleText
                objectName: "headerSubtitle"
                Layout.fillWidth: true
                visible: text !== ""
                text: header.subtitle
                textFormat: Text.PlainText
                color: "#D9FFFFFF"
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSmall
                elide: Text.ElideRight
                TapHandler {
                    id: subtitleTap
                    enabled: header.subtitleTappable
                    onTapped: header.subtitleClicked()
                }
                Ripple {
                    anchors.margins: -Theme.dp(4)
                    pressed: subtitleTap.pressed
                    pressX: subtitleTap.point.pressPosition.x
                    pressY: subtitleTap.point.pressPosition.y
                    radius: Theme.radius
                    color: "#FFFFFF"
                }
            }
            RowLayout {
                id: actionRow
                Layout.leftMargin: -Theme.dp(8)
                spacing: 0
            }
        }

        // On a wide screen the field takes the texts' place, in the top row.
        Item {
            id: filterInBar
            x: texts.startX
            y: header._margin
            width: play.x - Theme.dp(10) - x
            height: Theme.touch
            opacity: header.wide && header.filterOpen ? 1 : 0
            visible: opacity > 0
            Behavior on opacity { NumberAnimation { duration: Theme.durationFast } }
        }
    }

    // On a phone it comes out under the header.
    Panel {
        id: filterUnderBar
        color: Theme.surface100
        radius: 0
        padding: 0
        shown: header.filterOpen && !header.wide
        Item {
            id: filterSlot
            Layout.fillWidth: true
            implicitHeight: Theme.barHeight
        }
    }

    FilterField {
        id: filterField
        objectName: header.filterObjectName
        searchEverywhereEnabled: true
        onSearchEverywhereRequested: (query) => header.searchEverywhereRequested(query)
        parent: header.wide ? filterInBar : filterSlot
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.margins: header.wide ? 0 : header._margin
        height: Theme.barHeight - Theme.dp(16)
        // Text put in by anything but the button shows the field.
        onTextChanged: {
            if (text !== "")
                header.filterOpen = true
            header.filterEdited(text)
        }
    }
}
