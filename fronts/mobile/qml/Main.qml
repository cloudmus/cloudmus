import QtQuick
import QtQuick.Window
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtCore
import Cloudmus.Mobile

ApplicationWindow {
    id: window

    required property QtObject backend
    required property QtObject platform
    // Null in the tests that don't switch languages.
    property QtObject localizer: null

    width: 420
    height: 860
    visible: true
    title: "CloudMus"
    color: Theme.windowBackground

    // A new one goes last: for one the file doesn't have yet, Qt 6.7 writes the
    // defaults of those declared after it over what the user has set.
    Settings {
        id: uiSettings
        category: "ui"
        property real scale: -1
        // "auto": as the system has it; "light"; "dark".
        property string colorScheme: "auto"
        property string powerSaver: "auto"
        property int ambientFps: 5
        property real flickMaxVelocity: 20000
        property real flickDeceleration: 1000
        // Read by main() before the window exists (see applyRenderingSettings()).
        property string renderLoop: ""
        // Off: under a finger Qt otherwise merges touch moves into one per
        // frame out of step with the screen, and drags stutter (Pixel 7).
        property bool touchCompression: false
        property bool showFps: false
        property bool dynamicBlur: true
        // Links open in CloudMus Sign-in's browser even where the device has
        // one: the Developer page's way to see it.
        property bool ownBrowserOnly: false
        // A phone's mini player over every page, not just the main one.
        property bool miniPlayerEverywhere: true
        property bool holidayMood: true
        // The first launch's slides (OnboardingPage) have been through.
        property bool onboardingSeen: false
        // Developer tools in Settings: off until the version on the About
        // page is tapped five times; their own page turns them off again.
        property bool developerTools: false
    }

    Binding {
        target: Theme
        property: "dark"
        value: uiSettings.colorScheme === "auto" ? Qt.styleHints.colorScheme !== Qt.ColorScheme.Light
                                                 : uiSettings.colorScheme === "dark"
    }
    Binding { target: Theme; property: "holidayMood"; value: uiSettings.holidayMood }
    Binding { target: PowerSaver; property: "mode"; value: uiSettings.powerSaver === "on" ? PowerSaver.On
        : uiSettings.powerSaver === "off" ? PowerSaver.Off : PowerSaver.Auto }
    Binding { target: PowerSaver; property: "fps"; value: Math.round(uiSettings.ambientFps) }
    Binding { target: PowerSaver; property: "systemSaving"; value: window.platform.systemPowerSave === true }
    Binding { target: PlaybackPosition; property: "source"; value: window.backend.nowPlaying }
    // Down, not to the nearest: rounded up it left a line of the window's color
    // between the status bar and the page. The bar's opaque over what's under it.
    Binding { target: Theme; property: "insetTop"; value: Math.floor(window.platform.insetTop / Screen.devicePixelRatio) }
    Binding { target: Theme; property: "insetBottom"; value: Math.round(window.platform.insetBottom / Screen.devicePixelRatio) }
    Binding { target: Theme; property: "insetKeyboard"; value: Math.round(window.platform.insetKeyboard / Screen.devicePixelRatio) }
    Binding { target: Theme; property: "insetLeft"; value: Math.round(window.platform.insetLeft / Screen.devicePixelRatio) }
    Binding { target: Theme; property: "insetRight"; value: Math.round(window.platform.insetRight / Screen.devicePixelRatio) }
    function applyAppearance() {
        window.platform.setAppearance(uiSettings.colorScheme, Theme.dark, Theme.surface100.toString(), Theme.windowBackground.toString())
    }
    Connections {
        target: Theme
        function onDarkChanged() { window.applyAppearance() }
    }
    Connections {
        target: uiSettings
        function onColorSchemeChanged() { window.applyAppearance() }
    }
    // The built-in browser is done signing in to a source: to the source,
    // wherever the pages are by now.
    Connections {
        target: window.platform
        ignoreUnknownSignals: true
        function onSignedInWithBrowser(request, result) {
            if (result !== "" && window.backend.library)
                window.backend.library.submitBrowserSignIn(request, result)
        }
    }
    // A link anywhere in the pages: in a browser, or the offer of one.
    Connections {
        target: Links
        function onRequested(url) {
            window.platform.openUrl(url, Theme.scale, Links.theme, uiSettings.ownBrowserOnly)
        }
    }
    Connections {
        target: window.platform
        ignoreUnknownSignals: true
        function onBrowserNeeded(url, reason) {
            browserOffer.ownOnly = uiSettings.ownBrowserOnly
            browserOffer.show(url, reason)
        }
    }
    BrowserOffer {
        id: browserOffer
        objectName: "browserOffer"
        platform: window.platform
        helper: window.backend.signInHelper
    }
    // A source's Device music was switched on: the system asks once, right
    // then. Settings keeps a row for asking again.
    Connections {
        target: window.backend.settingsScreen
        ignoreUnknownSignals: true
        function onMediaPermissionNeededChanged() {
            if (window.backend.settingsScreen.mediaPermissionNeeded === true)
                window.platform.requestMusicPermission()
        }
        function onMediaDeleteConsentNeeded(uris) { window.platform.requestMediaDelete(uris) }
    }
    // A USB drive was plugged in that can't be read: said once for each time,
    // with the way out if there is one. It closes by itself when the reason's gone.
    Connections {
        target: window.backend.settingsScreen
        ignoreUnknownSignals: true
        function onBlockedVolumeChanged() {
            const screen = window.backend.settingsScreen
            if (screen.blockedVolume === "")
                blockedVolumeDialog.close()
            else if (!blockedVolumeDialog.opened)
                blockedVolumeDialog.open()
        }
    }
    ConfirmDialog {
        id: blockedVolumeDialog
        objectName: "blockedVolumeDialog"
        readonly property QtObject screen: window.backend.settingsScreen
        readonly property bool permission: screen !== null && screen.blockedVolumeReason === "permission"
        // Kept as it fades out, when the reason has already gone.
        property string driveName: ""
        readonly property string _name: screen !== null ? screen.blockedVolume : ""
        on_NameChanged: if (_name !== "") driveName = _name
        danger: false
        heading: qsTr("Drive found: %1").arg(driveName)
        text: permission
            ? qsTr("Allow CloudMus to access the storage to listen to the music on it. On some head units this opens the app's page in the system settings: choose Permissions, then Storage.")
            : qsTr("This system doesn't let apps read USB drives, so the music on it can't be played here.")
        actionText: permission ? qsTr("Allow access") : ""
        cancelText: permission ? "" : qsTr("OK")
        onAccepted: window.platform.requestMusicPermission()
    }
    Binding { target: Theme; property: "catchingUp"; value: window.backend.catchingUp === true }
    Binding { target: Theme; property: "dynamicBlur"; value: uiSettings.dynamicBlur }
    Binding { target: Theme; property: "flickMaxVelocityBase"; value: uiSettings.flickMaxVelocity }
    Binding { target: Theme; property: "flickDecelerationBase"; value: uiSettings.flickDeceleration }

    Binding {
        target: Theme
        property: "scale"
        value: uiSettings.scale > 0 ? uiSettings.scale : Theme.autoScale(window.width, window.height)
    }

    // Stops the player for good and closes the app (on Android the playback
    // service ends too).
    function stopAndQuit() {
        if (backend.nowPlaying)
            backend.nowPlaying.stop()
        _quitting = true
        Qt.callLater(Qt.quit)
    }
    // Quitting closes the window too, and that's not Back.
    property bool _quitting: false

    // On Android a Back that nothing took closes the window. The stack only gets
    // it while it has the focus, which it hasn't as a menu fades out, or for good
    // if the menu's page went meanwhile: what there is to go back from, the window
    // goes back from here.
    property bool closeIsBack: Qt.platform.os === "android"
    onClosing: (close) => {
        console.info("the window closes: depth", stack.depth, "now playing", nowPlayingSheet.shown,
                     "focus", window.activeFocusItem)
        if (!closeIsBack || _quitting || !stack.canGoBack())
            return
        close.accepted = false
        stack.goBack()
        stack.forceActiveFocus()
    }

    FontLoader { source: "qrc:/fonts/Manrope-Regular.ttf" }
    FontLoader { source: "qrc:/fonts/Manrope-Medium.ttf" }
    FontLoader { source: "qrc:/fonts/Manrope-SemiBold.ttf" }
    FontLoader { source: "qrc:/fonts/Manrope-Bold.ttf" }

    // All that's under what comes over it, as one: a track's sheet is glass over it.
    Item {
        id: pages
        anchors.fill: parent
        // Settling into place as the start screen fades from over them.
        scale: 0.96 + 0.04 * (1 - startSplash.opacity)
    }

    // Under the status bar, which is see-through: a page with its own picture
    // (the generated background) draws it on up there itself, any other has the
    // bar's color. The icons turn light only where the picture is all of the bar's
    // width; on a head unit's main page it's just the track's side, and they stay
    // as the theme has them (black in the light theme: the lesser evil).
    readonly property bool statusOverAura: onboardingOpen || nowPlayingSheet.progress > 0.5
        || (stack.currentItem !== null && stack.currentItem.auraUnderStatusBar === true
            && stack.currentItem.auraSpansStatusBar === true)
    onStatusOverAuraChanged: platform.setStatusBarOverAura(statusOverAura)
    Rectangle {
        objectName: "statusFill"
        parent: pages
        z: -1
        width: parent.width
        height: Theme.insetTop
        color: Theme.surface100
    }

    // A press anywhere takes back what's selected in a text, as everywhere on
    // Android: Qt's own texts only do it for a press on themselves, and one
    // that's just for reading not even then.
    Item {
        parent: window.contentItem
        anchors.fill: parent
        z: 10000
        // Sees every press and keeps none.
        PointHandler {
            objectName: "deselecting"
            onActiveChanged: if (active) window.deselect(point.scenePosition)
        }
    }
    function deselect(at) {
        const item = window.activeFocusItem
        if (!item || item.deselect === undefined || !item.selectedText)
            return
        const inside = item.contains(item.mapFromItem(null, at.x, at.y))
        if (inside && item.readOnly !== true)
            return
        dropSelection(item)
    }
    function dropSelection(item) {
        if (!item || item.deselect === undefined || !item.selectedText)
            return
        item.deselect()
        if (item.readOnly === true)
            item.focus = false
    }

    // Copied: done with the selection, as Android's own texts are.
    Connections {
        target: window.platform
        ignoreUnknownSignals: true
        function onClipboardChanged() { Qt.callLater(window.dropSelection, window.activeFocusItem) }
    }

    StackView {
        id: stack
        parent: pages
        objectName: "stack"
        anchors.fill: parent
        // A bar on the side, on a phone on its side: only the bottom is drawn under.
        anchors.topMargin: Theme.insetTop
        anchors.leftMargin: Theme.insetLeft
        anchors.rightMargin: Theme.insetRight
        visible: startSplash.contentShown
        initialItem: mainPage

        // Opaque all the way: fading in, a page let the one below show through.
        pushEnter: Transition {
            NumberAnimation { property: "x"; from: stack.width; to: 0; duration: Theme.durationPage; easing.type: Easing.OutCubic }
        }
        pushExit: Transition {
            NumberAnimation { property: "scale"; from: 1; to: 0.94; duration: Theme.durationPage; easing.type: Easing.OutCubic }
            NumberAnimation { property: "opacity"; from: 1; to: 0.4; duration: Theme.durationPage }
        }
        popEnter: Transition {
            NumberAnimation { property: "scale"; from: 0.94; to: 1; duration: Theme.durationPage; easing.type: Easing.OutCubic }
            NumberAnimation { property: "opacity"; from: 0.4; to: 1; duration: Theme.durationPage }
        }
        popExit: Transition {
            NumberAnimation { property: "x"; from: 0; to: stack.width; duration: Theme.durationPage; easing.type: Easing.InCubic }
        }

        function open(component, properties) {
            push(component, Object.assign({ backend: window.backend, platform: window.platform }, properties))
        }
        function close() {
            if (depth > 1)
                pop()
        }

        function canGoBack() {
            return window.onboardingOpen || depth > 1 || nowPlayingSheet.shown || window.sheetShown
                || (currentItem !== null && currentItem.reordering === true)
        }
        function goBack() {
            if (onboarding.item)
                onboarding.item.close()
            else if (window.sheetShown)
                window.closeSheets()
            else if (nowPlayingSheet.shown)
                nowPlayingSheet.close()
            else if (!(currentItem && currentItem.backInside && currentItem.backInside()))
                close()
        }
        Keys.onBackPressed: (event) => {
            event.accepted = canGoBack()
            goBack()
        }
        Keys.onEscapePressed: goBack()
        focus: true
        // Receding as Now Playing comes up over a page that's not the main
        // one, which does so itself.
        readonly property real _recede: player.everywhere && depth > 1 ? nowPlayingSheet.progress : 0
        scale: 1 - 0.06 * _recede
        opacity: 1 - 0.6 * _recede
    }

    // A phone's player: the mini player at the bottom and Now Playing grown out
    // of it (NowPlayingPage). Over every page, staying put as they come and go;
    // or, set so, on the main page only, going with it.
    Item {
        id: playerLayer
        parent: pages
        // Over the stack whichever of the two got into `pages` first.
        z: 1
        anchors.fill: stack
        visible: stack.visible
        // Now Playing lets presses through: none reach the page it's over.
        MouseArea {
            anchors.fill: parent
            enabled: player.parent === playerLayer && nowPlayingSheet.progress >= 1
        }
    }
    property Item mainPageItem: null
    Binding { target: Theme; property: "miniPlayerOnPages"; value: player.everywhere && player.visible && stack.depth > 1 }
    // Not made on a head unit: its cover would be decoded for nothing at every
    // change of track.
    Loader {
        id: player
        readonly property bool everywhere: uiSettings.miniPlayerEverywhere
        parent: everywhere || !window.mainPageItem ? playerLayer : window.mainPageItem.playerSlot
        anchors.fill: parent
        active: nowPlayingSheet.narrow
        visible: active && (nowPlayingSheet.shown
            || (window.backend.nowPlaying !== null && window.backend.nowPlaying.hasTrack === true))
        sourceComponent: NowPlayingPage {
            objectName: "nowPlaying"
            backend: window.backend
            platform: window.platform
            progress: nowPlayingSheet.progress
            swipeEnabled: !window.sheetShown
            onOpenRequested: nowPlayingSheet.open()
            onCloseRequested: nowPlayingSheet.close()
            onTrackMenuRequested: trackSheet.open()
            onArtistRequested: window.openPlayingArtist()
            onAlbumRequested: window.openPlayingAlbum()
            onCopyRequested: (text) => window.copy(text)
            onSpeakersRequested: speakerSheet.open()
            onDragged: (share) => nowPlayingSheet.follow(share)
            onDragEnded: (velocity, fromOpen) => nowPlayingSheet.settleAfterDrag(velocity, fromOpen)
        }
    }

    Component {
        id: mainPage
        MainPage {
            objectName: "playlist"
            onSearchEverywhereRequested: (query) => window.openSearch(query)
            backend: window.backend
            gesturesEnabled: !window.sheetShown && !Popups.shown && !window.onboardingOpen
            platform: window.platform
            nowPlayingProgress: nowPlayingSheet.progress
            onNowPlayingRequested: nowPlayingSheet.open()
            onNowPlayingCloseRequested: nowPlayingSheet.close()
            onNowPlayingDragged: (share) => nowPlayingSheet.follow(share)
            onNowPlayingDragEnded: (velocity, fromOpen) => nowPlayingSheet.settleAfterDrag(velocity, fromOpen)
            onSettingsRequested: stack.open(settingsPage)
            onPowerSaverRequested: stack.open(batterySettingsPage)
            onDownloadsRequested: window.openDownloads()
            onUpdateRequested: window.openUpdate()
            onAboutRequested: stack.open(aboutPage)
            onLibraryRequested: window.openLibrary()
            onTrackMenuRequested: trackSheet.open()
            onArtistRequested: window.openPlayingArtist()
            onAlbumRequested: window.openPlayingAlbum()
            onCopyRequested: (text) => window.copy(text)
            onSpeakersRequested: speakerSheet.open()
            Component.onCompleted: window.mainPageItem = this
        }
    }
    function openLibrary() {
        if (window.backend.library)
            window.backend.library.selectActiveSource()
        stack.open(libraryPage)
    }
    Component {
        id: libraryPage
        LibraryPage {
            objectName: "library"
            onCloseRequested: stack.close()
            onSettingsRequested: stack.open(settingsPage)
            onPowerSaverRequested: stack.open(batterySettingsPage)
            onSourceSettingsRequested: {
                window.backend.sourceSettings.open(window.backend.library.currentSourceId)
                stack.open(sourceSettingsPage)
            }
            onPlaylistRequested: stack.open(playlistPage)
            onSavedArtistRequested: (artistId) => {
                window.backend.library.openSavedArtist(artistId)
                stack.open(artistPage, { depth: 0 })
            }
            onSavedAlbumRequested: (playlistId) => {
                window.backend.library.openSavedAlbum(playlistId)
                stack.open(playlistPage, { depth: 0 })
            }
            onDownloadsRequested: window.openDownloads()
            onSearchRequested: window.openSearch()
            onAboutRequested: stack.open(aboutPage)
        }
    }
    Component {
        id: playlistPage
        PlaylistPage {
            objectName: depth === 0 ? "playlistScreen" : "playlistScreen" + depth
            onSearchEverywhereRequested: (query) => window.openSearch(query)
            onCloseRequested: stack.close()
            onFolderRequested: (depth) => stack.open(playlistPage, { depth: depth })
            onCopyRequested: (text) => window.copy(text)
            onArtistRequested: (artistId) => {
                const at = window.catalogDepth()
                if (!window.backend.canOpen(at))
                    return
                window.backend.playlistScreens.openAlbumArtist(depth, artistId, at)
                stack.open(artistPage, { depth: at })
            }
            onTrackMenuRequested: trackSheet.open()
            onDownloadsRequested: window.openDownloads()
        }
    }
    Component {
        id: searchPage
        SearchPage {
            objectName: "searchPage"
            onCloseRequested: stack.close()
            onTrackMenuRequested: trackSheet.open()
            onArtistRequested: (row) => {
                const at = window.catalogDepth()
                if (!window.backend.canOpen(at))
                    return
                window.backend.searchScreen.openArtist(row, at)
                stack.open(artistPage, { depth: at })
            }
            onAlbumRequested: (row) => {
                const at = window.catalogDepth()
                if (!window.backend.canOpen(at))
                    return
                window.backend.searchScreen.openAlbum(row, at)
                stack.open(playlistPage, { depth: at })
            }
        }
    }
    // Once: from the Library, on top of where the user is; from a list's
    // filter with its text. A search page already in the stack is gone back
    // to, so that no page below shows a query that's no longer the core's.
    function openSearch(query) {
        const fromFilter = query !== undefined && query !== ""
        const open = stack.find((item) => item.objectName === "searchPage")
        if (open) {
            if (open !== stack.currentItem)
                stack.pop(open)
            if (fromFilter)
                open.searchFor(query)
            return
        }
        stack.open(searchPage, fromFilter ? { initialQuery: query } : {})
    }
    Component {
        id: artistPage
        ArtistPage {
            objectName: "artistPage" + depth
            onSearchEverywhereRequested: (query) => window.openSearch(query)
            onCloseRequested: stack.close()
            onTrackMenuRequested: trackSheet.open()
            onAlbumRequested: (albumId) => {
                const at = window.catalogDepth()
                if (!window.backend.canOpen(at))
                    return
                window.backend.playlistScreens.openArtistAlbum(depth, albumId, at)
                stack.open(playlistPage, { depth: at })
            }
            onCopyRequested: (text) => window.copy(text)
            onSimilarRequested: (artistId) => {
                const at = window.catalogDepth()
                if (!window.backend.canOpen(at))
                    return
                window.backend.playlistScreens.openSimilar(depth, artistId, at)
                stack.open(artistPage, { depth: at })
            }
        }
    }
    // Something held: on the clipboard, and said so.
    function copy(text) {
        window.platform.copyText(text)
        if (!window.platform.showsCopied)
            appToast.show(qsTr("Copied: %1").arg(text))
    }
    // The depth of the next page of a playlist or an artist: how many there are.
    function catalogDepth() {
        let pages = 0
        for (let i = 0; i < stack.depth; ++i) {
            const item = stack.get(i)
            if (item && item.catalogPage === true)
                ++pages
        }
        return pages
    }
    // To the artist or the album of the track the sheet has.
    function openTrackArtist(artistId) {
        const at = catalogDepth()
        if (!backend.canOpen(at))
            return
        backend.trackScreen.openArtist(at, artistId)
        trackSheet.close()
        nowPlayingSheet.close()
        stack.open(artistPage, { depth: at })
    }
    function openTrackAlbum() {
        const at = catalogDepth()
        if (!backend.canOpen(at))
            return
        backend.trackScreen.openAlbum(at)
        trackSheet.close()
        nowPlayingSheet.close()
        stack.open(playlistPage, { depth: at })
    }
    // The album of the playing track, if its source has one.
    function openPlayingAlbum() {
        backend.trackScreen.showPlaying()
        if (backend.trackScreen.canOpenAlbum)
            openTrackAlbum()
    }
    // The playing track's artist; of several, the sheet lists them.
    function openPlayingArtist() {
        const artists = backend.mainScreen.playingArtists
        backend.trackScreen.showPlaying()
        if (artists.length === 1)
            openTrackArtist(artists[0].id)
        else
            trackSheet.open()
    }
    // Now Playing's background, ready before it's asked for: drawing one takes a
    // moment, and it would come only once the page had risen. Kept current with
    // the track; a page that opens finds it in the cache. A head unit has the
    // background on screen all along.
    Image {
        objectName: "auraPreload"
        visible: false
        asynchronous: true
        readonly property var _now: window.backend.nowPlaying
        readonly property var _playlist: window.backend.playlist
        // As CrossfadeImage asks for it: the cache goes by that.
        sourceSize: Qt.size(Math.ceil(Math.round(window.width) / Screen.devicePixelRatio),
                            Math.ceil(Math.round(window.height) / Screen.devicePixelRatio))
        source: window.backend.ready && window.width <= window.height * 1.1
            ? Theme.auraUrl(_now && _now.backgroundSeed ? _now.backgroundSeed : _playlist ? _playlist.title : "",
                            Math.round(Theme.dp(45)))
            : ""
    }
    // How far Now Playing is up on a phone: 0 the mini player at the bottom of
    // the main screen .. 1 all of it (NowPlayingPage, on the main page). Kept
    // here, where Back and the status bar look at it; it follows the finger
    // both ways.
    Item {
        id: nowPlayingSheet
        objectName: "nowPlayingSheet"
        readonly property bool narrow: window.width <= window.height * 1.1

        // So that it stays right as the screen turns.
        property real progress: 0
        readonly property bool shown: progress > 0
        // Far enough, or thrown: the rest of the way. Otherwise back.
        readonly property real settleShare: 0.18
        readonly property real settleVelocity: Theme.dp(600)
        // A head unit or a phone on its side has the track on the main screen.
        onNarrowChanged: if (!narrow) { settling.stop(); progress = 0 }

        function open() {
            if (!narrow)
                return
            settling.to = 1
            settling.restart()
        }
        function close() {
            settling.to = 0
            settling.restart()
        }
        function follow(share) {
            settling.stop()
            progress = Math.max(0, Math.min(1, share))
        }
        function settleAfterPull(velocity) {
            if (progress > settleShare || velocity > settleVelocity)
                open()
            else
                close()
        }
        function settleAfterPush(velocity) {
            if (1 - progress > settleShare || velocity > settleVelocity)
                close()
            else
                open()
        }
        // Up a finger's drag, at that speed upwards, from where it was taken.
        function settleAfterDrag(velocity, fromOpen) {
            if (fromOpen)
                settleAfterPush(-velocity)
            else
                settleAfterPull(velocity)
        }

        NumberAnimation {
            id: settling
            target: nowPlayingSheet
            property: "progress"
            duration: Theme.durationPage
            easing.type: Easing.OutCubic
        }
    }

    TrackSheet {
        id: trackSheet
        objectName: "trackSheet"
        onArtistRequested: (artistId) => window.openTrackArtist(artistId)
        onAlbumRequested: window.openTrackAlbum()
        behind: pages
        backend: window.backend
        platform: window.platform
    }
    SpeakerSheet {
        id: speakerSheet
        objectName: "speakerSheet"
        behind: pages
        remote: window.backend.remoteControl
        platform: window.platform
        onSettingsRequested: window.openRemoteSettings()
    }
    readonly property bool sheetShown: trackSheet.visible || speakerSheet.visible
    function closeSheets() {
        trackSheet.close()
        speakerSheet.close()
    }
    // What the app has to tell the user, over everything.
    ToastStack {
        id: appToast
        anchors.fill: parent
        objectName: "appToast"
        parent: Overlay.overlay
        platform: window.platform
        z: 1000
    }
    Connections {
        target: window.backend
        ignoreUnknownSignals: true
        // ViewModel::Messages::Kind: 2 is Error.
        function onMessage(kind, text, details) { appToast.show(text, kind === 2, details) }
    }
    // The services are checked every 30 seconds — only while the app is seen,
    // or plays (ViewModel::ConnectionStatus): the core may be in a service
    // of its own that can't tell.
    readonly property bool appShown: Qt.application.state === Qt.ApplicationActive
    function tellViewShown() {
        if (window.backend.ready)
            window.backend.mainScreen.setViewShown(window.appShown)
    }
    onAppShownChanged: tellViewShown()
    Connections {
        target: window.backend
        ignoreUnknownSignals: true
        function onReadyChanged() { window.tellViewShown() }
    }
    // A playlist started from the Library: on to the main screen.
    Connections {
        target: window.backend.library
        ignoreUnknownSignals: true
        function onActivated() {
            nowPlayingSheet.close()
            stack.pop(null)
        }
    }
    // Audio opened from another app: its track, with nothing over it — Now
    // Playing on a phone, the track's screen on a head unit. Once there's a
    // track to show: on a cold start the core comes up after the window.
    property bool _openedTrackPending: false
    readonly property bool _trackShowable: backend.ready && backend.nowPlaying !== null
        && backend.nowPlaying.hasTrack === true
    on_TrackShowableChanged: showOpenedTrack()
    function showOpenedTrack() {
        if (!_openedTrackPending || !_trackShowable)
            return
        _openedTrackPending = false
        closeSheets()
        stack.pop(null)
        stack.currentItem.showTrack()
        nowPlayingSheet.open()
    }
    Connections {
        target: window.platform
        ignoreUnknownSignals: true
        function onAudioOpened() {
            window._openedTrackPending = true
            window.showOpenedTrack()
        }
    }
    // The Downloads page, from the main screen's indicator, Settings, or the
    // notification: on top of where the user is, once.
    function openDownloads() {
        closeSheets()
        nowPlayingSheet.close()
        if (stack.currentItem && stack.currentItem.objectName === "downloadsPage")
            return
        stack.open(downloadsPage)
    }
    Connections {
        target: window.platform
        ignoreUnknownSignals: true
        function onDownloadsOpened() {
            if (window.backend.ready)
                window.openDownloads()
            else
                window._downloadsPending = true
        }
    }
    // Tapped before the core was reachable (a cold start from the notification).
    property bool _downloadsPending: false
    Connections {
        target: window.backend
        function onReadyChanged() {
            if (window.backend.ready && window._downloadsPending) {
                window._downloadsPending = false
                window.openDownloads()
            }
        }
    }
    // Updates of the app (ViewModel::UpdateScreen): checked a while after the
    // core is up — with the store the app came from, if any (Platform's
    // updateChannel). One found is pointed at on the main page; asked for (the
    // About page), or downloaded and waiting to be installed, its page opens.
    readonly property QtObject updates: backend.ready ? backend.updateScreen : null
    property bool _updatesScheduled: false
    function _scheduleUpdateCheck() {
        if (_updatesScheduled || updates === null)
            return
        _updatesScheduled = true
        updateCheckTimer.start()
    }
    onUpdatesChanged: _scheduleUpdateCheck()
    Timer {
        id: updateCheckTimer
        interval: 20000
        onTriggered: window.checkForUpdates(false)
    }
    function checkForUpdates(manual) {
        if (updates === null)
            return
        const channel = platform.updateChannel
        if (channel === "play" || channel === "rustore")
            platform.checkStoreUpdate(manual)
        else if (manual)
            updates.check()
        else
            updates.checkAutomatically()
    }
    function openUpdate() {
        if (updates === null)
            return
        // One at a time: this comes when What's New is gone (and the stack
        // has settled, which takes no push while a pop is under way).
        if (_whatsNewUp || stack.busy) {
            _updateWaiting = true
            return
        }
        updates.reopen()
        closeSheets()
        nowPlayingSheet.close()
        if (stack.currentItem && stack.currentItem.objectName === "updatePage")
            return
        stack.open(updatePage)
    }
    Connections {
        target: window.updates
        ignoreUnknownSignals: true
        // A check asked for found nothing new, or failed: a toast says so,
        // unless the About page is there to.
        function onCheckingChanged() {
            const updates = window.updates
            if (updates.checking || updates.checkHeading === ""
                    || (stack.currentItem && stack.currentItem.objectName === "aboutPage"))
                return
            appToast.show(updates.checkHeading, updates.checkFailed === true, updates.checkDetail,
                          updates.checkFailed !== true)
            updates.clearCheck()
        }
        function onOffered(manual) {
            if (manual)
                window.openUpdate()
        }
        // Downloaded while its page was left: back to it, to install.
        function onStepChanged() {
            if (window.updates.step === 3)
                window.openUpdate()
        }
    }
    Connections {
        target: window.platform
        ignoreUnknownSignals: true
        function onStoreUpdateChecked(versionCode, error, manual) {
            if (window.updates === null)
                return
            if (versionCode > 0)
                window.updates.offerStoreVersion(versionCode, manual)
            else
                window.updates.reportStoreCheck(error, manual)
        }
        function onUpdateInstallFinished(cancelled, error) {
            if (window.updates === null)
                return
            if (cancelled)
                window.updates.installCancelled()
            else
                window.updates.installFailed(error)
        }
        function onStoreUpdateEnded(cancelled, error) {
            if (window.updates === null)
                return
            if (cancelled)
                window.updates.installCancelled()
            else
                window.updates.installFailed(error)
        }
    }
    Component {
        id: updatePage
        UpdatePage {
            objectName: "updatePage"
            onCloseRequested: stack.close()
        }
    }

    // What's New (ViewModel::HighlightsScreen): the core opens it, once after
    // an update (asked for once a launch, when the app is in front) or from
    // the About page, and its page follows. It and the update offer are never on top
    // of each other: the one that's up first is finished, then the other comes.
    readonly property QtObject highlights: backend.ready ? backend.highlightsScreen : null
    property bool _highlightsAsked: false
    readonly property bool _highlightsAskable: highlights !== null && startSplash.contentShown
        && Qt.application.state === Qt.ApplicationActive
    on_HighlightsAskableChanged: {
        if (!_highlightsAsked && _highlightsAskable) {
            _highlightsAsked = true
            // Not _onboardingDue: it may be behind, being told of the same
            // changes as this.
            highlights.showAfterUpdate(_introducedThisLaunch || !uiSettings.onboardingSeen)
        }
    }
    readonly property bool _whatsNewWanted: highlights !== null && highlights.open === true
    readonly property bool _whatsNewUp: stack.currentItem !== null && stack.currentItem.objectName === "whatsNewPage"
    // Opened by the core, its page not shown yet; an update's page asked for meanwhile.
    property bool _whatsNewPending: false
    property bool _updateWaiting: false
    on_WhatsNewWantedChanged: {
        _whatsNewPending = _whatsNewWanted
        if (!_whatsNewWanted && _whatsNewUp)
            stack.close()
        _showWhatsNew()
    }
    function _showWhatsNew() {
        if (!_whatsNewPending || stack.busy || (stack.currentItem && stack.currentItem.objectName === "updatePage"))
            return
        _whatsNewPending = false
        trackSheet.close()
        nowPlayingSheet.close()
        stack.open(whatsNewPage)
    }
    // Whichever is waiting comes once the stack has settled (it takes no push
    // while a pop is under way).
    Connections {
        target: stack
        function onBusyChanged() {
            if (stack.busy)
                return
            window._showWhatsNew()
            if (window._updateWaiting && !window._whatsNewUp) {
                window._updateWaiting = false
                window.openUpdate()
            }
        }
    }
    Component {
        id: whatsNewPage
        WhatsNewPage {
            objectName: "whatsNewPage"
            onCloseRequested: stack.close()
        }
    }

    Component {
        id: downloadsPage
        DownloadsPage {
            objectName: "downloadsPage"
            onCloseRequested: stack.close()
        }
    }
    Component {
        id: settingsPage
        SettingsPage {
            objectName: "settings"
            ui: uiSettings
            onCloseRequested: stack.close()
            onInterfaceRequested: stack.open(interfaceSettingsPage)
            onPlaybackRequested: stack.open(playbackSettingsPage)
            onSavingRequested: stack.open(savingSettingsPage)
            onCachingRequested: stack.open(cachingSettingsPage)
            onNetworkRequested: stack.open(networkSettingsPage)
            onRemoteRequested: stack.open(remoteSettingsPage)
            onBatteryRequested: stack.open(batterySettingsPage)
            onPrivacyRequested: stack.open(privacySettingsPage)
            onDeveloperRequested: stack.open(developerPage)
            onSourceRequested: (sourceId) => {
                window.backend.sourceSettings.open(sourceId)
                stack.open(sourceSettingsPage)
            }
        }
    }
    Component {
        id: interfaceSettingsPage
        InterfaceSettingsPage {
            objectName: "interfaceSettings"
            ui: uiSettings
            localizer: window.localizer
            onCloseRequested: stack.close()
        }
    }
    Component {
        id: playbackSettingsPage
        PlaybackSettingsPage {
            objectName: "playbackSettings"
            onCloseRequested: stack.close()
        }
    }
    Component {
        id: savingSettingsPage
        SavingSettingsPage {
            objectName: "savingSettings"
            onCloseRequested: stack.close()
            onDownloadsRequested: window.openDownloads()
        }
    }
    Component {
        id: cachingSettingsPage
        CachingSettingsPage {
            objectName: "cachingSettings"
            onCloseRequested: stack.close()
        }
    }
    Component {
        id: networkSettingsPage
        NetworkSettingsPage {
            objectName: "networkSettings"
            onCloseRequested: stack.close()
            onProxyRequested: (proxy) => stack.open(proxyPage, proxy)
        }
    }
    function openRemoteSettings() {
        nowPlayingSheet.close()
        const open = stack.find((item) => item.objectName === "remoteSettings")
        if (!open)
            stack.open(remoteSettingsPage)
        else if (open !== stack.currentItem)
            stack.pop(open)
    }
    Component {
        id: remoteSettingsPage
        RemoteSettingsPage {
            objectName: "remoteSettings"
            onSpeakersRequested: speakerSheet.open()
            onCloseRequested: stack.close()
        }
    }
    Component {
        id: batterySettingsPage
        BatterySettingsPage {
            objectName: "batterySettings"
            ui: uiSettings
            onCloseRequested: stack.close()
        }
    }
    Component {
        id: privacySettingsPage
        PrivacySettingsPage {
            objectName: "privacySettings"
            onCloseRequested: stack.close()
        }
    }
    Component {
        id: sourceSettingsPage
        SourceSettingsPage {
            objectName: "sourceSettings"
            onCloseRequested: stack.close()
        }
    }
    Component {
        id: proxyPage
        ProxyPage {
            objectName: "proxy"
            onCloseRequested: stack.close()
        }
    }
    Component {
        id: developerPage
        DeveloperPage {
            objectName: "developer"
            ui: uiSettings
            onCloseRequested: stack.close()
            onLogRequested: stack.open(logPage)
            onStopRequested: window.stopAndQuit()
            onIntroRequested: window.onboardingOpen = true
            onCheckForUpdatesRequested: window.checkForUpdates(true)
            onHideRequested: {
                uiSettings.developerTools = false
                stack.close()
            }
        }
    }
    Component {
        id: aboutPage
        AboutPage {
            objectName: "aboutPage"
            onCloseRequested: stack.close()
            onCheckForUpdatesRequested: window.checkForUpdates(true)
            onUpdateRequested: window.openUpdate()
            onWhatsNewRequested: window.highlights.show()
            onIntroRequested: window.onboardingOpen = true
            onDeveloperToolsRequested: {
                appToast.show(uiSettings.developerTools ? qsTr("Developer tools are already on: Settings → App")
                                                        : qsTr("Developer tools are on: Settings → App"),
                              false, undefined, true)
                uiSettings.developerTools = true
            }
        }
    }
    Component {
        id: logPage
        LogPage {
            objectName: "log"
            onCloseRequested: stack.close()
        }
    }

    // The first launch's slides, as the start screen starts to fade: they're
    // there at once, under it, with no fade of their own for the pages to show
    // through. Or asked for again from the About page. Over the pages
    // and the player, whose swipes are off meanwhile.
    property bool onboardingOpen: false
    property bool _onboardingAtLaunch: false
    readonly property bool _onboardingDue: !uiSettings.onboardingSeen && backend.ready && startSplash.contentShown
    // The introduction opened by itself in this launch: What's New has no
    // release to catch up on (_highlightsAskable).
    property bool _introducedThisLaunch: false
    on_OnboardingDueChanged: if (_onboardingDue) { _onboardingAtLaunch = true; _introducedThisLaunch = true; onboardingOpen = true }
    Loader {
        id: onboarding
        anchors.fill: parent
        z: 500
        active: window.onboardingOpen
        sourceComponent: OnboardingPage {
            objectName: "onboarding"
            fadeIn: !window._onboardingAtLaunch
            onLibraryRequested: {
                window.closeSheets()
                nowPlayingSheet.close()
                stack.pop(null)
                window.openLibrary()
            }
            onFinished: {
                uiSettings.onboardingSeen = true
                window._onboardingAtLaunch = false
                window.onboardingOpen = false
            }
        }
    }

    // While the core comes up (in the playback service on Android): over
    // the pages, taking over from Android's start screen.
    StartSplash {
        id: startSplash
        objectName: "startSplash"
        z: 1000
        platform: window.platform
        ready: window.backend.ready
        startingText: qsTr("Starting…")
        reconnectingText: qsTr("Reconnecting to the player…")
    }

    // Over everything, the sheets and menus too: they're in the window's overlay.
    FpsOverlay {
        parent: Overlay.overlay
        anchors.bottom: parent.bottom
        anchors.right: parent.right
        anchors.bottomMargin: Theme.insetBottom + Theme.dp(6)
        anchors.rightMargin: Theme.insetRight + Theme.dp(6)
        z: 10000
        visible: uiSettings.showFps
    }

    Component.onCompleted: {
        frameMark.enabled = true
        applyAppearance()
    }
    Connections {
        id: frameMark
        enabled: false
        target: window
        function onFrameSwapped() {
            frameMark.enabled = false
            window.platform.markFirstFrame(window)
        }
    }
}
