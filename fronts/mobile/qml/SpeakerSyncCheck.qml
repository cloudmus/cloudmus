import QtQuick
import QtQuick.Layouts

// Keeping the speakers in step by this device's microphone while the music plays
// (docs/web-remote.md, "In step while the music plays"): the switch, the
// microphone with what it hears while it listens, and the last check's outcome.
ColumnLayout {
    id: check

    property QtObject remote
    property QtObject platform
    readonly property bool on: remote !== null && remote.syncCheck === true
    property bool _asking: false
    property bool _refused: false

    function toggle(wanted) {
        _refused = false
        if (!wanted) {
            remote.setSyncCheck(false)
            return
        }
        _asking = true
        platform.requestMicrophone()
    }

    spacing: Theme.spacing

    Connections {
        target: check.platform
        function onMicrophoneAnswered(granted) {
            if (!check._asking)
                return
            check._asking = false
            check._refused = !granted
            if (granted && check.remote)
                check.remote.setSyncCheck(true)
        }
    }

    SettingSwitch {
        objectName: "speakerSyncCheck"
        Layout.fillWidth: true
        title: qsTr("Keep in step by the microphone while the music plays")
        description: qsTr("Once a minute the microphone listens for a sound hidden under the music and corrects those that drifted apart. The volume stays as it is, and nothing recorded leaves this device.")
        checked: check.on
        onToggled: (checked) => check.toggle(checked)
    }
    Panel {
        objectName: "speakerListening"
        color: "transparent"
        padding: 0
        // The calibration has a meter of its own.
        shown: mark.use !== "" && !(check.remote.calibration && check.remote.calibration.state === "running")
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing
            MicrophoneMark {
                id: mark
                remote: check.remote
            }
            BodyText {
                visible: mark.use === "looking"
                text: check.remote && check.remote.microphoneUseText ? check.remote.microphoneUseText : ""
                color: Theme.inkSecondary
                font.pixelSize: Theme.fontSmall
            }
            Meter {
                objectName: "speakerListeningLevel"
                visible: mark.use !== "looking"
                Accessible.name: qsTr("Microphone")
                value: check.remote && check.remote.syncCheckLevel ? check.remote.syncCheckLevel : 0
                fill: Theme.inkSecondary
            }
        }
    }
    Panel {
        color: "transparent"
        padding: 0
        shown: hint.content !== ""
        EmojiText {
            id: hint
            objectName: "speakerSyncCheckHint"
            content: check._refused ? qsTr("The system doesn't let CloudMus use the microphone.")
                                    : check.on && check.remote.syncCheckHint ? check.remote.syncCheckHint : ""
            color: Theme.inkSecondary
            font.pixelSize: Theme.fontSmall
        }
    }
}
