import QtQuick
import QtCore
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Layouts
import Cloudmus.Mobile

// The main screen: the active playlist and the track that plays. With width
// to spare (a head unit) both are in view, the track on the driver's side, and
// a button turns the screen over to the track: the list narrows to its covers,
// the source's bar folds into a button, the cover grows beside the rest. On a
// phone the list fills the screen over a mini player that grows into Now
// Playing (NowPlayingPage).
Page {
    id: page

    property QtObject backend
    property QtObject platform
    // Off under what's over the page, for a swipe there not to reach here.
    property bool gesturesEnabled: true
    // On a phone, how far Now Playing is up: 0 just the mini player (Main.qml).
    property real nowPlayingProgress: 0
    // The track's side of a head unit's screen goes on up under the status bar,
    // which is see-through.
    readonly property bool auraUnderStatusBar: wide
    readonly property bool auraSpansStatusBar: false
    signal speakersRequested()
    signal nowPlayingRequested()
    signal nowPlayingCloseRequested()
    // A finger moving it: where it'd be (0 .. 1); let go, at what speed upwards,
    // and whether it had been open when taken.
    signal nowPlayingDragged(real progress)
    signal nowPlayingDragEnded(real velocity, bool fromOpen)
    signal settingsRequested()
    signal powerSaverRequested()
    signal libraryRequested()
    signal downloadsRequested()
    // The menu's: check for an update now (Main.qml), the About page.
    signal aboutRequested()
    // The update pointed at beside the bar's other icons (UpdatePage).
    signal updateRequested()
    signal trackMenuRequested()
    // The playing track's artist tapped.
    signal artistRequested()
    signal albumRequested()
    signal copyRequested(string text)
    signal searchEverywhereRequested(string query)

    readonly property QtObject nowPlaying: backend.nowPlaying
    readonly property QtObject playlist: backend.playlist
    readonly property QtObject library: backend.library
    // Anything listed on the Downloads page: the way there, with how far it
    // has got. A head unit shows no notifications; this is all it has.
    readonly property QtObject downloads: backend.downloadsScreen
    readonly property bool hasDownloads: downloads !== null && downloads.jobCount > 0
    // What's seldom needed is in the list's menu (ListMenu): saving the playing
    // playlist, the Downloads page, Settings. Its button rings while anything
    // is being saved: a head unit shows no notifications.
    readonly property bool canSavePlaylist: backend.mainScreen !== null
        && backend.mainScreen.canDownloadPlaylist === true
    readonly property bool savingPlaylist: backend.mainScreen !== null
        && backend.mainScreen.playlistDownloading === true
    readonly property bool downloadsActive: downloads !== null && downloads.active === true
    readonly property real downloadsProgress: downloads !== null ? downloads.progress : -1
    function savePlaylist() {
        backend.mainScreen.downloadPlaylist()
        platform.requestNotificationPermission()
    }

    // A radio has nothing to shuffle: its new tracks are asked for here.
    readonly property bool canRestartRadio: playlist !== null
        && (playlist.isRadio === true || (nowPlaying !== null && nowPlaying.radio === true))
    readonly property bool restartingRadio: playlist !== null && playlist.startingRadio === true

    // A file picked on the device plays as one handed over by another app
    // does (MainActivity.openAudio()). Where the system has no file manager of
    // its own to hand them over, as on a head unit, it's the way to a track.
    readonly property bool canOpenFile: platform !== null && platform.android === true
    Settings {
        id: openFileSettings
        category: "ui"
        // Where the last one was picked.
        property string openFileFolder: ""
    }
    Loader {
        id: filePicker
        // A popup, not a part of the layout.
        visible: false
        active: false
        sourceComponent: PathPicker {
            objectName: "openFilePicker"
            platform: page.platform
            onPicked: (path) => {
                openFileSettings.openFileFolder = path.substring(0, path.lastIndexOf("/"))
                page.platform.openAudioFile(path)
            }
        }
    }
    function openFile() {
        filePicker.active = true
        filePicker.item.show("file", openFileSettings.openFileFolder, filePicker.item.audioExtensions)
    }

    component ListMenu: DropMenu {
        DropMenuItem {
            objectName: "restartRadioEntry"
            iconName: "refresh"
            available: page.canRestartRadio
            // Asked for already: not again until the new tracks are here.
            enabled: !page.restartingRadio
            text: qsTr("Reload wave")
            onTriggered: page.playlist.restartRadio()
        }
        DropMenuItem {
            objectName: "savePlaylistEntry"
            iconName: "file_download"
            available: page.canSavePlaylist && !page.savingPlaylist
            text: qsTr("Save playlist")
            onTriggered: page.savePlaylist()
        }
        DropMenuItem {
            objectName: "downloadsEntry"
            iconName: "file_download"
            available: page.hasDownloads
            text: qsTr("Downloads")
            onTriggered: page.downloadsRequested()
        }
        DropMenuItem {
            objectName: "openFileEntry"
            iconName: "folder"
            available: page.canOpenFile
            text: qsTr("Open file")
            onTriggered: page.openFile()
        }
        DropMenuItem {
            objectName: "settingsEntry"
            iconName: "tune"
            text: qsTr("Settings")
            onTriggered: page.settingsRequested()
        }
        DropMenuItem {
            objectName: "aboutEntry"
            iconName: "cloudmus"
            text: qsTr("About CloudMus")
            onTriggered: page.aboutRequested()
        }
    }
    readonly property bool wide: width > height * 1.1
    readonly property bool hasTrack: nowPlaying && nowPlaying.hasTrack === true
    // A phone's, at the bottom.
    readonly property bool _miniShown: !wide && hasTrack
    // As on the desktop: the track's, or with none playing the playlist's.
    readonly property string backgroundSeed: nowPlaying && nowPlaying.backgroundSeed ? nowPlaying.backgroundSeed
        : playlist && playlist.title ? playlist.title : ""

    // 0 the normal screen .. 1 the track's: everything that moves follows this.
    property real screenProgress: wide && ui.screenExpanded ? 1 : 0
    // Moving only when the user turns it: an app that starts with the screen
    // turned (or a phone turned on its side) shows it so at once, not unfolding.
    property bool _animatingScreen: false
    Behavior on screenProgress {
        enabled: page._animatingScreen
        NumberAnimation {
            duration: Theme.durationPage * 1.5
            easing.type: Easing.InOutCubic
            onRunningChanged: if (!running) page._animatingScreen = false
        }
    }

    // On a head unit, over to the track's screen (a phone has Now Playing for it).
    function showTrack() {
        if (!wide || ui.screenExpanded)
            return
        _animatingScreen = true
        ui.screenExpanded = true
    }

    // The track's screen has no room for it.
    onScreenProgressChanged: {
        if (screenProgress > 0) {
            filterOpen = false
            reorder.cancel()
        }
    }

    function _part(from, to) { return Math.max(0, Math.min(1, (screenProgress - from) / (to - from))) }
    // The bar folds first and the panel rises into the room it leaves.
    readonly property real _barFolded: _part(0, 0.6)
    readonly property real _panelRisen: _part(0.4, 1)
    // Shuffle, repeat and the track's menu, up in the source's row while the
    // list is open: the title below keeps its width.
    readonly property real _awayButtons: Theme.touch * (trackPanel.showMenu ? 3 : 2)

    readonly property real _heroMargin: Theme.dp(12)
    // Under the transport, more: a head unit's screen ends in its frame, and
    // buttons that low are awkward to reach. Not on a phone on its side, with no
    // height to spare.
    readonly property real _transportMargin: trackPanel.compact ? _heroMargin : Theme.padding * 1.5
    readonly property real _railWidth: Theme.touchLarge + _heroMargin * 2
    // A row's cover and its margins (TrackRow).
    readonly property real _coversWidth: Theme.dp(52) + Theme.dp(10) * 2
    readonly property real _listFullWidth: width * 0.5

    // The list's filter.
    property bool filterOpen: false
    onFilterOpenChanged: {
        if (filterOpen) {
            reorder.cancel()
            filterField.forceActiveFocus()
        } else {
            filterField.text = ""
            filterField.focus = false
        }
    }
    // The core outlives the page (Android closes the app, the music plays on)
    // and keeps the filter it was last given: it's told this page's each time
    // it's there, not only as it's typed.
    readonly property QtObject _filteredScreen: backend.ready ? backend.mainScreen : null
    on_FilteredScreenChanged: _sendFilter()
    function _sendFilter() {
        if (_filteredScreen)
            _filteredScreen.setFilter(filterField.text)
    }
    // A row under the finger by its grip (QueueReorder).
    readonly property bool reordering: reorder.dragging
    // Back or Escape puts it back where it was (Main.qml).
    function backInside() {
        if (!reorder.dragging)
            return false
        reorder.cancel()
        return true
    }

    // The playing track's row or, with nothing loaded, the saved one's; -1
    // with none in the list.
    readonly property int currentRow: backend.mainScreen && backend.mainScreen.currentRow !== undefined
                                      ? backend.mainScreen.currentRow : -1
    // Where it is in the list's view, and whether most of it is out of sight.
    readonly property real _currentTop: list.originY + currentRow * reorder.rowStep - list.contentY
    readonly property real _viewBottom: list.height - (_miniShown ? 0 : Theme.insetBottom)
    readonly property bool _currentAway: currentRow >= 0 && currentRow < list.count && _viewBottom > 0
        && Math.min(_currentTop + reorder.rowStep, _viewBottom) - Math.max(_currentTop, 0) < reorder.rowStep / 2

    // Playback goes on to another track: the list goes to it, unless a finger
    // has it, and then a finger may take it anywhere until the next one.
    property int _followRow: -1
    // Not while catching up with the player (the rows playing meanwhile come
    // one after another); then straight to the last.
    property bool _followAtOnce: false
    function _follow() {
        const row = _followRow
        if (page.backend.catchingUp === true) {
            _followAtOnce = true
            return
        }
        if (row < 0 || row >= list.count)
            return // its row may be yet to come
        const atOnce = _followAtOnce
        _followAtOnce = false
        _followRow = -1
        if (list.moving || reorder.dragging)
            return
        const item = list.itemAtIndex(row)
        // Clear of the edges, where rows dissolve.
        const margin = Math.min(Theme.rowHeight / 2, list.height / 4)
        if (item && item.y >= list.contentY + margin && item.y + item.height <= list.contentY + list.height - margin)
            return
        _scrollToRow(row, atOnce)
    }
    // The row brought to the middle.
    function _scrollToRow(row, atOnce) {
        following.stop()
        const from = list.contentY
        list.positionViewAtIndex(row, ListView.Center)
        if (atOnce)
            return
        following.to = list.contentY
        list.contentY = from
        following.start()
    }
    Connections {
        target: page.backend
        ignoreUnknownSignals: true
        function onCatchingUpChanged() { Qt.callLater(page._follow) }
    }
    NumberAnimation {
        id: following
        target: list
        property: "contentY"
        duration: Theme.durationPage * 1.5
        easing.type: Easing.InOutCubic
    }
    Connections {
        target: page.backend.mainScreen
        ignoreUnknownSignals: true
        function onPlayingRowChanged(row) {
            page._followRow = row
            Qt.callLater(page._follow)
        }
        function onMoveRefused(uid) { reorder.refuse(uid) }
    }

    // Another playlist has its own rows.
    Connections {
        target: page.playlist
        ignoreUnknownSignals: true
        function onTitleChanged() { page.filterOpen = false }
    }
    readonly property real _listWidth: _listFullWidth + (_coversWidth - _listFullWidth) * screenProgress

    background: Rectangle { color: Theme.surface0 }

    Settings {
        id: ui
        category: "ui"
        property bool screenExpanded: false
    }

    component SourceButton: AbstractButton {
        id: sourceButton
        implicitHeight: Theme.touchLarge
        focusPolicy: Qt.NoFocus
        enabled: page.library !== null
        onClicked: page.libraryRequested()
        background: Rectangle {
            radius: Theme.radius
            // No fill in the dark theme, where it only dims the background; the press still shows.
            color: sourceButton.down && ripple.flat ? Theme.surface300 : (Theme.dark ? "transparent" : Theme.surface200)
            Ripple {
                id: ripple
                pressed: sourceButton.pressed
                pressX: sourceButton.pressX
                pressY: sourceButton.pressY
                radius: parent.radius
            }
        }
        contentItem: RowLayout {
            spacing: Theme.dp(10)
            SourceLogo {
                Layout.leftMargin: Theme.dp(10)
                implicitWidth: Theme.dp(28)
                implicitHeight: Theme.dp(28)
                logo: page.library && page.library.activeSourceLogo ? page.library.activeSourceLogo : ""
                icon: page.library && page.library.activeSourceIcon ? page.library.activeSourceIcon : ""
            }
            ColumnLayout {
                Layout.fillWidth: true
                spacing: 0
                Text {
                    Layout.fillWidth: true
                    text: page.library && page.library.activeSourceName ? page.library.activeSourceName : "CloudMus"
                    color: Theme.ink
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontBody
                    font.weight: Font.Bold
                    elide: Text.ElideRight
                }
                Text {
                    Layout.fillWidth: true
                    visible: text !== ""
                    text: page.playlist && page.playlist.title ? page.playlist.title + " · " + page.playlist.count : ""
                    color: Theme.inkSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSmall
                    elide: Text.ElideRight
                }
            }
            IconImage {
                Layout.rightMargin: Theme.dp(6)
                visible: page.library !== null
                source: "qrc:/icons/expand_more.svg"
                sourceSize.width: Theme.dp(24)
                sourceSize.height: Theme.dp(24)
                color: Theme.inkSecondary
            }
        }
    }

    RowLayout {
        anchors.fill: parent
        anchors.bottomMargin: page._miniShown ? Theme.miniPlayerHeight : 0
        spacing: 0
        // Receding as Now Playing comes up, and neither drawn nor pressed under
        // it: Now Playing's background lets presses through.
        scale: 1 - 0.06 * page.nowPlayingProgress
        opacity: 1 - 0.6 * page.nowPlayingProgress
        visible: page.nowPlayingProgress < 1

        // The track, on a head unit, over the generated background.
        Item {
            id: hero
            visible: page.wide
            // A cover swiped this way stays on this side, over the list it'd show
            // what's behind it through.
            clip: true
            Layout.fillHeight: true
            Layout.preferredWidth: page.width - page._listWidth

            // Not inside: the hero clips, and this goes on up under the status bar.
            AuraBackground {
                id: heroAura
                objectName: "heroAura"
                parent: page
                z: -0.5
                x: 0
                y: -Theme.insetTop
                width: hero.width
                height: page.height + Theme.insetTop
                visible: hero.visible
                seed: page.backgroundSeed
                // One picture for both modes, stretched: it's soft enough not to
                // show, and generating it is what costs.
                artSize: Qt.size(page.width - page._coversWidth, page.height + Theme.insetTop)
            }
            TrackPanel {
                id: trackPanel
                objectName: "trackPanel"
                x: page._heroMargin + (page._railWidth - page._heroMargin) * page.screenProgress
                y: page._heroMargin + (sourceBar.height + Theme.dp(10)) * (1 - page._panelRisen)
                width: parent.width - x - page._heroMargin
                height: parent.height - y - page._transportMargin - Theme.insetBottom
                progress: page.screenProgress
                // A phone on its side.
                compact: page.height < Theme.dp(460)
                tightTimes: true
                // As large as it gets, beside the rest.
                coverMaxSide: (page.height - page._heroMargin * 2 - Theme.insetBottom) * 0.8
                // In the row with the source's button, at its right end, until
                // that folds away; then they go over to the title's row.
                modesElsewhere: 1 - page._barFolded
                modesAway: Qt.point(hero.width - page._heroMargin - page._awayButtons - x,
                                    page._heroMargin + (sourceBar.height - Theme.touch) / 2 - y)
                sideCoverShare: 1
                // With air around it; smaller on the track's screen, for the
                // title to have the room. The picture stays at the larger size.
                sideCoverHeightShare: 0.8 - 0.15 * page.screenProgress
                // Hidden on a phone, where a cover of this size would be decoded for nothing
                // at every change of track.
                nowPlaying: page.wide ? page.nowPlaying : null
                pulseSource: page.backend
                snowRect: Qt.rect(-x, -y, hero.width, page.height)
                playlist: page.playlist
                remote: page.backend.remoteControl
                overAura: true
                swipeEnabled: page.gesturesEnabled
                volumeOnCover: page.wide
                volumeSwipe: page.wide && page.gesturesEnabled
                platform: page.platform
                // The level shows over the whole screen and blurs what's under it,
                // the background and the track's title, position and buttons too.
                glassLayer: glassLayer
                glassBehind: [heroAura, hero]
                swipeSurface: hero
                onArtistRequested: page.artistRequested()
                onAlbumRequested: page.albumRequested()
                trackScreen: page.backend.trackScreen
                onCopyRequested: (text) => page.copyRequested(text)
                neighbors: page.backend.mainScreen
                playlistTitle: page.playlist && page.playlist.title ? page.playlist.title : ""
                preloadFractions: page.backend.mainScreen ? page.backend.mainScreen.preloadFractions : []
                showMenu: page.backend.trackScreen !== null
                onMenuRequested: {
                    page.backend.trackScreen.showPlaying()
                    page.trackMenuRequested()
                }
            }
            // The speakers' button: beside the track's buttons in the source's
            // row, in the corner on the track's screen, where those go down to
            // the title. On a low screen the title's row is right under that
            // corner, and it's beside the source's button instead.
            property real _speakersShare: heroSpeakers.allowed ? 1 : 0
            Behavior on _speakersShare { NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
            readonly property real _speakersRoom: Theme.touch * _speakersShare
            SpeakersButton {
                id: heroSpeakers
                objectName: "heroSpeakers"
                readonly property real _listX: hero.width - page._heroMargin - width - page._awayButtons
                readonly property real _trackX: trackPanel.compact ? heroGuests._splitX
                                                                   : hero.width - page._heroMargin - width
                x: _listX + (_trackX - _listX) * page.screenProgress
                y: page._heroMargin + (sourceBar.height - height) / 2
                remote: page.backend.remoteControl
                opacity: hero._speakersShare
                visible: opacity > 0
                enabled: allowed
                onClicked: page.speakersRequested()
            }
            property real _guestsFold: heroGuests.hasGuests ? 1 : 0
            Behavior on _guestsFold { NumberAnimation { duration: 200; easing.type: Easing.OutCubic } }
            SourceBar {
                id: sourceBar
                objectName: "sourceBar"
                x: page._heroMargin
                y: page._heroMargin
                fullWidth: hero.width - page._heroMargin * 2 - page._awayButtons - hero._speakersRoom - Theme.dp(8)
                folded: Math.max(page._barFolded, hero._guestsFold)
                library: page.library
                onClicked: page.libraryRequested()
            }
            // The list's menu, in the screen's left column when it's the track's.
            DownloadButton {
                id: railMenuButton
                objectName: "railMenu"
                x: page._heroMargin + (sourceBar.height - width) / 2
                y: parent.height - height - page._heroMargin + Theme.dp(16) * (1 - page._panelRisen)
                iconName: "more_vert"
                color: "#FFFFFF"
                ringColor: "#FFFFFF"
                downloading: page.downloadsActive
                progress: page.downloadsProgress
                opacity: page._panelRisen
                visible: opacity > 0
                onClicked: railMenu.open()
                // At the bottom of the screen: opens over the button.
                ListMenu { id: railMenu; objectName: "railDropMenu"; upwards: true }
            }
            RemoteGuestsStrip {
                id: heroGuests
                objectName: "heroRemoteGuests"
                readonly property real _splitX: page._heroMargin + sourceBar.height + Theme.dp(4)
                readonly property real _expandedX: hero.width - page._heroMargin - implicitWidth
                                                 - (trackPanel.compact ? 0 : hero._speakersRoom)
                x: _splitX + (_expandedX - _splitX) * page.screenProgress
                y: page._heroMargin + (sourceBar.height - _badgeSize) / 2 - _headroom
                // As in the source's row, the narrower place, in both modes: the
                // icons don't gather and part as the screen turns.
                maximumWidth: page.width - page._listFullWidth - page._heroMargin - _splitX
                              - page._awayButtons - Theme.touch * (heroSpeakers.allowed ? 1 : 0)
                hostVisible: page.wide && page.visible
                remote: page.backend.remoteControl
                bubbleParent: glassLayer
            }
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            // The bar over the list.
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: Theme.barHeight + Theme.dp(16)
                color: Theme.surface100
                clip: true
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: Theme.dp(8) * (1 - page.screenProgress)
                    // In the middle of the covers when there's only those.
                    anchors.rightMargin: Theme.dp(4) + ((page._coversWidth - Theme.touch) / 2 - Theme.dp(4)) * page.screenProgress
                    spacing: Theme.dp(8) * (1 - page.screenProgress)
                    // The filter, in the title's place. A phone's bar has the way
                    // to the sources there: on a phone it comes out under the bar.
                    Item {
                        id: filterInBar
                        visible: page.wide && page.filterOpen
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.dp(8)
                        implicitHeight: Theme.barHeight - Theme.dp(16)
                    }
                    SourceButton {
                        visible: !page.wide
                        Layout.fillWidth: true
                    }
                    // The playlist, and how many tracks right after its name.
                    Item {
                        objectName: "listTitleBlock"
                        visible: page.wide && !page.filterOpen
                        Layout.fillWidth: true
                        Layout.leftMargin: Theme.dp(8)
                        implicitHeight: listTitle.implicitHeight
                        opacity: Math.max(0, 1 - page.screenProgress * 2)
                        Text {
                            id: listTitle
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(implicitWidth, parent.width - listCount.implicitWidth - Theme.dp(8))
                            text: page.playlist ? page.playlist.title : ""
                            color: Theme.ink
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontTitle
                            font.weight: Font.Bold
                            elide: Text.ElideRight
                        }
                        Text {
                            id: listCount
                            objectName: "playlistCount"
                            x: listTitle.width + Theme.dp(8)
                            anchors.baseline: listTitle.baseline
                            visible: text !== ""
                            text: page.playlist && page.playlist.title && page.playlist.count !== undefined
                                  ? String(page.playlist.count) : ""
                            color: Theme.inkSecondary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontBody
                        }
                    }
                    // These indicators narrow away with their fading, as the filter and
                    // the menu do: at full width in the covers' column they'd push
                    // the screen's arrow out past the clip and take its taps.
                    OfflineBadge {
                        backend: page.backend
                        // Always: the text would take the whole bar on a head unit.
                        iconOnly: true
                        visible: screen !== null && screen.offline === true && opacity > 0
                        Layout.maximumWidth: implicitWidth * Math.max(0, 1 - page.screenProgress * 2)
                        opacity: Math.max(0, 1 - page.screenProgress * 2)
                    }
                    PowerSaverBadge {
                        iconOnly: true
                        visible: PowerSaver.active && opacity > 0
                        Layout.maximumWidth: implicitWidth * Math.max(0, 1 - page.screenProgress * 2)
                        opacity: Math.max(0, 1 - page.screenProgress * 2)
                        onClicked: page.powerSaverRequested()
                    }
                    // A new version is out: its page.
                    IconButton {
                        objectName: "updateAvailable"
                        visible: page.backend.updateScreen !== null && page.backend.updateScreen.available === true
                            && opacity > 0
                        Layout.maximumWidth: implicitWidth * Math.max(0, 1 - page.screenProgress * 2)
                        iconName: "upgrade"
                        color: Theme.accent
                        opacity: Math.max(0, 1 - page.screenProgress * 2)
                        onClicked: page.updateRequested()
                    }
                    // Settings says what it's about in full.
                    IconButton {
                        objectName: "spaceWarning"
                        visible: page.backend.mainScreen !== null && page.backend.mainScreen.spaceWarning !== ""
                            && opacity > 0
                        Layout.maximumWidth: implicitWidth * Math.max(0, 1 - page.screenProgress * 2)
                        iconName: "warning"
                        color: Theme.danger
                        opacity: Math.max(0, 1 - page.screenProgress * 2)
                        onClicked: page.settingsRequested()
                    }
                    IconButton {
                        objectName: "filterButton"
                        visible: page.backend.mainScreen !== null && opacity > 0
                        Layout.preferredWidth: Theme.touch * (1 - page.screenProgress)
                        iconName: page.filterOpen ? "close" : "search"
                        opacity: 1 - page.screenProgress
                        onClicked: page.filterOpen = !page.filterOpen
                    }
                    DownloadButton {
                        objectName: "listMenu"
                        // Narrows away as it moves to the left column.
                        Layout.preferredWidth: Theme.touch * (1 - page.screenProgress)
                        iconName: "more_vert"
                        color: Theme.ink
                        ringColor: Theme.accent
                        downloading: page.downloadsActive
                        progress: page.downloadsProgress
                        opacity: 1 - page.screenProgress
                        visible: opacity > 0
                        onClicked: listMenu.open()
                        ListMenu { id: listMenu }
                    }
                    IconButton {
                        objectName: "screenModeToggle"
                        visible: page.wide
                        iconName: "chevron_right"
                        rotation: 180 * page.screenProgress
                        onClicked: {
                            page._animatingScreen = true
                            ui.screenExpanded = !ui.screenExpanded
                        }
                    }
                }
            }

            Rectangle {
                id: filterUnderBar
                Layout.fillWidth: true
                implicitHeight: Theme.barHeight * filterHeight
                property real filterHeight: page.filterOpen && !page.wide ? 1 : 0
                Behavior on filterHeight { NumberAnimation { duration: Theme.durationFast; easing.type: Easing.OutCubic } }
                visible: implicitHeight > 0
                clip: true
                color: Theme.surface100
            }
            FilterField {
                id: filterField
                objectName: "mainFilter"
                searchEverywhereEnabled: true
                // The words go on to the search; the list is whole again.
                onSearchEverywhereRequested: (query) => {
                    page.filterOpen = false
                    page.searchEverywhereRequested(query)
                }
                parent: page.wide ? filterInBar : filterUnderBar
                visible: page.filterOpen
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: page.wide ? 0 : Theme.dp(8)
                height: Theme.barHeight - Theme.dp(16)
                onTextChanged: page._sendFilter()
            }

            // Going down to its covers it's only cut off: the list keeps its
            // width, and nothing in it is laid out anew each frame.
            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true

                ScrollList {
                    id: list
                    objectName: "mainList"
                    pullRefreshEnabled: page.playlist !== null && page.playlist.canRefresh === true
                                        && page.screenProgress < 0.5
                    refreshing: page.playlist !== null
                                && (page.playlist.loading === true || page.playlist.startingRadio === true)
                    onRefreshRequested: if (page.playlist) page.playlist.refresh()
                    onMovementStarted: {
                        following.stop()
                        page._followRow = -1
                    }
                    onCountChanged: if (page._followRow >= 0) Qt.callLater(page._follow)
                    width: page.wide ? page._listFullWidth : parent.width
                    height: parent.height
                    // With the mini player below, it's that keeps clear of the bar.
                    // And a long list goes on past the round button, for it not
                    // to cover the last row for good.
                    // Set later, not at once: scrolled to its end, the list lays
                    // itself out again for it, and its height changes in turn.
                    Binding on bottomMargin {
                        delayed: true
                        value: (page._miniShown ? 0 : Theme.insetBottom)
                            + (page.currentRow >= 0 && list.contentHeight > list.height
                               ? currentTrackButton.height + Theme.dp(24) : 0)
                    }
                    // Off under what's over the page: a swipe there is not the list's.
                    interactive: page.gesturesEnabled
                    model: page.backend.tracks
                    // On the list, not in its rows: a handler in a row keeps the
                    // list from taking a touch for a scroll (a tap comes of it).
                    AxisSwipe {
                        id: rowSwipe
                        objectName: "rowSwipe"
                        property Item row: null
                        function _rowAt(scenePress) {
                            const p = list.mapFromItem(null, scenePress.x, scenePress.y)
                            return list.itemAt(p.x + list.contentX, p.y + list.contentY)
                        }
                        allowed: page.gesturesEnabled && !reorder.busy
                        view: list
                        accepts: (way, scenePress) => {
                            const item = _rowAt(scenePress)
                            return !!item && item.grip === true && !item._leaving
                        }
                        onBegan: {
                            row = _rowAt(scenePress)
                            if (row)
                                row.swipeBegan()
                        }
                        onMoved: (distance) => { if (row) row.swipeX = distance }
                        onReleased: (velocity) => {
                            if (row)
                                row.swipeReleased(velocity)
                            row = null
                        }
                    }
                    // The rows below close up over a removed one.
                    removeDisplaced: Transition {
                        NumberAnimation { property: "y"; duration: SwipeOut.settleMs; easing.type: Easing.OutCubic }
                    }
                    delegate: TrackRow {
                        id: trackRow
                        required property var uid
                        required property var played
                        required property var editable
                        dimmed: played === true
                        gripSpace: uid > 0 && filterField.text === ""
                        // Not on the list narrowed to its covers.
                        grip: gripSpace && editable === true && page.screenProgress === 0
                        opacity: reorder.hides(index) ? 0 : 1
                        // Swiped sideways, a row goes out of the queue: it
                        // follows the finger, and let go far enough or thrown
                        // (SwipeOut) it leaves; else it comes back.
                        property real swipeX: 0
                        property bool _leaving: false
                        transform: [
                            Translate {
                                y: reorder.shiftOf(trackRow.index)
                                Behavior on y {
                                    enabled: reorder.animating
                                    NumberAnimation { duration: 160; easing.type: Easing.OutCubic }
                                }
                            },
                            Translate { x: trackRow.swipeX }
                        ]
                        // Called by the list's swipe (rowSwipe), whose row it is.
                        function swipeReleased(velocity) {
                            if (SwipeOut.leaves(swipeX, width, velocity, Theme.scale)) {
                                _leaving = true
                                leaveAnimation.to = (swipeX < 0 ? -1 : 1) * width
                                leaveAnimation.start()
                            } else {
                                backAnimation.start()
                            }
                        }
                        function swipeBegan() { backAnimation.stop() }
                        NumberAnimation {
                            id: backAnimation
                            target: trackRow
                            property: "swipeX"
                            to: 0
                            duration: SwipeOut.settleMs
                            easing.type: Easing.OutCubic
                        }
                        NumberAnimation {
                            id: leaveAnimation
                            target: trackRow
                            property: "swipeX"
                            duration: SwipeOut.settleMs
                            easing.type: Easing.OutCubic
                            onFinished: {
                                if (page.backend.mainScreen)
                                    page.backend.mainScreen.removeEntry(trackRow.uid)
                                giveUp.restart()
                            }
                        }
                        // The row is gone from the list by itself; if it's
                        // still here, the queue kept it: it comes back.
                        Timer {
                            id: giveUp
                            interval: 2000
                            onTriggered: {
                                trackRow._leaving = false
                                backAnimation.start()
                            }
                        }
                        playing: page.nowPlaying && page.nowPlaying.playing === true
                        showMenu: page.backend.trackScreen !== null
                        layoutWidth: page.wide ? page._listFullWidth : 0
                        onClicked: {
                            if (page.backend.mainScreen)
                                page.backend.mainScreen.playRow(index)
                            else
                                page.playlist.playRow(index)
                        }
                        onMenuRequested: {
                            page.backend.trackScreen.showActiveRow(index)
                            page.trackMenuRequested()
                        }
                    }

                    // Nothing active yet: the way to the Library.
                    WelcomePanel {
                        objectName: "welcomePanel"
                        parent: list
                        anchors.fill: parent
                        // By the playlist's own rows: a filter that matches
                        // none of them leaves the list empty too.
                        visible: list.count === 0 && !(page.playlist && page.playlist.count > 0)
                                 && page.library !== null && page.screenProgress < 0.5
                        backend: page.backend
                        onLibraryRequested: page.libraryRequested()
                    }
                    NothingFound {
                        objectName: "nothingFound"
                        parent: list
                        anchors.fill: parent
                        shown: list.count === 0 && filterField.text.trim() !== ""
                               && !!page.playlist && page.playlist.count > 0
                    }
                }
                QueueReorder {
                    id: reorder
                    objectName: "queueReorder"
                    list: list
                    width: list.width
                    height: list.height
                    bottomInset: page._miniShown ? 0 : Theme.insetBottom
                    onMoveRequested: (uid, beforeUid) => page.backend.mainScreen.moveEntry(uid, beforeUid)
                }
                // Over the list's bottom right corner; over the covers, in their
                // middle, when that's all there is of it.
                CurrentTrackButton {
                    id: currentTrackButton
                    objectName: "currentTrackButton"
                    width: Math.min(Theme.dp(48), page._coversWidth - Theme.dp(8))
                    x: parent.width - width - Theme.dp(16) * (1 - page.screenProgress)
                       - (page._coversWidth - width) / 2 * page.screenProgress
                    y: parent.height - height - Theme.dp(16) - (page._miniShown ? 0 : Theme.insetBottom)
                    shown: page._currentAway && !reorder.dragging
                    up: page._currentTop + reorder.rowStep / 2 < page._viewBottom / 2
                    onClicked: {
                        list.cancelFlick()
                        page._scrollToRow(page.currentRow, false)
                    }
                }
            }
        }
    }

    // Over the page's content, for what's frosted over it (TrackPanel's volume
    // level), apart from what it blurs.
    Item {
        id: glassLayer
        anchors.fill: parent
        z: 10
    }

    // Where a phone's player (NowPlayingPage, Main.qml) is when it's on this
    // page only: it goes with the page as others come over it.
    readonly property Item playerSlot: slot
    Item {
        id: slot
        anchors.fill: parent
    }
}
