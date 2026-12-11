import QtQuick
import QtQuick.Controls.Basic

// Where a list's filter is typed, with a cross to empty it.
TextField {
    id: field

    selectionColor: Theme.accent
    selectedTextColor: Theme.inkOnAccent
    cursorDelegate: TextCursor { }
    placeholderText: qsTr("Filter by title, artist or album")
    placeholderTextColor: Theme.inkTertiary
    color: Theme.ink
    font.family: Theme.fontFamily
    font.pixelSize: Theme.fontBody
    inputMethodHints: Qt.ImhNoPredictiveText
    rightPadding: leftPadding + (clear.visible ? clear.width - Theme.dp(4) : 0)
    background: Rectangle { radius: Theme.radius; color: Theme.surface200 }

    IconButton {
        id: clear
        objectName: "clearFilter"
        visible: field.text !== ""
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        size: Math.min(field.height, Theme.touch)
        iconSize: Theme.dp(20)
        iconName: "close"
        color: Theme.inkSecondary
        onClicked: {
            // What the keyboard has under way too, or it comes back.
            Qt.inputMethod.reset()
            field.clear()
        }
    }
}
