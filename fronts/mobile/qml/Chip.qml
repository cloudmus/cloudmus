import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl

// A small toggle in a filter row. `calm`: a filter that's on is quiet (a plain
// fill), one that's off an outline with dimmed text, as on the desktop.
AbstractButton {
    id: chip
    checkable: true
    // A small icon before the text, drawn in the text's color.
    property url iconSource
    property bool calm: false
    readonly property color textColor: calm ? (checked ? Theme.ink : Theme.inkTertiary)
                                            : (checked ? Theme.inkOnAccent : Theme.ink)
    implicitHeight: Theme.dp(40)
    implicitWidth: content.implicitWidth + Theme.dp(28)
    focusPolicy: Qt.NoFocus

    background: Rectangle {
        radius: height / 2
        color: chip.calm ? (chip.checked ? (chip.down && ripple.flat ? Theme.surface400 : Theme.surface300) : "transparent")
             : chip.checked ? Theme.accent : (chip.down && ripple.flat ? Theme.surface400 : Theme.surface300)
        border.width: chip.calm && !chip.checked ? 1 : 0
        border.color: Theme.borderStrong
        Behavior on color { ColorAnimation { duration: Theme.durationFast } }
        Ripple {
            id: ripple
            pressed: chip.pressed
            pressX: chip.pressX
            pressY: chip.pressY
            radius: parent.radius
            color: chip.calm ? Theme.ink : (chip.checked ? Theme.inkOnAccent : Theme.ink)
        }
    }
    contentItem: Item {
        id: content
        implicitWidth: row.implicitWidth
        implicitHeight: row.implicitHeight
        Row {
            id: row
            anchors.centerIn: parent
            spacing: Theme.dp(6)
            IconImage {
                anchors.verticalCenter: parent.verticalCenter
                visible: chip.iconSource != ""
                source: chip.iconSource
                sourceSize.width: Theme.dp(18)
                sourceSize.height: Theme.dp(18)
                color: chip.textColor
            }
            Text {
                id: label
                anchors.verticalCenter: parent.verticalCenter
                text: chip.text
                color: chip.textColor
                Behavior on color { ColorAnimation { duration: Theme.durationFast } }
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSmall
                font.weight: Font.DemiBold
            }
        }
    }
}
