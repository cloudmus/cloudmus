import QtQuick

// The download icon, ringed by how far a download has got while there's one.
IconButton {
    id: control

    property bool downloading: false
    // 0..1, or -1 while there's nothing to measure it by.
    property real progress: -1
    property color ringColor: Theme.accent

    iconName: "file_download"

    CircularLoader {
        anchors.fill: parent
        running: control.downloading
        progress: control.progress
        color: control.ringColor
    }
}
