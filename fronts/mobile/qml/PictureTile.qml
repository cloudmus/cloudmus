import QtQuick
import QtQuick.Controls.Basic

// A cover or a photo, filled to its edges, with what it's called under it: one
// of a row that goes sideways (PictureShelf).
AbstractButton {
    id: tile

    property string cover
    property string coverIcon
    property string caption
    property bool round: false

    width: Theme.dp(128)
    height: ListView.view ? ListView.view.height : implicitHeight
    padding: Theme.dp(8)
    focusPolicy: Qt.NoFocus
    background: Rectangle {
        radius: Theme.radius
        color: tile.down && ripple.flat ? Theme.surface200 : "transparent"
        Ripple {
            id: ripple
            radius: parent.radius
            pressed: tile.pressed
            pressX: tile.pressX
            pressY: tile.pressY
        }
    }
    contentItem: Item {
        Cover {
            id: picture
            width: parent.width
            height: width
            radius: tile.round ? width / 2 : Theme.coverRadius
            crop: true
            source: tile.cover
            seed: tile.text
            icon: tile.coverIcon
        }
        Text {
            id: title
            anchors.top: picture.bottom
            anchors.topMargin: Theme.dp(6)
            width: parent.width
            text: tile.text
            textFormat: Text.PlainText
            color: Theme.ink
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSmall
            font.weight: Font.DemiBold
            horizontalAlignment: tile.round ? Text.AlignHCenter : Text.AlignLeft
            elide: Text.ElideRight
        }
        Text {
            anchors.top: title.bottom
            width: parent.width
            text: tile.caption
            textFormat: Text.PlainText
            color: Theme.inkSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSmall
            elide: Text.ElideRight
        }
    }
}
