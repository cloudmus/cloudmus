import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Layouts

// One track in detail, and what can be done with it, from any list.
Sheet {
    id: sheet

    property QtObject backend
    // For the notification's permission, asked as a track is saved.
    property QtObject platform: null
    // To a page of the track's artist, or of its album.
    signal artistRequested(string artistId)
    signal albumRequested()
    readonly property QtObject track: backend ? backend.trackScreen : null
    // The list of playlists, in place of the actions.
    property bool choosingPlaylist: false
    // How far it has gone over to the playlists, 0 to 1: the actions go off
    // to the left as the playlists come from the right, and back.
    property real _depth: choosingPlaylist ? 1 : 0
    Behavior on _depth {
        enabled: sheet.opened
        NumberAnimation { duration: Theme.durationPage; easing.type: Easing.OutCubic }
    }
    onClosed: choosingPlaylist = false

    // Outlives the sheet, which closes as the question opens.
    ConfirmDialog {
        id: deleteConfirm
        objectName: "deleteTrackConfirm"
        onAccepted: sheet.track.deleteTrack()
    }

    component Action: ItemDelegate {
        id: action
        property string iconName
        property color tint: Theme.ink
        property bool keepsSheetOpen: false
        Layout.fillWidth: true
        implicitHeight: Theme.touch + Theme.dp(4)
        background: Rectangle {
            radius: Theme.radius
            color: action.down && ripple.flat ? Theme.surface300 : "transparent"
            Ripple {
                id: ripple
                radius: parent.radius
                pressed: action.pressed
                pressX: action.pressX
                pressY: action.pressY
                color: action.tint
            }
        }
        onClicked: if (!keepsSheetOpen) sheet.close()
        contentItem: RowLayout {
            spacing: Theme.dp(16)
            IconImage {
                source: "qrc:/icons/" + action.iconName + ".svg"
                sourceSize.width: Theme.dp(22)
                sourceSize.height: Theme.dp(22)
                color: action.tint
            }
            Text {
                Layout.fillWidth: true
                text: action.text
                color: Theme.ink
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontBody
                elide: Text.ElideRight
            }
        }
    }

    component Fact: RowLayout {
        property alias label: name.text
        property alias value: fact.text
        // A long one (a path) goes on over more lines, not cut off.
        property bool wraps: false
        // It leads somewhere.
        property bool link: false
        signal activated()
        visible: fact.text !== ""
        Layout.fillWidth: true
        Text {
            id: name
            Layout.alignment: Qt.AlignTop
            color: Theme.inkTertiary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSmall
        }
        Text {
            id: fact
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignRight
            color: parent.link ? Theme.accent : Theme.inkSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSmall
            AbstractButton {
                id: factButton
                anchors.right: parent.right
                anchors.rightMargin: -Theme.dp(8)
                anchors.verticalCenter: parent.verticalCenter
                width: Math.min(fact.width, fact.contentWidth) + Theme.dp(16)
                height: fact.height + Theme.dp(12)
                visible: fact.parent.link
                focusPolicy: Qt.NoFocus
                onClicked: fact.parent.activated()
                background: Item {
                    Ripple {
                        radius: Theme.radius
                        pressed: factButton.pressed
                        pressX: factButton.pressX
                        pressY: factButton.pressY
                        color: Theme.accent
                    }
                }
            }
            wrapMode: parent.wraps ? Text.WrapAtWordBoundaryOrAnywhere : Text.NoWrap
            maximumLineCount: parent.wraps ? 4 : 1
            elide: Text.ElideRight
        }
    }

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.dp(14)
        Cover {
            id: sheetCover
            objectName: "trackSheetCover"
            Layout.preferredWidth: Theme.dp(96)
            Layout.preferredHeight: Theme.dp(96)
            source: sheet.track ? sheet.track.coverUrl : ""
            seed: sheet.track ? sheet.track.seed : ""
            fallbackIcon: "music_note"
            // The one over the screen is this one, moved.
            opacity: sheetPicture.away ? 0 : 1
            // A picture of its own opens over the screen.
            TapHandler {
                enabled: sheetCover.source !== ""
                onTapped: {
                    sheet.track.requestLargeCover()
                    sheetPicture.open()
                }
            }
            FullScreenPicture {
                id: sheetPicture
                objectName: "trackSheetPicture"
                origin: sheetCover
                originRadius: sheetCover.radius
                zoomable: true
                picture: sheetCover.source
                largePicture: sheet.track && sheet.track.largeCoverUrl ? sheet.track.largeCoverUrl : ""
                captionLines: sheet.track ? sheet.track.captionLines : []
                // The sheet's own ways to the artist and the album; there's no page of a track:
                // the album it's on is the nearest.
                onCaptionClicked: (target) => {
                    const artists = sheet.track.artistChoices
                    if (target === "artist" && artists.length === 1)
                        sheet.artistRequested(artists[0].id)
                    else if (target !== "artist" && sheet.track.canOpenAlbum)
                        sheet.albumRequested()
                }
            }
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: Theme.dp(2)
            Text {
                Layout.fillWidth: true
                text: sheet.track ? sheet.track.title : ""
                color: Theme.ink
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontTitle
                font.weight: Font.Bold
                wrapMode: Text.Wrap
                maximumLineCount: 2
                elide: Text.ElideRight
            }
            Text {
                Layout.fillWidth: true
                text: sheet.track ? sheet.track.artist : ""
                color: Theme.inkSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontBody
                elide: Text.ElideRight
            }
            RowLayout {
                spacing: Theme.dp(6)
                IconImage {
                    visible: sheet.track && sheet.track.liked === true
                    source: "qrc:/icons/favorite.svg"
                    sourceSize.width: Theme.dp(16)
                    sourceSize.height: Theme.dp(16)
                    color: Theme.accent
                }
                IconImage {
                    visible: sheet.track && sheet.track.disliked === true
                    source: "qrc:/icons/heart_off.svg"
                    sourceSize.width: Theme.dp(16)
                    sourceSize.height: Theme.dp(16)
                    color: Theme.inkTertiary
                }
                Text {
                    visible: sheet.track && sheet.track.isExplicit === true
                    text: qsTr("Explicit")
                    color: Theme.inkTertiary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSmall
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        Layout.topMargin: Theme.dp(8)
        Layout.bottomMargin: Theme.dp(8)
        spacing: Theme.dp(2)
        Fact {
            objectName: "albumFact"
            label: qsTr("Album")
            value: sheet.track ? sheet.track.album : ""
            link: sheet.track !== null && sheet.track.canOpenAlbum === true
            onActivated: sheet.albumRequested()
        }
        Fact {
            label: qsTr("Duration")
            value: sheet.track && sheet.track.durationMs > 0 ? Theme.formatTime(sheet.track.durationMs) : ""
        }
        Fact { label: qsTr("Quality"); value: sheet.track ? sheet.track.quality : "" }
        Fact { label: qsTr("Source"); value: sheet.track ? sheet.track.sourceName : "" }
        Fact {
            objectName: "location"
            label: qsTr("Location")
            value: sheet.track ? sheet.track.location : ""
            wraps: true
        }
        Fact {
            label: qsTr("Last played")
            value: sheet.track && Theme.formatPlayedAt(sheet.track.lastPlayedAt) || qsTr("Never")
        }
    }

    // What can be done with it, or the playlists in its place: one page or
    // the other, as tall as the one being gone to.
    Item {
        id: pages
        Layout.fillWidth: true
        Layout.preferredHeight: (sheet.choosingPlaylist ? playlistPage : actionPage).implicitHeight
        // How far a page moves as it goes: the way it goes, not across.
        readonly property real shift: Theme.dp(48)

        ColumnLayout {
            id: actionPage
            width: parent.width
            spacing: 0
            // Out over the first half, in over the second.
            opacity: Math.max(0, 1 - sheet._depth * 2)
            x: -sheet._depth * pages.shift
            visible: opacity > 0
            enabled: !sheet.choosingPlaylist
            Action {
                visible: sheet.track && sheet.track.canPlay === true
                iconName: "play_arrow"
                text: qsTr("Play")
                onClicked: sheet.track.play()
            }
            Action {
                objectName: "playNext"
                visible: sheet.track && sheet.track.canPlayNext === true
                iconName: "playlist_play"
                text: qsTr("Play next")
                onClicked: sheet.track.playNext()
            }
            Action {
                objectName: "addToEnd"
                visible: sheet.track && sheet.track.canAddToEnd === true
                iconName: "playlist_add"
                text: qsTr("Add to the end")
                onClicked: sheet.track.addToQueue()
            }
            Action {
                objectName: "removeFromQueue"
                visible: sheet.track && sheet.track.canRemoveFromQueue === true
                iconName: "close"
                text: qsTr("Remove from queue")
                onClicked: sheet.track.removeFromQueue()
            }
            Action {
                visible: sheet.track && sheet.track.canEditPlaylists === true
                iconName: "playlist_add"
                text: qsTr("Playlists")
                // The playlists come in the actions' place.
                keepsSheetOpen: true
                onClicked: {
                    sheet.choosingPlaylist = true
                    sheet.track.loadPlaylists()
                }
            }
            Repeater {
                model: sheet.track && sheet.track.artistChoices ? sheet.track.artistChoices : []
                Action {
                    required property var modelData
                    objectName: "goToArtist"
                    iconName: "person"
                    text: sheet.track.artistChoices.length > 1 ? qsTr("Go to artist: %1").arg(modelData.name)
                                                               : qsTr("Go to artist")
                    onClicked: sheet.artistRequested(modelData.id)
                }
            }
            Action {
                objectName: "goToAlbum"
                visible: sheet.track && sheet.track.canOpenAlbum === true
                iconName: "album"
                text: qsTr("Go to album")
                onClicked: sheet.albumRequested()
            }
            Action {
                visible: sheet.track && sheet.track.canLike === true
                iconName: sheet.track && sheet.track.liked ? "favorite" : "favorite_border"
                tint: sheet.track && sheet.track.liked ? Theme.accent : Theme.ink
                text: sheet.track && sheet.track.liked ? qsTr("Unlike") : qsTr("Like")
                onClicked: sheet.track.toggleLiked()
            }
            Action {
                visible: sheet.track && sheet.track.canDislike === true
                iconName: sheet.track && sheet.track.disliked ? "heart_off" : "heart_off_outline"
                tint: sheet.track && sheet.track.disliked ? Theme.accent : Theme.ink
                text: sheet.track && sheet.track.disliked ? qsTr("Remove dislike") : qsTr("Dislike")
                onClicked: sheet.track.toggleDisliked()
            }
            Action {
                visible: sheet.track && sheet.track.canStartRadio === true
                iconName: "radio"
                text: qsTr("Start radio from this track")
                onClicked: sheet.track.startRadio(qsTr("Radio: %1").arg(sheet.track.title))
            }
            Action {
                visible: sheet.track && sheet.track.webUrl !== ""
                iconName: "open_in_new"
                text: qsTr("Open track page")
                onClicked: Links.open(sheet.track.webUrl)
            }
            Action {
                visible: sheet.track && sheet.track.canDownload === true
                iconName: "file_download"
                text: qsTr("Save to downloads")
                onClicked: {
                    sheet.track.download()
                    if (sheet.platform)
                        sheet.platform.requestNotificationPermission()
                }
            }
            Action {
                objectName: "deleteTrack"
                visible: sheet.track && sheet.track.canDelete === true
                iconName: "delete"
                tint: Theme.danger
                text: qsTr("Delete from the device")
                onClicked: deleteConfirm.ask(qsTr("Delete \"%1\"?").arg(sheet.track.title),
                    qsTr("Deleted files can't be brought back."), qsTr("Delete"))
            }
        }

        // The user's own playlists, which hold it or not.
        ColumnLayout {
            id: playlistPage
            width: parent.width
            spacing: 0
            opacity: Math.max(0, sheet._depth * 2 - 1)
            x: (1 - sheet._depth) * pages.shift
            visible: opacity > 0
            enabled: sheet.choosingPlaylist

            RowLayout {
                Layout.fillWidth: true
                Layout.bottomMargin: Theme.dp(4)
                spacing: Theme.dp(4)
                IconButton {
                    iconName: "arrow_back"
                    onClicked: sheet.choosingPlaylist = false
                }
                Text {
                    Layout.fillWidth: true
                    text: qsTr("Playlists")
                    color: Theme.ink
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.DemiBold
                    elide: Text.ElideRight
                }
            }
            CircularLoader {
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: Theme.dp(8)
                Layout.bottomMargin: Theme.dp(8)
                running: sheet.track && sheet.track.playlistsLoading === true
            }
            BodyText {
                visible: sheet.track && sheet.track.playlistsFailed === true
                text: qsTr("Couldn't load playlists")
            }
            Repeater {
                model: sheet.backend ? sheet.backend.trackPlaylists : null
                delegate: ItemDelegate {
                    id: choice
                    required property var playlistId
                    required property var title
                    required property var trackCount
                    required property var coverUrl
                    required property var coverIcon
                    required property var contains
                    required property var changing
                    readonly property bool busy: choice.changing === true
                    Layout.fillWidth: true
                    implicitHeight: Theme.dp(60)
                    topPadding: 0
                    bottomPadding: 0
                    leftPadding: Theme.dp(8)
                    rightPadding: Theme.dp(12)
                    // Not disabled while it changes: that would grey it out.
                    onClicked: if (!busy) sheet.track.setInPlaylist(choice.playlistId, choice.contains !== true)
                    background: Rectangle {
                        radius: Theme.radius
                        color: choice.down && choiceRipple.flat ? Theme.surface300 : "transparent"
                        Ripple {
                            id: choiceRipple
                            pressed: choice.pressed
                            pressX: choice.pressX
                            pressY: choice.pressY
                            radius: parent.radius
                        }
                    }
                    contentItem: RowLayout {
                        spacing: Theme.dp(12)
                        Cover {
                            Layout.preferredWidth: Theme.dp(44)
                            Layout.preferredHeight: Theme.dp(44)
                            radius: Theme.dp(8)
                            source: choice.coverUrl || ""
                            icon: choice.coverIcon || ""
                            seed: choice.title || ""
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: Theme.dp(2)
                            Text {
                                Layout.fillWidth: true
                                text: choice.title || ""
                                color: choice.contains === true ? Theme.accent : Theme.ink
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontBody
                                font.weight: Font.DemiBold
                                elide: Text.ElideRight
                                Behavior on color { ColorAnimation { duration: Theme.durationFast } }
                            }
                            Text {
                                Layout.fillWidth: true
                                visible: choice.trackCount > 0
                                text: choice.trackCount === 1 ? qsTr("1 track") : qsTr("%1 tracks").arg(choice.trackCount)
                                color: Theme.inkSecondary
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSmall
                                elide: Text.ElideRight
                            }
                        }
                        CheckMark {
                            checked: choice.contains === true
                            down: choice.down
                            busy: choice.busy
                        }
                    }
                }
            }
        }
    }
}
