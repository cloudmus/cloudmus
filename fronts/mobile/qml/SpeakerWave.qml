import QtQuick

// How well the microphone hears a speaker over the room's noise, as a sound
// wave: flat when it isn't heard, green once it's heard well enough. Empty
// until it has been measured.
Item {
    id: wave

    // One of RemoteControl.calibration's `signals`: {db, level, good}.
    property var signal: null
    readonly property bool measured: signal !== null && signal !== undefined
    readonly property bool good: measured && signal.good === true

    implicitWidth: Theme.dp(27)
    implicitHeight: Theme.dp(22)
    Accessible.role: Accessible.Indicator
    Accessible.name: !measured ? "" : signal.db > 0
        ? qsTr("Signal over the noise: %1 dB").arg(Math.round(signal.db)) : qsTr("Not heard over the noise")

    Row {
        anchors.centerIn: parent
        spacing: Theme.dp(2)
        Repeater {
            model: [0.35, 0.75, 1, 0.55, 0.3]
            Rectangle {
                required property real modelData
                anchors.verticalCenter: parent.verticalCenter
                width: Theme.dp(3)
                height: width + (wave.height - width) * modelData * (wave.measured ? wave.signal.level : 0)
                radius: width / 2
                opacity: wave.measured ? 1 : 0
                color: wave.good ? Theme.success : Theme.danger
                Behavior on height { NumberAnimation { duration: Theme.durationFast } }
                Behavior on color { ColorAnimation { duration: Theme.durationFast } }
                Behavior on opacity { NumberAnimation { duration: Theme.durationFast } }
            }
        }
    }
}
