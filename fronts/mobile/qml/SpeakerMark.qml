import QtQuick
import QtQuick.Controls.impl

// On a guest's animal, at its lower right: this one plays the sound along.
// Red while the network doesn't keep up with it.
Rectangle {
    id: mark

    property bool shown: false
    property bool strained: false

    width: Math.round(parent.width * 0.42)
    height: width
    radius: width / 2
    anchors.right: parent.right
    anchors.bottom: parent.bottom
    color: strained ? Theme.danger : "#CC000000"
    border.width: 1
    border.color: "#66FFFFFF"
    scale: shown ? 1 : 0
    visible: scale > 0.01
    Behavior on scale { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
    Behavior on color { ColorAnimation { duration: Theme.durationFast } }

    IconImage {
        anchors.centerIn: parent
        width: Math.round(mark.width * 0.68)
        height: width
        source: "qrc:/icons/speaker.svg"
        sourceSize: Qt.size(width, height)
        color: "#FFFFFF"
    }
}
