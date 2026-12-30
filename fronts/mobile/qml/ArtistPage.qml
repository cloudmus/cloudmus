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

    // Back shuts the filter first; true if it did (the page stays).
    function backInside() { return header.backInside() }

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
        CatalogHeader {
            id: header
            Layout.fillWidth: true
            wide: page.wide
            round: true
            seed: page.name
            title: page.name
            // Nothing while it loads.
            subtitle: page.artist !== null && !page.loading ? page.artist.facts : ""
            coverSource: page.artist !== null ? page.artist.coverUrl : ""
            coverIcon: "person"
            largeCoverSource: page.artist !== null && page.artist.largeCoverUrl ? page.artist.largeCoverUrl : ""
            captionLines: page.artist !== null ? page.artist.captionLines : []
            loading: page.loading
            canPlay: page.canPlay
            filterObjectName: "artistFilter"
            starObjectName: "artistStar"
            canStar: page.artist !== null && page.artist.canSave === true
            starred: page.artist !== null && page.artist.isSaved === true
            onStarClicked: page.artist.toggleSaved()
            onBackRequested: {
                if (!page.backInside())
                    page.closeRequested()
            }
            onPlayRequested: page.screen.playAll()
            onTitleHeld: page.copyRequested(page.name)
            onLargeCoverRequested: page.artist.requestLargeCover()
            onSearchEverywhereRequested: (query) => page.searchEverywhereRequested(query)
            // The filter is of all that's on the page.
            onFilterEdited: (text) => {
                if (page.artist === null)
                    return
                list.fromTop = 0
                page.artist.setFilter(text)
            }
        }

        ScrollList {
            id: list
            objectName: "artistTracks"
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            pullRefreshEnabled: page.artist !== null && page.name !== ""
            refreshing: page.artist !== null
                        && (page.artist.loading === true || (page.screen !== null && page.screen.loading === true))
            onRefreshRequested: if (page.artist) page.artist.refresh()
            cacheBuffer: Theme.rowHeight * 6
            model: {
                page.backend.levelsRevision
                return page.backend.openTracksAt(page.depth)
            }

            keepsPlace: true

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

                    AboutSections {
                        text: page.artist !== null && page.artist.description ? page.artist.description : ""
                        links: {
                            page.backend.levelsRevision
                            return page.backend.artistLinksAt(page.depth)
                        }
                        linkCount: page.artist !== null && page.artist.linkCount ? page.artist.linkCount : 0
                        artistPageUrl: page.artist !== null && page.artist.webUrl ? page.artist.webUrl : ""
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
                shown: header.filterField.text.trim() !== "" && list.count === 0 && page.artist !== null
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
