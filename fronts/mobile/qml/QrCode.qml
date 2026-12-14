import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl

// `text` (the button's own) as a QR code, a square as large as the item allows. A tap takes it
// over the whole screen for another device's camera: it grows out of its place
// and goes back into it, and while it's there the screen stays on, at full
// brightness. All of that is the component's own, wherever it's used.
AbstractButton {
    id: control

    // Ui::Platform, for the screen.
    property QtObject platform: null

    readonly property string _source: text !== "" ? "image://qr/" + encodeURIComponent(text) : ""
    readonly property real _side: Math.min(width, height)
    // One picture for the page and the whole screen, so it's drawn once: at the
    // largest it's shown at, whatever the layout does meanwhile. Qt multiplies
    // sourceSize by the screen's density itself.
    readonly property int _drawnSide: Math.min(Screen.width, Screen.height)
    readonly property string _drawn: _drawnSide > 0 ? _source : ""

    implicitWidth: Theme.dp(240)
    implicitHeight: Theme.dp(240)
    padding: 0
    focusPolicy: Qt.NoFocus
    onClicked: full.open()
    // Whatever it's part of has gone (signed in, say): so does the full screen.
    onVisibleChanged: if (!visible) full.close()
    onTextChanged: if (text === "") full.close()

    background: null
    contentItem: Item {
        Image {
            id: picture
            anchors.centerIn: parent
            width: control._side
            height: control._side
            // Coming in as it's drawn.
            property real _ready: status === Image.Ready ? 1 : 0
            Behavior on _ready { NumberAnimation { duration: Theme.durationFast } }
            // The one on the screen is this one, moved.
            opacity: full.visible ? 0 : _ready
            scale: control.down ? 0.97 : 1
            Behavior on scale { NumberAnimation { duration: Theme.durationFast } }
            source: control._drawn
            sourceSize: Qt.size(control._drawnSide, control._drawnSide)
            // Off the UI thread: drawing it takes long enough to be felt.
            asynchronous: true
            // Smooth at its smaller size on the page too.
            mipmap: true

            // That a tap makes it larger.
            Rectangle {
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.margins: -Theme.dp(8)
                // Small enough to stay in the code's blank margin.
                width: Theme.dp(32)
                height: width
                radius: width / 2
                color: Theme.accent
                IconImage {
                    anchors.centerIn: parent
                    source: "qrc:/icons/fullscreen.svg"
                    sourceSize: Qt.size(Theme.dp(22), Theme.dp(22))
                    color: Theme.inkOnAccent
                }
            }
        }
    }

    FullScreenPicture {
        id: full
        objectName: "qrFullScreen"
        origin: control
        // The page's own picture (the same source and size): there already as
        // the code is tapped.
        picture: control._drawn
        pictureSize: Qt.size(control._drawnSide, control._drawnSide)
        screenKeeper: control.platform
    }
}
