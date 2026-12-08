import QtQuick
import QtQuick.Layouts

// A row of PictureTiles that goes sideways. `inset`: the page's margin, which
// the first picture lines up with.
ListView {
    property real inset: Theme.padding
    // Tiles with a name alone.
    property bool captions: true

    Layout.fillWidth: true
    implicitHeight: captions ? Theme.dp(184) : Theme.dp(160)
    orientation: ListView.Horizontal
    leftMargin: inset - Theme.dp(8)
    rightMargin: leftMargin
    boundsBehavior: Flickable.StopAtBounds
    maximumFlickVelocity: Theme.flickMaxVelocity
    flickDeceleration: Theme.flickDeceleration
}
