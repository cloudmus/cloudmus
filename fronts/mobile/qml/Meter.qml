import QtQuick
import QtQuick.Layouts

// A thin bar filled up to `value` (0..1).
Rectangle {
    id: meter

    property real value: 0
    property color fill: Theme.accent

    Layout.fillWidth: true
    implicitHeight: Theme.dp(6)
    radius: height / 2
    color: Theme.surface400
    Rectangle {
        width: Math.max(meter.value > 0 ? height : 0, meter.width * Math.min(1, meter.value))
        height: parent.height
        radius: parent.radius
        color: meter.fill
        Behavior on width { NumberAnimation { duration: 100 } }
    }
}
