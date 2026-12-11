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
    signal copyRequested(string text)
    signal searchEverywhereRequested(string query)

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
                ColumnLayout {
                    Layout.fillHeight: true
                    spacing: 0
                    IconButton {
                        objectName: "artistBack"
                        iconName: "arrow_back"
                        color: "#FFFFFF"
                        onClicked: page.closeRequested()
                    }
                    Item { Layout.fillHeight: true }
                    // Here the name and what's under it have the width.
                    IconButton {
                        objectName: "artistStar"
                        visible: page.artist !== null && page.artist.canSave === true
                        iconName: page.artist !== null && page.artist.isSaved === true ? "star" : "star_border"
                        color: "#FFFFFF"
                        onClicked: page.artist.toggleSaved()
                    }
                }
                Cover {
                    id: headerCover
                    objectName: "headerCover"
                    Layout.preferredWidth: Theme.dp(104)
                    Layout.preferredHeight: Theme.dp(104)
                    crop: true
                    // The one over the screen is this one, moved.
                    opacity: headerPicture.away ? 0 : 1
                    TapHandler {
                        enabled: headerCover.source !== ""
                        onTapped: {
                            page.artist.requestLargeCover()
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
                        largePicture: page.artist !== null && page.artist.largeCoverUrl ? page.artist.largeCoverUrl : ""
                        captionLines: page.artist !== null ? page.artist.captionLines : []
                    }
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
                        // The cover is round: along its edge.
                        CircularLoader {
                            anchors.fill: parent
                            running: page.loading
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
                        TapHandler { onLongPressed: page.copyRequested(page.name) }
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
                        maximumLineCount: 3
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

        // The filter, of all that's on the page.
        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Theme.barHeight
            color: Theme.surface100
            FilterField {
                id: filter
                objectName: "artistFilter"
                searchEverywhereEnabled: true
                onSearchEverywhereRequested: (query) => page.searchEverywhereRequested(query)
                anchors.fill: parent
                anchors.margins: Theme.dp(8)
                onTextChanged: {
                    if (page.artist === null)
                        return
                    list.fromTop = 0
                    page.artist.setFilter(text)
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
                        // Four lines of it.
                        readonly property real folded: descriptionMetrics.lineSpacing * 4
                        FontMetrics {
                            id: descriptionMetrics
                            font: descriptionText.font
                        }
                        shown: page.artist !== null && page.artist.description !== undefined
                               && page.artist.description !== ""
                        // Held, it can be selected and copied.
                        Item {
                            Layout.fillWidth: true
                            Layout.leftMargin: Theme.padding
                            Layout.rightMargin: Theme.padding
                            Layout.topMargin: Theme.dp(12)
                            implicitHeight: description.expanded ? descriptionText.implicitHeight
                                                                 : Math.min(descriptionText.implicitHeight, description.folded)
                            clip: true
                            TextEdit {
                                id: descriptionText
                                objectName: "artistDescriptionText"
                                width: parent.width
                                readOnly: true
                                // A finger drawn over it scrolls the page, which a
                                // text that selects by it wouldn't let happen: it
                                // takes to selecting once the finger has stayed, a
                                // moment before Android makes that a long press.
                                property bool holding: false
                                selectByMouse: Qt.platform.os !== "android" || holding || selectedText !== ""
                                // Kept as the menu to copy it comes; Main takes it
                                // back at a press elsewhere.
                                persistentSelection: true
                                TapHandler {
                                    longPressThreshold: 0.25
                                    onLongPressed: descriptionText.holding = true
                                    onPressedChanged: if (pressed) descriptionText.holding = false
                                }
                                text: page.artist !== null && page.artist.description ? page.artist.description : ""
                                textFormat: TextEdit.PlainText
                                wrapMode: TextEdit.Wrap
                                color: Theme.inkSecondary
                                selectionColor: Theme.accent
                                selectedTextColor: Theme.inkOnAccent
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontBody
                            }
                        }
                        Chip {
                            objectName: "artistMore"
                            Layout.leftMargin: Theme.padding
                            Layout.topMargin: Theme.dp(8)
                            visible: descriptionText.implicitHeight > description.folded + 1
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
                        PictureShelf {
                            objectName: "artistAlbums"
                            model: {
                                page.backend.levelsRevision
                                return page.backend.artistAlbumsAt(page.depth)
                            }
                            delegate: PictureTile {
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
                        PictureShelf {
                            objectName: "similarArtists"
                            captions: false
                            model: {
                                page.backend.levelsRevision
                                return page.backend.artistSimilarAt(page.depth)
                            }
                            delegate: PictureTile {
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
                        shown: page.artist !== null && page.artist.trackCount > 0
                        Heading { text: qsTr("Popular tracks") }
                    }
                }
            }

            NothingFound {
                objectName: "artistNothingFound"
                parent: list
                anchors.fill: parent
                shown: filter.text.trim() !== "" && list.count === 0 && page.artist !== null
                       && page.artist.albumCount === 0 && page.artist.similarCount === 0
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
