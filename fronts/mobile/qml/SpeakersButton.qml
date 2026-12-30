import QtQuick

// The player's way to the speakers in the room: this device and the guests
// playing along (SpeakerSheet).
IconButton {
    id: control

    property QtObject remote
    // Rarely needed: only once the owner lets guests play the sound.
    readonly property bool allowed: remote !== null && remote.enabled === true && remote.speakersAllowed === true

    visible: allowed
    iconName: "speaker"
    // Lit while somebody plays the sound along, red when it breaks off, the
    // network doesn't keep up or one has fallen silent.
    color: remote && remote.speakerTrouble ? Theme.danger
           : remote && remote.speakers && remote.speakers.length > 1 ? Theme.accent : "#FFFFFF"
    Accessible.name: qsTr("Speakers")

    MicrophoneMark {
        objectName: "nowPlayingMicrophone"
        remote: control.remote
        size: Theme.dp(16)
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: Theme.dp(2)
    }
}
