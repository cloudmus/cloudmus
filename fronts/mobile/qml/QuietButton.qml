import QtQuick
import QtQuick.Controls.Basic

// A white label on nothing, over the generated background: what's not the way on.
AbstractButton {
    id: quiet
    implicitHeight: Theme.touch
    implicitWidth: quietLabel.implicitWidth + Theme.dp(32)
    focusPolicy: Qt.NoFocus
    background: Rectangle {
        radius: height / 2
        color: quiet.down && quietRipple.flat ? Qt.rgba(1, 1, 1, 0.18) : "transparent"
        Ripple {
            id: quietRipple
            pressed: quiet.pressed
            pressX: quiet.pressX
            pressY: quiet.pressY
            radius: parent.radius
            color: "#FFFFFF"
        }
    }
    contentItem: ShadowText {
        id: quietLabel
        text: quiet.text
        horizontalAlignment: Text.AlignHCenter
        verticalAlignment: Text.AlignVCenter
        color: "#FFFFFF"
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontBody
        font.weight: Font.DemiBold
    }
}
