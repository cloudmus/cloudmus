import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Cloudmus.Mobile

// The header of an album, a playlist, a folder and an artist: one for all of
// them. Back (level with the picture's middle), a picture (square, or round for a person) with the title, a
// line under it and a row of actions (the star, the filter's button, then
// what the page puts in), and Play, over art generated from the title. The
// filter's field comes out under it, in every orientation, and is shut by the
// same button.
//
// The page puts the rest of the actions in as children and does what the
// filter and the buttons ask.
ColumnLayout {
    id: header
    spacing: 0

    // The page is wider than it's tall: a phone on its side, a head unit.
    property bool wide: false
    property string seed
    property string title
    property string subtitle
    property bool subtitleTappable: false
    readonly property Item subtitleItem: texts
    property string coverSource
    property string coverIcon
    property string largeCoverSource
    property var captionLines: []
    property bool round: false
    property bool loading: false
    property bool canPlay: true
    // A station has no list to filter.
    property bool canFilter: true
    // The star, first among the actions.
    property bool canStar: false
    property bool starred: false
    property string starObjectName: "headerStar"
    // What a page puts in after the filter's button.
    default property alias actions: actionRow.data
    readonly property int actionSize: Theme.dp(40)
    // Where the page's own cover over the header (picked rows) goes.
    readonly property Item bar: bar

    signal backRequested()
    signal playRequested()
    signal starClicked()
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
    // The line under the title comes a moment after the page, so that it's
    // always seen to arrive with the wipe, whether the page had it already or
    // got it a moment later.
    property bool _lineShown: false
    Timer {
        running: true
        interval: Theme.durationPage
        onTriggered: header._lineShown = true
    }
    readonly property real _margin: Theme.dp(8)
    // The gap between what's drawn, from the screen's edge to Play and on to the
    // other edge: Back's glyph sits inside its touch area, which counts.
    readonly property real _gap: Theme.dp(12)
    readonly property real _pictureSide: wide ? Theme.dp(88) : Theme.dp(80)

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

        RowLayout {
            anchors.fill: parent
            anchors.topMargin: header._margin
            anchors.bottomMargin: header._margin
            anchors.rightMargin: header._gap
            spacing: 0
            IconButton {
                id: back
                objectName: "headerBack"
                // Its touch area starts at the edge; the glyph is that far in.
                readonly property real inset: (width - iconSize) / 2
                Layout.leftMargin: header._gap - inset
                iconName: "arrow_back"
                color: "#FFFFFF"
                onClicked: header.backRequested()
            }
            Cover {
                id: headerCover
                objectName: "headerCover"
                Layout.leftMargin: header._gap - back.inset
                Layout.preferredWidth: header._pictureSide
                Layout.preferredHeight: header._pictureSide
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
            // What it's called, under the title what it is, and the actions.
            ColumnLayout {
                Layout.fillWidth: true
                Layout.leftMargin: header._gap
                spacing: Theme.dp(2)
                // One line each, moving along when it doesn't fit, as the track's
                // title does on the main screen.
                TrackTitleBlock {
                    id: texts
                    objectName: "headerTitle"
                    Layout.fillWidth: true
                    title: header.title
                    artist: header._lineShown ? header.subtitle : ""
                    titleColor: "#FFFFFF"
                    artistColor: "#D9FFFFFF"
                    artistSize: Theme.fontSmall
                    artistLink: header.subtitleTappable
                    onArtistTapped: header.subtitleClicked()
                    copyable: header.title !== ""
                    onHeld: header.titleHeld()
                }
                RowLayout {
                    Layout.leftMargin: -(header.actionSize - Theme.dp(20)) / 2
                    spacing: 0
                    IconButton {
                        objectName: header.starObjectName
                        visible: header.canStar
                        size: header.actionSize
                        iconName: header.starred ? "star" : "star_border"
                        color: "#FFFFFF"
                        onClicked: header.starClicked()
                    }
                    IconButton {
                        objectName: "headerSearch"
                        visible: header.canFilter
                        size: header.actionSize
                        iconName: header.filterOpen ? "close" : "search"
                        color: "#FFFFFF"
                        onClicked: header.toggleFilter()
                    }
                    RowLayout {
                        id: actionRow
                        spacing: 0
                    }
                }
            }
            IconButton {
                objectName: "headerPlay"
                Layout.leftMargin: header._gap
                iconName: "play_arrow"
                filled: true
                size: Theme.touchLarge
                enabled: header.canPlay
                onClicked: header.playRequested()
            }
        }
    }

    // It comes out under the header.
    Panel {
        color: Theme.surface100
        radius: 0
        padding: 0
        shown: header.filterOpen
        FilterField {
            id: filterField
            objectName: header.filterObjectName
            searchEverywhereEnabled: true
            Layout.fillWidth: true
            Layout.margins: header._margin
            Layout.preferredHeight: Theme.barHeight - Theme.dp(16)
            // The words go on to the search; the list is whole again.
            onSearchEverywhereRequested: (query) => {
                header.closeFilter()
                header.searchEverywhereRequested(query)
            }
            // Text put in by anything but the button shows the field.
            onTextChanged: {
                if (text !== "")
                    header.filterOpen = true
                header.filterEdited(text)
            }
        }
    }
}
