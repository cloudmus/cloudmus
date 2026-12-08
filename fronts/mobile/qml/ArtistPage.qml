import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// An artist: what their source tells of them (ViewModel::ArtistScreen) over
// their popular tracks, which are the Playlist screen's of the same depth.
Page {
    id: page
    bottomPadding: Theme.pageInsetBottom

    property QtObject backend
    property QtObject platform
    signal closeRequested()
    signal trackMenuRequested()
    signal albumRequested(string albumId)
    signal similarRequested(string artistId)

    // See PlaylistPage: one stack of depths for both.
    property int depth: 0
    readonly property bool catalogPage: true
    readonly property QtObject artist: {
        backend.levelsRevision
        return backend.artistScreenAt(page.depth)
    }
    readonly property QtObject screen: {
        backend.levelsRevision
        return backend.playlistScreenAt(page.depth)
    }
    readonly property QtObject nowPlaying: backend.nowPlaying
    readonly property bool wide: width > height * 1.1
    readonly property bool loading: artist === null || artist.loading === true
    readonly property string name: artist !== null && artist.name ? artist.name : ""
    readonly property bool canPlay: screen !== null && screen.count > 0
    // The next depth's, asked for ahead, so an album's page has it at once.
    Component.onCompleted: backend.prepareLevel(page.depth + 1)
    StackView.onRemoved: if (backend.playlistScreens) backend.playlistScreens.close(page.depth)

    // The source went away.
    Connections {
        target: page.screen
        ignoreUnknownSignals: true
        function onClosed() { page.closeRequested() }
    }

    background: Rectangle { color: Theme.surface0 }
    readonly property bool auraUnderStatusBar: true
    readonly property bool auraSpansStatusBar: true

    // A cover or a photo with what it's called, in a row that goes sideways.
    component Tile: AbstractButton {
        id: tile
        property string cover
        property string coverIcon
        property string caption
        property bool round: false
        width: Theme.dp(128)
        height: ListView.view ? ListView.view.height : implicitHeight
        padding: Theme.dp(8)
        focusPolicy: Qt.NoFocus
        background: Rectangle {
            radius: Theme.radius
            color: tile.down && tileRipple.flat ? Theme.surface200 : "transparent"
            Ripple {
                id: tileRipple
                radius: parent.radius
                pressed: tile.pressed
                pressX: tile.pressX
                pressY: tile.pressY
            }
        }
        contentItem: Item {
            Cover {
                id: tileCover
                width: parent.width
                height: width
                radius: tile.round ? width / 2 : Theme.coverRadius
                source: tile.cover
                seed: tile.text
                icon: tile.coverIcon
            }
            Text {
                id: tileTitle
                anchors.top: tileCover.bottom
                anchors.topMargin: Theme.dp(6)
                width: parent.width
                text: tile.text
                textFormat: Text.PlainText
                color: Theme.ink
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
                horizontalAlignment: tile.round ? Text.AlignHCenter : Text.AlignLeft
                elide: Text.ElideRight
            }
            Text {
                anchors.top: tileTitle.bottom
                width: parent.width
                text: tile.caption
                color: Theme.inkSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSmall
            }
        }
    }

    component Shelf: ListView {
        Layout.fillWidth: true
        implicitHeight: Theme.dp(184)
        orientation: ListView.Horizontal
        leftMargin: Theme.padding - Theme.dp(8)
        rightMargin: leftMargin
        boundsBehavior: Flickable.StopAtBounds
        maximumFlickVelocity: Theme.flickMaxVelocity
        flickDeceleration: Theme.flickDeceleration
    }

    component Heading: SectionHeading {
        Layout.fillWidth: true
        Layout.leftMargin: Theme.padding
        Layout.topMargin: Theme.dp(12)
        Layout.bottomMargin: Theme.dp(4)
    }

    component Section: Panel {
        color: "transparent"
        padding: 0
        spacing: 0
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        // The header, over art from the name.
        Item {
            Layout.fillWidth: true
            implicitHeight: Theme.dp(page.wide ? 128 : 144)
            AuraBackground {
                anchors.fill: parent
                anchors.topMargin: -Theme.insetTop
                seed: page.name
                edgeFade: Theme.dp(16)
            }
            RowLayout {
                anchors.fill: parent
                anchors.margins: Theme.dp(8)
                spacing: Theme.dp(10)
                IconButton {
                    objectName: "artistBack"
                    Layout.alignment: Qt.AlignTop
                    iconName: "arrow_back"
                    color: "#FFFFFF"
                    onClicked: page.closeRequested()
                }
                Cover {
                    Layout.preferredWidth: Theme.dp(104)
                    Layout.preferredHeight: Theme.dp(104)
                    radius: width / 2
                    source: page.artist !== null ? page.artist.coverUrl : ""
                    icon: "person"
                    seed: page.name
                    Rectangle {
                        anchors.fill: parent
                        radius: parent.radius
                        z: 3
                        visible: page.loading
                        color: "#33000000"
                        Spinner {
                            anchors.centerIn: parent
                            width: Math.round(parent.width * 0.8)
                            height: width
                            running: page.loading
                            lineWidth: Theme.dp(3)
                            color: "#FFFFFF"
                        }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: Theme.dp(2)
                    ShadowText {
                        Layout.fillWidth: true
                        text: page.name
                        textFormat: Text.PlainText
                        color: "#FFFFFF"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontTitle + Theme.dp(3)
                        font.weight: Font.Bold
                        elide: Text.ElideRight
                        maximumLineCount: 2
                        wrapMode: Text.Wrap
                    }
                    ShadowText {
                        Layout.fillWidth: true
                        visible: text !== ""
                        text: page.artist !== null ? page.artist.facts : ""
                        textFormat: Text.PlainText
                        color: "#D9FFFFFF"
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSmall
                        elide: Text.ElideRight
                        maximumLineCount: 2
                        wrapMode: Text.Wrap
                    }
                }
                IconButton {
                    objectName: "artistPlay"
                    iconName: "play_arrow"
                    filled: true
                    size: Theme.touchLarge
                    enabled: page.canPlay
                    onClicked: page.screen.playAll()
                }
            }
        }

        ScrollList {
            id: list
            objectName: "artistTracks"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            cacheBuffer: Theme.rowHeight * 6
            model: {
                page.backend.levelsRevision
                return page.backend.openTracksAt(page.depth)
            }

            // A header that grows does it upwards, taking what's on screen with
            // it: the place from its top is kept instead.
            property real fromTop: 0
            onContentYChanged: if (moving) fromTop = contentY - originY
            onOriginYChanged: if (!moving) contentY = originY + fromTop

            header: Item {
                width: ListView.view ? ListView.view.width : 0
                height: about.implicitHeight
                ColumnLayout {
                    id: about
                    width: parent.width
                    spacing: 0

                    Section {
                        objectName: "artistFailed"
                        shown: page.artist !== null && page.artist.failed === true
                        BodyText {
                            Layout.margins: Theme.padding
                            text: page.artist !== null ? page.artist.errorText : ""
                            textFormat: Text.PlainText
                            color: Theme.inkSecondary
                        }
                        TextButton {
                            objectName: "artistRetry"
                            Layout.leftMargin: Theme.padding
                            text: qsTr("Try again")
                            onClicked: page.artist.retry()
                        }
                    }

                    Section {
                        id: description
                        objectName: "artistDescription"
                        property bool expanded: false
                        shown: page.artist !== null && page.artist.description !== undefined
                               && page.artist.description !== ""
                        BodyText {
                            id: descriptionText
                            Layout.leftMargin: Theme.padding
                            Layout.rightMargin: Theme.padding
                            Layout.topMargin: Theme.dp(12)
                            text: page.artist !== null && page.artist.description ? page.artist.description : ""
                            textFormat: Text.PlainText
                            color: Theme.inkSecondary
                            maximumLineCount: description.expanded ? 1000 : 4
                            elide: Text.ElideRight
                        }
                        Chip {
                            objectName: "artistMore"
                            Layout.leftMargin: Theme.padding
                            Layout.topMargin: Theme.dp(8)
                            visible: descriptionText.truncated || description.expanded
                            checkable: false
                            text: description.expanded ? qsTr("Show less") : qsTr("Show more")
                            onClicked: description.expanded = !description.expanded
                        }
                    }

                    Section {
                        id: links
                        readonly property string webUrl: page.artist !== null && page.artist.webUrl ? page.artist.webUrl : ""
                        shown: webUrl !== "" || (page.artist !== null && page.artist.linkCount > 0)
                        Flow {
                            Layout.fillWidth: true
                            Layout.leftMargin: Theme.padding
                            Layout.rightMargin: Theme.padding
                            Layout.topMargin: Theme.dp(12)
                            spacing: Theme.dp(8)
                            Repeater {
                                model: {
                                    page.backend.levelsRevision
                                    return page.backend.artistLinksAt(page.depth)
                                }
                                Chip {
                                    required property var model
                                    checkable: false
                                    text: model.kind === "official" ? qsTr("Official site") : model.title || ""
                                    readonly property string url: model.url || ""
                                    onClicked: if (url !== "") Qt.openUrlExternally(url)
                                }
                            }
                            Chip {
                                visible: links.webUrl !== ""
                                checkable: false
                                text: qsTr("Artist page")
                                onClicked: Qt.openUrlExternally(links.webUrl)
                            }
                        }
                    }

                    Section {
                        shown: page.artist !== null && page.artist.albumCount > 0
                        Heading { text: qsTr("Albums and singles") }
                        Shelf {
                            objectName: "artistAlbums"
                            model: {
                                page.backend.levelsRevision
                                return page.backend.artistAlbumsAt(page.depth)
                            }
                            delegate: Tile {
                                required property var model
                                objectName: "albumTile"
                                text: model.title || ""
                                caption: model.subtitle || ""
                                cover: model.coverUrl || ""
                                coverIcon: "album"
                                // Read ahead of the tap, as below: a replica's row
                                // has nothing of a role till it has been asked for.
                                readonly property string playlistId: model.playlistId || ""
                                onClicked: if (playlistId !== "") page.albumRequested(playlistId)
                            }
                        }
                    }

                    Section {
                        shown: page.artist !== null && page.artist.similarCount > 0
                        Heading { text: qsTr("Similar artists") }
                        Shelf {
                            objectName: "similarArtists"
                            implicitHeight: Theme.dp(160)
                            model: {
                                page.backend.levelsRevision
                                return page.backend.artistSimilarAt(page.depth)
                            }
                            delegate: Tile {
                                required property var model
                                round: true
                                text: model.name || ""
                                cover: model.coverUrl || ""
                                coverIcon: "person"
                                readonly property string artistId: model.artistId || ""
                                onClicked: if (artistId !== "") page.similarRequested(artistId)
                            }
                        }
                    }

                    Section {
                        shown: page.canPlay
                        Heading { text: qsTr("Popular tracks") }
                    }
                }
            }

            delegate: TrackRow {
                id: row
                required property var model
                title: model.title
                artist: model.artist
                durationMs: model.durationMs
                coverUrl: model.coverUrl
                isCurrent: model.isCurrent
                cached: model.cached
                downloadProgress: model.downloadProgress
                liked: model.liked
                disliked: model.disliked
                unavailable: model.unavailable
                playedAt: model.playedAt
                playing: page.nowPlaying && page.nowPlaying.playing === true
                showMenu: true
                onClicked: page.screen.playRow(row.index)
                onMenuRequested: {
                    page.backend.trackScreen.showOpenRowAt(page.depth, row.index)
                    page.trackMenuRequested()
                }
            }
        }
    }
}
