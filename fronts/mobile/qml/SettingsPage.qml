import QtQuick
import QtQuick.Layouts

// What a user of the player sets: the groups, each a page of its own. The tools
// for working on it are a page further, on DeveloperPage.
SettingsSubpage {
    id: page
    title: qsTr("Settings")

    // Main.qml's uiSettings.
    property QtObject ui
    signal interfaceRequested()
    signal playbackRequested()
    signal savingRequested()
    signal cachingRequested()
    signal networkRequested()
    signal remoteRequested()
    signal batteryRequested()
    signal privacyRequested()
    signal developerRequested()
    signal sourceRequested(string sourceId)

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
        SettingsRow {
            objectName: "interfaceSettingsRow"
            iconSource: "qrc:/icons/tune.svg"
            text: qsTr("Interface")
            onClicked: page.interfaceRequested()
        }
        SettingsRow {
            objectName: "playbackSettingsRow"
            iconSource: "qrc:/icons/play_arrow.svg"
            text: qsTr("Playback")
            onClicked: page.playbackRequested()
        }
        SettingsRow {
            objectName: "savingSettingsRow"
            iconSource: "qrc:/icons/file_download.svg"
            text: qsTr("Saving tracks")
            onClicked: page.savingRequested()
        }
        SettingsRow {
            objectName: "cachingSettingsRow"
            iconSource: "qrc:/icons/folder.svg"
            text: qsTr("Caching")
            onClicked: page.cachingRequested()
        }
        SettingsRow {
            objectName: "networkSettingsRow"
            iconSource: "qrc:/icons/public.svg"
            text: qsTr("Network")
            onClicked: page.networkRequested()
        }
        SettingsRow {
            objectName: "remoteSettingsRow"
            iconSource: "qrc:/icons/smartphone.svg"
            text: qsTr("Remote and speakers")
            onClicked: page.remoteRequested()
        }
        SettingsRow {
            objectName: "batterySettingsRow"
            iconSource: "qrc:/icons/battery_saver.svg"
            text: qsTr("Battery saver")
            onClicked: page.batteryRequested()
        }
        SettingsRow {
            objectName: "privacySettingsRow"
            iconSource: "qrc:/icons/visibility_off.svg"
            text: qsTr("Privacy")
            onClicked: page.privacyRequested()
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
        // A source's Device music is on, and Android hasn't let it in yet.
        SettingsRow {
            shown: page.platform.android && page.backend.settingsScreen !== null
                   && page.backend.settingsScreen.mediaPermissionNeeded === true
            text: qsTr("Allow reading the device's music")
            onClicked: page.platform.requestMusicPermission()
        }
        SettingsRow {
            shown: page.platform.android
            text: qsTr("Storage permissions")
            onClicked: page.platform.grantMusicStorage()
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
