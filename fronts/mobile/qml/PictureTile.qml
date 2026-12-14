import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl

// A cover or a photo, filled to its edges, with what it's called under it: one
// of a row that goes sideways (PictureShelf).
AbstractButton {
    id: tile

    property string cover
    property string coverIcon
    property string caption
    property bool round: false
    // Where it comes from, as a small icon on the picture's corner: a URL, or
    // empty for none.
    property url sourceIcon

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
        Rectangle {
            objectName: "tileSourceIcon"
            visible: tile.sourceIcon != ""
            anchors.right: picture.right
            anchors.bottom: picture.bottom
            anchors.margins: tile.round ? Theme.dp(8) : Theme.dp(4)
            width: Theme.dp(22)
            height: width
            radius: width / 2
            color: Qt.alpha(Theme.surface100, 0.85)
            IconImage {
                anchors.centerIn: parent
                source: tile.sourceIcon
                sourceSize.width: Theme.dp(14)
                sourceSize.height: Theme.dp(14)
                color: Theme.ink
            }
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
