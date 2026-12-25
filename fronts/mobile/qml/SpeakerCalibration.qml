import QtQuick
import QtQuick.Controls.impl
import QtQuick.Layouts

// Setting the delays and volumes of the speakers by the microphone of this
// device (docs/web-remote.md, "Guest speakers"): starts and stops it, and shows
// meanwhile what the microphone hears and how far it has got.
ColumnLayout {
    id: calibration

    property QtObject remote
    property QtObject platform
    // The microphone is chosen once, in the settings.
    property bool choosesMicrophone: false
    readonly property var state: remote && remote.calibration ? remote.calibration : ({})
    readonly property bool running: state.state === "running"
    // One has been started since this is up: its outcome is worth telling.
    property bool seen: false
    property bool _asking: false

    function toggle() {
        if (running) {
            remote.cancelCalibration()
            return
        }
        seen = true
        _asking = true
        platform.requestMicrophone()
    }

    spacing: Theme.spacing
    onRunningChanged: {
        seen = seen || running
        _keepScreenOn(running)
    }
    // Without the app on the screen the microphone goes silent.
    property bool _kept: false
    function _keepScreenOn(on) {
        if (_kept === on || !platform)
            return
        _kept = on
        platform.keepScreenOn(on)
    }
    Component.onDestruction: _keepScreenOn(false)

    Connections {
        target: calibration.platform
        // Refused too: the core then says why it can't.
        function onMicrophoneAnswered(granted) {
            if (!calibration._asking)
                return
            calibration._asking = false
            if (calibration.remote)
                calibration.remote.startCalibration()
        }
    }

    component Meter: Rectangle {
        property real value: 0
        property color fill: Theme.accent
        Layout.fillWidth: true
        implicitHeight: Theme.dp(6)
        radius: height / 2
        color: Theme.surface400
        Rectangle {
            width: Math.max(parent.value > 0 ? height : 0, parent.width * Math.min(1, parent.value))
            height: parent.height
            radius: parent.radius
            color: parent.fill
            Behavior on width { NumberAnimation { duration: 100 } }
        }
    }

    TextButton {
        objectName: "speakerCalibrate"
        Layout.fillWidth: true
        text: calibration.running ? qsTr("Cancel") : qsTr("Adjust by microphone")
        onClicked: calibration.toggle()
    }
    Panel {
        objectName: "speakerMeters"
        color: "transparent"
        padding: 0
        spacing: Theme.spacing
        shown: calibration.running
        RowLayout {
            Layout.fillWidth: true
            spacing: Theme.spacing
            IconImage {
                source: "qrc:/icons/mic.svg"
                sourceSize: Qt.size(Theme.dp(18), Theme.dp(18))
                color: Theme.inkSecondary
            }
            Meter {
                objectName: "speakerMicrophoneLevel"
                Accessible.name: qsTr("Microphone")
                value: calibration.state.level || 0
                fill: Theme.inkSecondary
            }
        }
        Meter { value: calibration.state.progress || 0 }
    }
    Panel {
        color: "transparent"
        padding: 0
        shown: microphone.active && !calibration.running
        // Made once it's in sight with something to choose from.
        Loader {
            id: microphone
            readonly property var found: calibration.remote && calibration.remote.microphones
                ? calibration.remote.microphones : []
            Layout.fillWidth: true
            active: calibration.choosesMicrophone && calibration.visible && found.length > 1
            sourceComponent: AppComboBox {
                objectName: "speakerMicrophone"
                Accessible.name: qsTr("Microphone")
                readonly property var choices: [{ name: qsTr("System default"), id: "" }].concat(microphone.found)
                model: choices
                textRole: "name"
                valueRole: "id"
                currentIndex: Math.max(0, choices.findIndex(
                    (choice) => calibration.remote && choice.id === calibration.remote.microphone))
                onActivated: (index) => calibration.remote.setMicrophone(choices[index].id)
            }
        }
    }
    onRemoteChanged: _refresh()
    onVisibleChanged: _refresh()
    Component.onCompleted: _refresh()
    function _refresh() {
        if (visible && choosesMicrophone && remote)
            remote.refreshMicrophones()
    }
}
