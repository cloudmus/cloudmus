import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts
import Cloudmus.Mobile

// What a user of the player sets. The tools for working on it are a page
// further, on DeveloperPage.
Page {
    id: page
    bottomPadding: Theme.pageInsetBottom

    property QtObject backend
    property QtObject platform
    // Main.qml's uiSettings.
    property QtObject ui
    // Ui::Localizer: the language of the views.
    property QtObject localizer
    property bool focusPowerSaver: false
    signal closeRequested()
    signal developerRequested()
    signal downloadsRequested()
    // `proxy`: the row of the one to edit, null for a new one.
    signal sourceRequested(string sourceId)
    signal proxyRequested(var proxy)

    readonly property QtObject screen: backend.settingsScreen
    readonly property QtObject saving: backend.downloadsScreen

    background: Rectangle { color: Theme.surface0 }

    header: PageBar {
        title: qsTr("Settings")
        onBackRequested: page.closeRequested()
    }

    function revealPowerSaver() {
        if (!focusPowerSaver || StackView.status !== StackView.Active)
            return
        const top = batterySaver.mapToItem(settingsScroll.contentItem, 0, 0).y - Theme.padding
        settingsScroll.contentY = Math.max(0, Math.min(top,
            settingsScroll.contentHeight - settingsScroll.height))
        focusPowerSaver = false
    }
    // Wait for the page's layout and opening transition before placing the group.
    StackView.onStatusChanged: if (StackView.status === StackView.Active) Qt.callLater(revealPowerSaver)
    Component.onCompleted: {
        Qt.callLater(revealPowerSaver)
        // What the covers take on the disk is walked on demand; the page is
        // the demand.
        if (screen !== null)
            screen.refreshCachesUsage()
    }

    ScrollArea {
        id: settingsScroll
        objectName: "settingsScroll"
        anchors.fill: parent
        anchors.leftMargin: Theme.padding
        anchors.rightMargin: Theme.padding
        contentHeight: content.implicitHeight + Theme.padding * 2
        clip: true

        ColumnLayout {
            id: content
            y: Theme.padding
            width: parent.width
            spacing: Theme.settingsGroupGap

            SettingsCell {
                objectName: "spaceWarning"
                shown: warningText.text !== ""
                Text {
                    id: warningText
                    Layout.fillWidth: true
                    text: page.backend.mainScreen ? page.backend.mainScreen.spaceWarning : ""
                    wrapMode: Text.Wrap
                    color: Theme.danger
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontBody
                }
            }

            SettingsGroup {
                title: qsTr("Playback")
                SettingSwitch {
                    objectName: "autoplay"
                    title: qsTr("Play when the system starts")
                    checked: page.backend.settings ? page.backend.settings.autoplay : false
                    onToggled: (checked) => page.backend.settings.setAutoplay(checked)
                }
            }

            SettingsGroup {
                title: qsTr("Interface")
                SettingsCell {
                    SettingText { title: qsTr("Theme") }
                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.spacing
                        Repeater {
                            model: [{ t: qsTr("Auto"), v: "auto" }, { t: qsTr("Light"), v: "light" },
                                    { t: qsTr("Dark"), v: "dark" }]
                            Chip {
                                required property var modelData
                                objectName: "scheme_" + modelData.v
                                text: modelData.t
                                checked: page.ui.colorScheme === modelData.v
                                onClicked: {
                                    page.ui.colorScheme = modelData.v
                                    checked = Qt.binding(() => page.ui.colorScheme === modelData.v)
                                }
                            }
                        }
                    }
                }
                // A head unit has the track on its main screen, and no mini player.
                SettingSwitch {
                    objectName: "miniPlayerEverywhere"
                    shown: page.width <= page.height * 1.1
                    title: qsTr("Mini player on every screen")
                    checked: page.ui.miniPlayerEverywhere
                    onToggled: (checked) => page.ui.miniPlayerEverywhere = checked
                }
                // A list: there will be more languages.
                SettingsCell {
                    shown: page.localizer !== null
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.padding
                        SettingText { title: qsTr("Language") }
                        AppComboBox {
                            objectName: "language"
                            Layout.fillWidth: false
                            Layout.preferredWidth: Math.min(Theme.dp(220), page.width * 0.5)
                            // Auto, then every language in its own name.
                            readonly property var choices: page.localizer
                                ? [{ name: qsTr("Auto"), code: "" }].concat(page.localizer.languages) : []
                            model: choices
                            textRole: "name"
                            valueRole: "code"
                            // Looked up in the list itself, not with indexOfValue(): that
                            // doesn't depend on the model, so the binding wouldn't rerun
                            // once the list arrives or comes back retranslated, and the
                            // field would stay at Auto.
                            currentIndex: page.localizer
                                ? Math.max(0, choices.findIndex(entry => entry.code === page.localizer.setting)) : 0
                            onActivated: page.localizer.setSetting(currentValue)
                        }
                    }
                }
                SettingsCell {
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.padding
                        SettingText { title: qsTr("Scale") }
                        BodyText {
                            Layout.fillWidth: false
                            text: Theme.scale.toFixed(2) + "×"
                        }
                        TextButton {
                            text: qsTr("Auto")
                            enabled: page.ui.scale > 0
                            onClicked: page.ui.scale = -1
                        }
                    }
                    // Applied as the finger lets go: the page rescaled under the
                    // finger would jump about. The bubble says where it's going.
                    AppSlider {
                        id: scaleSlider
                        objectName: "scale"
                        from: 0.75
                        to: 2.5
                        stepSize: 0.05
                        value: Theme.scale
                        bubbleText: value.toFixed(2) + "×"
                        onPressedChanged: {
                            if (pressed)
                                return
                            page.ui.scale = value
                            value = Qt.binding(() => Theme.scale)
                        }
                    }
                }
            }

            SettingsGroup {
                id: batterySaver
                objectName: "batterySaverGroup"
                title: qsTr("Battery saver")
                SettingsCell {
                    SettingText { title: qsTr("Mode") }
                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.spacing
                        Repeater {
                            model: [{ t: qsTr("Off"), v: "off" }, { t: qsTr("On"), v: "on" },
                                    { t: qsTr("Auto"), v: "auto" }]
                            Chip {
                                required property var modelData
                                objectName: "powerSaver_" + modelData.v
                                text: modelData.t
                                checked: page.ui.powerSaver === modelData.v
                                onClicked: {
                                    page.ui.powerSaver = modelData.v
                                    checked = Qt.binding(() => page.ui.powerSaver === modelData.v)
                                }
                            }
                        }
                    }
                }
                SettingsCell {
                    SettingText { title: qsTr("Slowed animations") }
                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.spacing
                        Repeater {
                            // The usual rates, and whatever else was set.
                            model: {
                                const rates = Array.from(PowerSaver.fpsChoices)
                                return rates.includes(page.ui.ambientFps) ? rates
                                    : rates.concat([page.ui.ambientFps]).sort((a, b) => a - b)
                            }
                            Chip {
                                required property int modelData
                                objectName: "ambientFps_" + modelData
                                text: qsTr("%1 FPS").arg(modelData)
                                checked: page.ui.ambientFps === modelData
                                onClicked: {
                                    page.ui.ambientFps = modelData
                                    checked = Qt.binding(() => page.ui.ambientFps === modelData)
                                }
                            }
                        }
                    }
                }
                SettingsCell {
                    shown: page.ui.powerSaver === "auto"
                    SettingText {
                        title: page.platform && page.platform.systemPowerSave === true
                            ? qsTr("On now: the device is saving power.")
                            : qsTr("Off now: the device isn't saving power.")
                    }
                }
            }

            SettingsGroup {
                title: qsTr("Privacy")
                SettingSwitch {
                    objectName: "analytics"
                    title: qsTr("Send usage statistics to Google Analytics")
                    checked: page.screen ? page.screen.analytics : false
                    onToggled: (checked) => page.screen.setAnalytics(checked)
                }
                SettingSwitch {
                    objectName: "crashReports"
                    shown: page.platform.crashReportsAvailable
                    title: qsTr("Send crash reports to Sentry")
                    description: qsTr("Applies after the app restarts.")
                    checked: page.platform.crashReports
                    onToggled: (checked) => page.platform.setCrashReports(checked)
                }
            }

            SettingsGroup {
                title: qsTr("Saving tracks")
                SettingSwitch {
                    objectName: "enableDownloads"
                    title: qsTr("Allow saving tracks to this device")
                    description: qsTr("For your own listening only.")
                    checked: page.saving ? page.saving.enabled : false
                    onToggled: (checked) => page.saving.setEnabled(checked)
                }
                SettingsRow {
                    objectName: "downloadsRow"
                    shown: page.saving !== null && page.saving.enabled === true
                    text: qsTr("Downloads")
                    subtitle: page.saving !== null ? page.saving.summary : ""
                    onClicked: page.downloadsRequested()
                }
                // As the desktop's Downloads settings.
                SettingsCell {
                    shown: page.saving !== null && page.saving.enabled === true
                    SettingText {
                        title: qsTr("Subfolders")
                        description: page.saving ? qsTr("Tracks are saved to %1/").arg(
                            page.saving.directory + ["", "/<source>", "/<artist>", "/<artist>/<album>"][page.saving.layout])
                                                 : ""
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: Theme.spacing
                        Repeater {
                            model: [{ t: qsTr("None"), v: 0 }, { t: qsTr("By source"), v: 1 },
                                    { t: qsTr("By artist"), v: 2 }, { t: qsTr("By artist and album"), v: 3 }]
                            Chip {
                                required property var modelData
                                objectName: "layout_" + modelData.v
                                text: modelData.t
                                checked: page.saving !== null
                                         && page.saving.layout === modelData.v
                                onClicked: {
                                    page.saving.setLayout(modelData.v)
                                    checked = Qt.binding(() => page.saving !== null
                                                               && page.saving.layout === modelData.v)
                                }
                            }
                        }
                    }
                }
            }

            SettingsGroup {
                shown: page.platform.android
                title: qsTr("Music storage")
                // A source's Device music is on, and Android hasn't let it in yet.
                SettingsRow {
                    shown: page.screen !== null && page.screen.mediaPermissionNeeded === true
                    text: qsTr("Allow reading the device's music")
                    onClicked: page.platform.requestMusicPermission()
                }
                SettingsRow {
                    text: qsTr("Storage permissions")
                    onClicked: page.platform.grantMusicStorage()
                }
            }

            SettingsGroup {
                title: qsTr("Preloading")
                description: qsTr("Tracks downloaded in advance play on through a bad connection.")
                SettingStepper {
                    objectName: "preloadPlaylist"
                    title: qsTr("Tracks ahead in a playlist")
                    value: page.screen ? page.screen.playlistTracks : 0
                    to: 50
                    onMoved: (value) => page.screen.setPlaylistTracks(value)
                }
                SettingStepper {
                    title: qsTr("Tracks ahead in a radio")
                    value: page.screen ? page.screen.radioTracks : 0
                    to: 50
                    onMoved: (value) => page.screen.setRadioTracks(value)
                }
            }

            SettingsGroup {
                title: qsTr("Caching")
                SettingStepper {
                    objectName: "cacheSize"
                    title: qsTr("Disk space for tracks")
                    value: page.screen ? page.screen.tracksMaxMb : 0
                    to: 65536
                    step: 256
                    suffix: " " + qsTr("MB")
                    onMoved: (value) => page.screen.setTracksMaxMb(value)
                }
                SettingsCell {
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.padding
                        SettingText {
                            objectName: "cacheUsed"
                            title: qsTr("%1 used").arg(page.screen ? page.screen.tracksUsedText : "")
                        }
                        TextButton {
                            objectName: "clearCache"
                            text: qsTr("Clear")
                            onClicked: page.screen.clearTracks()
                        }
                    }
                    // How full the space set aside is; red when nearly out.
                    Rectangle {
                        objectName: "cacheBar"
                        Layout.fillWidth: true
                        implicitHeight: Theme.dp(8)
                        radius: height / 2
                        color: Theme.surface300
                        Rectangle {
                            width: parent.width * (page.screen ? page.screen.tracksUsedFraction : 0)
                            height: parent.height
                            radius: height / 2
                            color: width > parent.width * 0.9 ? Theme.danger : Theme.accent
                            Behavior on width { NumberAnimation { duration: Theme.durationFast } }
                        }
                    }
                }
                SettingStepper {
                    objectName: "diskReserve"
                    title: qsTr("Keep free on the disk")
                    description: qsTr("When space runs low, old tracks and covers are removed.")
                    value: page.screen ? page.screen.reserveMb : 0
                    to: 65536
                    step: 256
                    suffix: " " + qsTr("MB")
                    onMoved: (value) => page.screen.setReserveMb(value)
                }
                SettingsCell {
                    shown: page.screen !== null && page.screen.diskFreeText !== ""
                    SettingText {
                        objectName: "diskFree"
                        title: qsTr("%1 free now").arg(page.screen ? page.screen.diskFreeText : "")
                    }
                }
                SettingStepper {
                    objectName: "coversDiskSize"
                    title: qsTr("Disk space for covers")
                    value: page.screen ? page.screen.coversDiskMaxMb : 0
                    to: 65536
                    step: 256
                    suffix: " " + qsTr("MB")
                    onMoved: (value) => page.screen.setCoversDiskMaxMb(value)
                }
                SettingsCell {
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: Theme.padding
                        SettingText {
                            objectName: "coversUsed"
                            title: qsTr("%1 used").arg(page.screen ? page.screen.coversDiskUsedText : "")
                        }
                        TextButton {
                            objectName: "clearCovers"
                            text: qsTr("Clear")
                            onClicked: page.screen.clearCovers()
                        }
                    }
                }
                SettingStepper {
                    objectName: "coversMemory"
                    title: qsTr("Memory for covers")
                    value: page.screen ? page.screen.coversMemoryMb : 0
                    from: page.screen ? page.screen.coversMemoryMinMb : 0
                    to: page.screen ? page.screen.coversMemoryMaxMb : 0
                    step: 32
                    suffix: " " + qsTr("MB")
                    onMoved: (value) => page.screen.setCoversMemoryMb(value)
                }
            }

            SettingsGroup {
                title: qsTr("Network")
                description: qsTr("Choose a source's proxy in that source's settings.")
                Repeater {
                    model: page.backend.settingsProxies
                    SettingsRow {
                        required property var model
                        objectName: "proxyRow_" + model.title
                        text: model.title
                        subtitle: model.host + ":" + model.port
                        // The model is a replica that fetches a role on its first read, and
                        // only the title and the address are read to draw the row. Reading
                        // the rest here as well gets them in before a tap, which would
                        // otherwise find the id empty and open a new proxy half filled in.
                        readonly property var proxy: ({
                            proxyId: model.proxyId, name: model.name, kind: model.kind, host: model.host,
                            port: model.port, username: model.username, password: model.password })
                        onClicked: if (proxy.proxyId !== "") page.proxyRequested(proxy)
                    }
                }
                SettingsRow {
                    objectName: "addProxy"
                    text: qsTr("Add proxy")
                    onClicked: page.proxyRequested(null)
                }
            }

            SettingsGroup {
                title: qsTr("Sources")
                Repeater {
                    model: page.backend.settingsSources
                    SettingsRow {
                        required property string sourceId
                        required property string name
                        required property string iconUrl
                        required property string status
                        objectName: "sourceRow_" + sourceId
                        text: name
                        iconSource: iconUrl
                        subtitle: status
                        onClicked: page.sourceRequested(sourceId)
                    }
                }
                // CloudMus Sign-in, while it's installed: removed here too,
                // as a head unit may hide Android's list of apps.
                SettingsRow {
                    objectName: "removeSignInHelper"
                    shown: !!page.platform && !!page.platform.signInHelper
                    text: "CloudMus Sign-in"
                    subtitle: qsTr("Tap to remove it and free about 200 MB. You stay signed in.")
                    chevron: false
                    onClicked: page.platform.uninstallSignInHelper()
                }
            }

            // Developer tools: shown once the About page's version was tapped
            // five times (Main.qml's uiSettings.developerTools).
            SettingsGroup {
                shown: page.ui !== null && page.ui.developerTools === true
                title: qsTr("App")
                SettingsRow {
                    text: qsTr("Developer tools")
                    onClicked: page.developerRequested()
                }
            }
        }
    }
}
