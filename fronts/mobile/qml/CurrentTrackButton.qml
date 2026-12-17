import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Effects
import Cloudmus.Mobile

// The way back to the playing track: a round button over its list, with an
// arrow to where the row is. It comes and goes by `shown`.
AbstractButton {
    id: control

    property bool shown: false
    // The row is above what's in view.
    property bool up: false

    implicitWidth: Theme.dp(48)
    implicitHeight: width
    focusPolicy: Qt.NoFocus
    enabled: shown
    opacity: shown ? 1 : 0
    visible: opacity > 0
    scale: shown ? 1 : 0.8
    Behavior on opacity { NumberAnimation { duration: 160 } }
    Behavior on scale { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
    Accessible.name: qsTr("To the current track")

    background: Rectangle {
        radius: width / 2
        color: control.down && ripple.flat ? Theme.surface400
             : Theme.dark ? Theme.surface300 : Theme.surface200
        layer.enabled: control.visible && GraphicsInfo.api !== GraphicsInfo.Software
            && GraphicsInfo.api !== GraphicsInfo.Unknown
        layer.effect: MultiEffect {
            autoPaddingEnabled: true
            shadowEnabled: true
            shadowColor: "#000000"
            shadowOpacity: Theme.dark ? 0.45 : 0.22
            shadowBlur: 0.55
            shadowVerticalOffset: Theme.dp(3)
        }
        Ripple {
            id: ripple
            pressed: control.pressed
            pressX: control.pressX
            pressY: control.pressY
            radius: parent.radius
        }
    }
    contentItem: Item {
        IconImage {
            objectName: "arrow"
            anchors.centerIn: parent
            name: control.up ? "arrow_upward" : "arrow_downward"
            source: "qrc:/icons/" + name + ".svg"
            sourceSize.width: Theme.dp(24)
            sourceSize.height: Theme.dp(24)
            color: Theme.ink
        }
    }
}
