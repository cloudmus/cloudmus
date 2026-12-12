import QtQuick
import QtQuick.Controls.Basic

// Where a list's filter is typed, with a cross to empty it.
TextField {
    id: field

    property bool searchEverywhereEnabled: false
    signal searchEverywhereRequested(string query)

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
                  + (everywhere.visible ? everywhere.width : 0)
    background: Rectangle { radius: Theme.radius; color: Theme.surface200 }

    IconButton {
        id: everywhere
        objectName: "searchEverywhere"
        visible: field.searchEverywhereEnabled && field.text !== ""
        anchors.right: clear.left
        anchors.verticalCenter: parent.verticalCenter
        size: clear.size
        iconSize: clear.iconSize
        iconName: "public"
        color: Theme.inkSecondary
        Accessible.name: qsTr("Search everywhere")
        ToolTip.text: Accessible.name
        ToolTip.visible: hovered
        ToolTip.delay: 700
        onClicked: {
            Qt.inputMethod.hide()
            field.focus = false
            field.searchEverywhereRequested(field.text)
        }
    }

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
