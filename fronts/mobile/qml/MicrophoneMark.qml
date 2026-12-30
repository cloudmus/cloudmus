import QtQuick
import QtQuick.Controls.impl

// The microphone is on for the speakers (RemoteControl.microphoneUse): lit while
// it listens, dim while what it heard is worked out.
IconImage {
    id: mark

    property QtObject remote
    property real size: Theme.dp(18)
    readonly property string use: remote && remote.microphoneUse ? remote.microphoneUse : ""

    width: size
    height: size
    source: "qrc:/icons/mic.svg"
    sourceSize: Qt.size(size, size)
    color: use === "looking" ? Theme.inkSecondary : Theme.accent
    scale: use !== "" ? 1 : 0
    visible: scale > 0.01
    Accessible.name: remote && remote.microphoneUseText ? remote.microphoneUseText : ""
    Behavior on scale { NumberAnimation { duration: Theme.durationFast; easing.type: Easing.OutCubic } }
    Behavior on color { ColorAnimation { duration: Theme.durationFast } }
}
