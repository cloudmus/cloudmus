import QtQuick
import QtQuick.Layouts

// The speakers, from the player's button: this device and all the guests playing
// along, placed and adjusted in one go.
Sheet {
    id: sheet

    property QtObject remote
    property QtObject platform
    // To the web remote's settings: the code to join by and the switches.
    signal settingsRequested()

    // Not allowed any more: there's nothing to adjust.
    readonly property bool allowed: remote !== null && remote.speakersAllowed === true
    onAllowedChanged: if (!allowed) close()

    spacing: Theme.spacing

    RowLayout {
        Layout.fillWidth: true
        // The glyph, not its touch area, ends where the rows do.
        Layout.rightMargin: -(settingsButton.size - settingsButton.iconSize) / 2
        SectionHeading {
            Layout.fillWidth: true
            text: qsTr("Speakers")
        }
        IconButton {
            id: settingsButton
            objectName: "speakersSettings"
            iconName: "tune"
            color: Theme.inkSecondary
            Accessible.name: qsTr("Remote and speakers settings")
            onClicked: {
                sheet.close()
                sheet.settingsRequested()
            }
        }
    }
    SpeakerRoom {
        remote: sheet.remote
        platform: sheet.platform
        Layout.fillWidth: true
    }
}
