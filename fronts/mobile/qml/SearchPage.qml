import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Layouts

// Search over the services at once (ViewModel::SearchScreen): artists and
// albums as shelves over the tracks, which are the list.
Page {
    id: page
    bottomPadding: Theme.pageInsetBottom

    property QtObject backend
    property QtObject platform
    property string initialQuery
    signal closeRequested()
    signal trackMenuRequested()
    signal artistRequested(int row)
    signal albumRequested(int row)

    readonly property QtObject search: backend.searchScreen
    readonly property QtObject nowPlaying: backend.nowPlaying
    readonly property bool wide: width > height * 1.1
    readonly property string searchState: search.state
    readonly property bool hasResults: search.artistCount + search.albumCount + search.trackCount > 0
    // Old results stay while the next are searched for.
    readonly property bool listShown: hasResults && (searchState === "results" || searchState === "searching")
    // Not every query's search names who failed: the last names stand while the
    // line folds away.
    property string failedNames: ""
    readonly property var failures: search.failures
    onFailuresChanged: if (failures.length > 0) failedNames = failures.join(", ")
    Component.onCompleted: {
        failedNames = failures.join(", ")
        if (initialQuery !== "") {
            searchFor(initialQuery)
        } else {
            field.restore(search.query)
            // Back from an artist or an album doesn't raise the keyboard: the page
            // stays as it was, and only a fresh one asks for the query.
            if (search.query === "")
                field.forceActiveFocus()
        }
    }

    function searchFor(query) {
        dismissKeyboard()
        field.restore(query)
        results.toTop()
        search.setQuery(query)
        search.submit()
    }

    // What's opened from here leaves the field without focus, so the way back
    // doesn't raise the keyboard.
    function dismissKeyboard() {
        Qt.inputMethod.hide()
        field.focus = false
    }

    // The path a track's source comes with, as the URL the others come as.
    function iconUrl(path) {
        return path ? "file://" + path.split("/").map(encodeURIComponent).join("/") : ""
    }

    background: Rectangle { color: Theme.surface0 }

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

    // What stands in place of the results: it rises into view as `shown` changes.
    component Hint: Item {
        id: hint
        property bool shown: false
        property string glyph: "search"
        property string text
        property alias retry: retryButton.visible
        signal retryRequested()
        property real presence: shown ? 1 : 0
        Behavior on presence {
            NumberAnimation { duration: Theme.durationPage; easing.type: Easing.OutCubic }
        }
        visible: presence > 0
        opacity: presence
        Column {
            anchors.centerIn: parent
            anchors.verticalCenterOffset: (1 - hint.presence) * Theme.dp(24)
            width: Math.min(parent.width - Theme.padding * 2, Theme.dp(360))
            spacing: Theme.spacing
            IconImage {
                anchors.horizontalCenter: parent.horizontalCenter
                source: "qrc:/icons/" + hint.glyph + ".svg"
                sourceSize: Qt.size(Theme.dp(56), Theme.dp(56))
                color: Theme.inkTertiary
                scale: 0.6 + 0.4 * hint.presence
            }
            Text {
                width: parent.width
                text: hint.text
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.WordWrap
                color: Theme.ink
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontBody
            }
            TextButton {
                id: retryButton
                visible: false
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("Try again")
                onClicked: hint.retryRequested()
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: Theme.barHeight
            color: Theme.surface100
            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: Theme.dp(4)
                anchors.rightMargin: Theme.dp(8)
                spacing: Theme.dp(4)
                IconButton {
                    objectName: "searchBack"
                    iconName: "arrow_back"
                    onClicked: {
                        page.dismissKeyboard()
                        page.closeRequested()
                    }
                }
                FilterField {
                    id: field
                    objectName: "searchField"
                    Layout.fillWidth: true
                    // A field of a line on a screen of 2.4:1 is a strip.
                    Layout.maximumWidth: page.wide ? Theme.dp(640) : -1
                    Layout.preferredHeight: parent.height - Theme.dp(16)
                    placeholderText: qsTr("Search artists, albums and tracks")
                    EnterKey.type: Qt.EnterKeySearch
                    // The query is the core's (it trims it, and answers late): the
                    // field takes it once, and after that only what's typed.
                    property bool restoring: false
                    function restore(query) {
                        restoring = true
                        text = query
                        cursorPosition = length
                        restoring = false
                    }
                    onTextChanged: {
                        if (restoring)
                            return
                        results.toTop()
                        page.search.setQuery(text)
                    }
                    onAccepted: {
                        page.search.submit()
                        page.dismissKeyboard()
                    }
                }
                // A search that goes on over results already shown.
                Item {
                    objectName: "searchBusy"
                    Layout.preferredWidth: page.search.searching ? Theme.dp(32) : 0
                    Layout.preferredHeight: Theme.dp(32)
                    clip: true
                    opacity: page.search.searching ? 1 : 0
                    Behavior on Layout.preferredWidth { NumberAnimation { duration: Theme.durationFast } }
                    Behavior on opacity { NumberAnimation { duration: Theme.durationFast } }
                    CircularLoader {
                        anchors.centerIn: parent
                        width: Theme.dp(22)
                        height: width
                        running: page.search.searching
                    }
                }
            }
        }

        Section {
            id: chips
            objectName: "searchChips"
            // For choosing among two or more services, whichever of them are on:
            // with one chip off the others stay, or it couldn't be turned on.
            shown: sourceList.count >= 2
            ListView {
                id: sourceList
                objectName: "searchSources"
                Layout.fillWidth: true
                Layout.topMargin: Theme.dp(8)
                Layout.bottomMargin: Theme.dp(8)
                implicitHeight: Theme.dp(40)
                orientation: ListView.Horizontal
                leftMargin: Theme.padding
                rightMargin: Theme.padding
                spacing: Theme.dp(8)
                boundsBehavior: Flickable.StopAtBounds
                maximumFlickVelocity: Theme.flickMaxVelocity
                flickDeceleration: Theme.flickDeceleration
                model: page.backend.searchSources
                delegate: Chip {
                    id: chip
                    required property var model
                    objectName: "sourceChip"
                    // Which it is, read ahead of the tap: a replica's row has
                    // nothing of a role till it has been asked for.
                    readonly property string sourceId: model.sourceId || ""
                    readonly property bool on: model.enabled === true
                    calm: true
                    // Always what the core says: it refuses to switch off the last.
                    checkable: false
                    checked: on
                    text: model.name || ""
                    iconSource: model.iconUrl || ""
                    onClicked: if (sourceId !== "") page.search.setSourceEnabled(sourceId, !on)
                }
            }
        }

        Section {
            objectName: "searchFailures"
            shown: page.hasResults && page.failures.length > 0
            Text {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.padding
                Layout.rightMargin: Theme.padding
                Layout.bottomMargin: Theme.dp(4)
                text: qsTr("No answer from %1").arg(page.failedNames)
                textFormat: Text.PlainText
                wrapMode: Text.WordWrap
                color: Theme.inkSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSmall
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true

            ScrollList {
                id: results
                objectName: "searchResults"
                anchors.fill: parent
                clip: true
                cacheBuffer: Theme.rowHeight * 6
                model: page.backend.searchTracks
                visible: opacity > 0
                opacity: page.listShown ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.durationPage } }
                pullRefreshEnabled: page.search !== null && page.search.query !== ""
                                    && page.searchState !== "noQuery" && page.searchState !== "noSources"
                refreshing: page.search !== null && page.search.searching === true
                onRefreshRequested: if (page.search) page.search.refresh()

                // A header that grows does it upwards, taking what's on screen
                // with it: the place from its top is kept instead (ArtistPage).
                property real fromTop: 0
                onContentYChanged: if (moving) fromTop = contentY - originY
                onOriginYChanged: if (!moving) contentY = originY + fromTop
                // A new query starts from the top; a late source or a chip
                // leaves where it is.
                function toTop() {
                    fromTop = 0
                    contentY = originY
                }
                // What's under the keyboard is looked at, not typed in.
                onDragStarted: page.dismissKeyboard()

                header: Item {
                    width: ListView.view ? ListView.view.width : 0
                    height: about.implicitHeight
                    ColumnLayout {
                        id: about
                        width: parent.width
                        spacing: 0

                        Section {
                            shown: page.search.artistCount > 0
                            Heading { text: qsTr("Artists") }
                            PictureShelf {
                                objectName: "searchArtists"
                                captions: false
                                model: page.backend.searchArtists
                                delegate: PictureTile {
                                    required property var model
                                    required property int index
                                    objectName: "artistTile"
                                    round: true
                                    text: model.name || ""
                                    cover: model.coverUrl || ""
                                    coverIcon: "person"
                                    sourceIcon: model.sourceIconUrl || ""
                                    // Read ahead of the tap, as ArtistPage's tiles do.
                                    readonly property string artistId: model.artistId || ""
                                    onClicked: if (artistId !== "") {
                                        page.dismissKeyboard()
                                        page.artistRequested(index)
                                    }
                                }
                            }
                        }

                        Section {
                            shown: page.search.albumCount > 0
                            Heading { text: qsTr("Albums") }
                            PictureShelf {
                                objectName: "searchAlbums"
                                model: page.backend.searchAlbums
                                delegate: PictureTile {
                                    required property var model
                                    required property int index
                                    objectName: "albumTile"
                                    text: model.title || ""
                                    caption: model.subtitle || ""
                                    cover: model.coverUrl || ""
                                    coverIcon: "album"
                                    sourceIcon: model.sourceIconUrl || ""
                                    readonly property string playlistId: model.playlistId || ""
                                    onClicked: if (playlistId !== "") {
                                        page.dismissKeyboard()
                                        page.albumRequested(index)
                                    }
                                }
                            }
                        }

                        Section {
                            shown: page.search.trackCount > 0
                            Heading { text: qsTr("Tracks") }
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
                    sourceIcon: page.iconUrl(model.sourceIconPath)
                    isVideo: model.isVideo === true
                    playing: page.nowPlaying && page.nowPlaying.playing === true
                    showMenu: true
                    onClicked: {
                        page.dismissKeyboard()
                        page.search.playRow(row.index)
                    }
                    onMenuRequested: {
                        page.backend.trackScreen.showSearchRow(row.index)
                        page.trackMenuRequested()
                    }
                }
            }

            Hint {
                objectName: "searchNoQuery"
                anchors.fill: parent
                shown: page.searchState === "noQuery"
                glyph: "search"
                text: qsTr("Enter a search term")
            }
            Hint {
                objectName: "searchNoSources"
                anchors.fill: parent
                shown: page.searchState === "noSources"
                glyph: "cloud_off"
                text: qsTr("Sign in to a service to search")
            }
            Hint {
                objectName: "searchFailed"
                anchors.fill: parent
                shown: page.searchState === "failed"
                glyph: "warning"
                text: qsTr("No answer from %1").arg(page.failedNames)
                retry: true
                onRetryRequested: page.search.retry()
            }
            NothingFound {
                objectName: "searchNothingFound"
                anchors.fill: parent
                shown: page.searchState === "empty"
            }
            // Nothing to show yet.
            Item {
                objectName: "searchLoader"
                anchors.fill: parent
                visible: opacity > 0
                opacity: page.searchState === "searching" && !page.hasResults ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.durationPage } }
                CircularLoader {
                    anchors.centerIn: parent
                    width: Theme.dp(40)
                    height: width
                    running: parent.visible
                }
            }
        }
    }
}
