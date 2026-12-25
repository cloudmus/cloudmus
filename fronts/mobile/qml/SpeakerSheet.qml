import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The speakers, from the player's button: this device and all the guests playing
// along, placed and adjusted in one go; until the owner lets guests play the
// sound, the switch for that. From the bottom on a phone, from the right on a
// wide screen, as the track's sheet.
Popup {
    id: sheet
    objectName: "speakerSheet"

    property QtObject remote
    property QtObject platform
    property QtObject nowPlaying
    readonly property bool wide: parent && parent.width > parent.height * 1.1
    // Slid out by this share of its size.
    property real slide: 1
    // To the web remote's settings: the code to join by and the switches.
    signal settingsRequested()
    readonly property SwipeShield _shield: SwipeShield { active: sheet.visible }

    readonly property bool allowed: remote !== null && remote.speakersAllowed === true

    parent: Overlay.overlay
    modal: true
    dim: true
    padding: 0
    width: parent ? (wide ? Math.min(parent.width * 0.5, Theme.dp(460)) : parent.width) : 0
    height: parent ? (wide ? parent.height : Math.min(parent.height * 0.9, content.implicitHeight + Theme.insetBottom)) : 0
    x: parent && wide ? parent.width - width * (1 - slide) : 0
    y: parent && !wide ? parent.height - height * (1 - slide) : 0

    enter: Transition {
        NumberAnimation { property: "slide"; from: 1; to: 0; duration: Theme.durationPage; easing.type: Easing.OutCubic }
    }
    exit: Transition {
        NumberAnimation { property: "slide"; to: 1; duration: Theme.durationPage; easing.type: Easing.InCubic }
    }
    Overlay.modal: Rectangle {
        color: "#80000000"
        Behavior on opacity { NumberAnimation { duration: Theme.durationPage; easing.type: Easing.OutCubic } }
    }

    background: Rectangle {
        color: Theme.surface100
        topLeftRadius: Theme.dp(20)
        topRightRadius: sheet.wide ? 0 : topLeftRadius
        bottomLeftRadius: sheet.wide ? topLeftRadius : 0
    }

    contentItem: Flickable {
        clip: true
        contentHeight: content.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        interactive: contentHeight > height
        ColumnLayout {
            id: content
            // Its margins are part of its own height, which the sheet's follows.
            width: parent.width
            spacing: Theme.spacing
            Item { implicitHeight: Theme.padding + (sheet.wide ? Theme.insetTop : 0) }
            RowLayout {
                Layout.fillWidth: true
                Layout.leftMargin: Theme.padding
                // The glyph, not its touch area, ends where the rows do.
                Layout.rightMargin: Theme.padding - (settingsButton.size - settingsButton.iconSize) / 2
                SectionHeading {
                    Layout.fillWidth: true
                    text: qsTr("Speakers")
                }
                IconButton {
                    id: settingsButton
                    objectName: "speakersSettings"
                    iconName: "tune"
                    color: Theme.inkSecondary
                    Accessible.name: qsTr("Web remote settings")
                    onClicked: {
                        sheet.close()
                        sheet.settingsRequested()
                    }
                }
            }
            SettingSwitch {
                objectName: "speakersAllow"
                Layout.fillWidth: true
                Layout.leftMargin: Theme.padding
                Layout.rightMargin: Theme.padding
                shown: !sheet.allowed
                title: qsTr("Let guests play the sound on their devices")
                description: qsTr("Phones and computers with the remote open can play the music together with this device, each as a speaker in the room.")
                checked: sheet.allowed
                onToggled: (checked) => { if (sheet.remote) sheet.remote.setSpeakersAllowed(checked) }
            }
            SpeakerRoom {
                visible: sheet.allowed
                remote: sheet.remote
                platform: sheet.platform
                nowPlaying: sheet.nowPlaying
                Layout.fillWidth: true
                Layout.leftMargin: Theme.padding
                Layout.rightMargin: Theme.padding
            }
            Item { implicitHeight: Theme.padding }
        }
    }
}
