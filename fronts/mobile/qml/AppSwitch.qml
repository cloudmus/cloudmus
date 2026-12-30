import QtQuick
import QtQuick.Layouts

// A switch in the theme's colors, with room for a finger. Only a tap turns it:
// Qt's own Switch turns as well when a finger that swipes the page comes down on
// it. It shows what `checked` is bound to, and asks for a change by `toggled`.
Item {
    id: control

    property bool checked
    // Off where the cell around it takes the tap.
    property bool interactive: true
    property bool down: tap.pressed
    signal toggled(bool checked)

    Layout.fillWidth: false
    implicitWidth: Theme.dp(52)
    implicitHeight: Theme.touch
    Accessible.role: Accessible.CheckBox
    Accessible.checkable: true
    Accessible.checked: checked
    Accessible.onPressAction: toggled(!checked)
    Accessible.onToggleAction: toggled(!checked)

    StillTap {
        id: tap
        enabled: control.interactive
        onConfirmed: control.toggled(!control.checked)
    }

    Rectangle {
        anchors.verticalCenter: parent.verticalCenter
        width: parent.width
        height: Theme.dp(32)
        radius: height / 2
        color: control.checked ? Theme.accent : Theme.surface300
        border.width: control.checked ? 0 : Theme.dp(2)
        border.color: Theme.borderStrong
        Behavior on color { ColorAnimation { duration: Theme.durationFast } }

        Rectangle {
            readonly property int side: control.checked || control.down ? Theme.dp(24) : Theme.dp(16)
            anchors.verticalCenter: parent.verticalCenter
            x: control.checked ? parent.width - width - Theme.dp(4) : Theme.dp(8) - (side - Theme.dp(16)) / 2
            width: side
            height: side
            radius: side / 2
            color: control.checked ? Theme.inkOnAccent : Theme.inkSecondary
            Behavior on x { NumberAnimation { duration: Theme.durationFast; easing.type: Easing.OutCubic } }
            Behavior on width { NumberAnimation { duration: Theme.durationFast } }
            Behavior on height { NumberAnimation { duration: Theme.durationFast } }
        }
    }
}
