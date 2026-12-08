import QtQuick
import QtQuick.Controls.Basic

// A picture grown out of its place on a page (`origin`, a square in its middle)
// over the whole screen, and back into it at a tap or Back: a QR code for
// another device's camera, a photo to look at. Whole, whatever its shape.
Popup {
    id: full

    required property Item origin
    property string picture
    // As Image has it; unset, the picture's own.
    property size pictureSize: Qt.size(0, 0)
    // The same picture, larger, once it's at hand.
    property string largePicture
    // For a camera: the screen stays on, at full brightness (Ui::Platform).
    property QtObject screenKeeper: null

    // 0 in its place on the page, 1 over the screen.
    property real progress: 0
    property rect from
    property bool _awake: false
    readonly property real _roomWidth: width - Theme.insetLeft - Theme.insetRight
    readonly property real _roomHeight: height - Theme.insetTop - Theme.insetBottom
    readonly property real _aspect: image.implicitWidth > 0 && image.implicitHeight > 0
        ? image.implicitWidth / image.implicitHeight : 1
    readonly property real _targetWidth: Math.max(0, Math.min(_roomWidth - Theme.padding * 2,
        (_roomHeight - Theme.padding * 2) * _aspect))
    readonly property real _targetHeight: _targetWidth / _aspect

    function keepAwake(on) {
        if (on === _awake || !full.screenKeeper)
            return
        _awake = on
        full.screenKeeper.setScreenAwake(on)
    }
    // Where it sits in its own place, in the overlay's coordinates.
    function _place() {
        const side = Math.min(origin.width, origin.height)
        const at = origin.mapToItem(full.parent, (origin.width - side) / 2, (origin.height - side) / 2)
        return Qt.rect(at.x, at.y, side, side)
    }

    parent: origin.Overlay.overlay
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0
    padding: 0
    modal: true
    // Its own backdrop, coming with the picture.
    dim: false
    // Back too.
    focus: true
    closePolicy: Popup.CloseOnEscape

    onAboutToShow: {
        from = _place()
        keepAwake(true)
    }
    onAboutToHide: {
        // The page may have been laid out anew meanwhile (the screen turned).
        if (origin.visible)
            from = _place()
        keepAwake(false)
    }
    Component.onDestruction: keepAwake(false)

    enter: Transition {
        NumberAnimation {
            target: full; property: "progress"; from: 0; to: 1
            duration: Theme.durationPage; easing.type: Easing.OutCubic
        }
    }
    exit: Transition {
        NumberAnimation {
            target: full; property: "progress"; to: 0
            duration: Theme.durationPage; easing.type: Easing.OutCubic
        }
    }

    background: Rectangle {
        color: "black"
        opacity: full.progress * 0.94
    }
    contentItem: Item {
        Image {
            id: image
            objectName: "fullScreenImage"
            readonly property real toX: Theme.insetLeft + (full._roomWidth - full._targetWidth) / 2
            readonly property real toY: Theme.insetTop + (full._roomHeight - full._targetHeight) / 2
            x: full.from.x + (toX - full.from.x) * full.progress
            y: full.from.y + (toY - full.from.y) * full.progress
            width: full.from.width + (full._targetWidth - full.from.width) * full.progress
            height: full.from.height + (full._targetHeight - full.from.height) * full.progress
            // Filling its square place, the whole of it once there. One of a
            // size of its own is square, and cached under how it's filled: as
            // the page has it.
            fillMode: full.pictureSize.width > 0 ? Image.Stretch : Image.PreserveAspectCrop
            source: full.picture
            sourceSize: full.pictureSize.width > 0 ? full.pictureSize : undefined
            asynchronous: true
            mipmap: true
        }
        Image {
            anchors.fill: image
            fillMode: Image.PreserveAspectCrop
            source: full.visible ? full.largePicture : ""
            asynchronous: true
            mipmap: true
            opacity: status === Image.Ready ? 1 : 0
            Behavior on opacity { NumberAnimation { duration: Theme.durationFast } }
        }
        MouseArea {
            anchors.fill: parent
            onClicked: full.close()
        }
    }
}
