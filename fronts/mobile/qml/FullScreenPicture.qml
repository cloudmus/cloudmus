import QtQuick
import QtQuick.Window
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
    // How round its place is.
    property real originRadius: 0
    // Two fingers make it larger and smaller, one moves it about, a double tap
    // goes between the two.
    property bool zoomable: false
    // It's there to be seen instead of the one in its place.
    readonly property bool away: visible && image.status === Image.Ready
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

    // How much larger than fits the screen, and moved from its middle.
    property real zoom: 1
    property point pan: Qt.point(0, 0)
    readonly property real _maxZoom: 6
    // Going back into its place, it goes back to its size too.
    readonly property real _zoom: 1 + (zoom - 1) * progress

    // To `zoom`, with what was at `from` (from the screen's middle) now at `to`.
    function _zoomTo(zoom, from, to, oldZoom, oldPan) {
        const next = Math.max(1, Math.min(_maxZoom, zoom))
        full.zoom = next
        _panTo(to.x - (from.x - oldPan.x) * next / oldZoom, to.y - (from.y - oldPan.y) * next / oldZoom)
    }
    // No further than its edges.
    function _panTo(x, y) {
        const roomX = Math.max(0, (_targetWidth * zoom - width) / 2)
        const roomY = Math.max(0, (_targetHeight * zoom - height) / 2)
        pan = Qt.point(Math.max(-roomX, Math.min(roomX, x)), Math.max(-roomY, Math.min(roomY, y)))
    }
    function _fromMiddle(point) { return Qt.point(point.x - width / 2, point.y - height / 2) }
    onWidthChanged: _panTo(pan.x, pan.y)
    // Going in or out, size and place as one: each a straight line of the same
    // measure, so what's under the finger stays under it all the way.
    property real _step: 1
    property real _fromZoom: 1
    property real _toZoom: 1
    property point _fromPan
    property point _toPan
    on_StepChanged: {
        if (!zooming.running)
            return
        zoom = _fromZoom + (_toZoom - _fromZoom) * _step
        pan = Qt.point(_fromPan.x + (_toPan.x - _fromPan.x) * _step, _fromPan.y + (_toPan.y - _fromPan.y) * _step)
    }
    NumberAnimation {
        id: zooming
        target: full; property: "_step"; from: 0; to: 1
        duration: Theme.durationPage; easing.type: Easing.OutCubic
    }

    // Into `at`, or back to the whole of it.
    function _toggleZoom(at) {
        const before = zoom
        // Copies: a const of a point property would follow it as it changes.
        const beforePan = Qt.point(pan.x, pan.y)
        const to = before > 1 ? 1 : 2.5
        const from = _fromMiddle(at)
        _zoomTo(to, from, from, before, beforePan)
        const target = Qt.point(pan.x, pan.y)
        zoom = before
        pan = beforePan
        zooming.stop()
        _fromZoom = before
        _fromPan = beforePan
        _toZoom = to
        _toPan = target
        zooming.restart()
    }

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
        zooming.stop()
        zoom = 1
        pan = Qt.point(0, 0)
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
        Item {
            id: frame
            objectName: "fullScreenImage"
            readonly property real toX: Theme.insetLeft + (full._roomWidth - full._targetWidth) / 2
            readonly property real toY: Theme.insetTop + (full._roomHeight - full._targetHeight) / 2
            x: full.from.x + (toX - full.from.x) * full.progress + full.pan.x * full.progress
            y: full.from.y + (toY - full.from.y) * full.progress + full.pan.y * full.progress
            width: full.from.width + (full._targetWidth - full.from.width) * full.progress
            height: full.from.height + (full._targetHeight - full.from.height) * full.progress
            scale: full._zoom

            // The part of the picture that fills the frame: the middle of it in
            // a square place, all of it over the screen.
            readonly property real _shape: height > 0 ? width / height : 1
            readonly property size part: full._aspect > _shape ? Qt.size(_shape / full._aspect, 1)
                                                               : Qt.size(1, full._aspect / _shape)

            component Picture: Item {
                id: shown
                required property Image picture
                anchors.fill: parent
                visible: GraphicsInfo.api !== GraphicsInfo.Software && picture.status === Image.Ready && opacity > 0
                ShaderEffect {
                    anchors.fill: parent
                    property var source: shown.picture
                    property real radius: full.originRadius * (1 - full.progress)
                    property size size: Qt.size(width, height)
                    property size part: frame.part
                    fragmentShader: "qrc:/shaders/picture.frag.qsb"
                }
            }
            Image {
                id: image
                anchors.fill: parent
                // Without a GPU it's drawn as it is, its corners square.
                visible: GraphicsInfo.api === GraphicsInfo.Software
                // One of a size of its own is square, and cached under how it's
                // filled: as the page has it.
                fillMode: full.pictureSize.width > 0 ? Image.Stretch : Image.PreserveAspectCrop
                source: full.picture
                sourceSize: full.pictureSize.width > 0 ? full.pictureSize : undefined
                asynchronous: true
                mipmap: true
            }
            Image {
                id: largeImage
                anchors.fill: parent
                visible: GraphicsInfo.api === GraphicsInfo.Software && status === Image.Ready
                fillMode: Image.PreserveAspectCrop
                source: full.visible ? full.largePicture : ""
                asynchronous: true
                mipmap: true
            }
            Picture { picture: image }
            Picture {
                picture: largeImage
                opacity: largeImage.status === Image.Ready ? 1 : 0
                Behavior on opacity { NumberAnimation { duration: Theme.durationFast } }
            }
        }
        // Two fingers: larger and smaller about the point between them, moved
        // with it.
        PinchArea {
            anchors.fill: parent
            enabled: full.zoomable
            property real fromZoom: 1
            property point fromPan
            property point fromPoint
            onPinchStarted: (pinch) => {
                zooming.stop()
                fromZoom = full.zoom
                fromPan = full.pan
                fromPoint = full._fromMiddle(pinch.center)
            }
            // Not as a finger lifts: the middle jumps to the one that's left.
            onPinchUpdated: (pinch) => {
                if (pinch.pointCount >= 2)
                    full._zoomTo(fromZoom * pinch.scale, fromPoint, full._fromMiddle(pinch.center), fromZoom, fromPan)
            }
            // One finger: moves it about, closes it, goes in or out.
            MouseArea {
                objectName: "fullScreenTouch"
                anchors.fill: parent
                // Or what's under (the mini player's swipe) takes the finger over:
                // a modal popup doesn't keep that from happening.
                preventStealing: true
                property point pressedAt
                property point pressedPan
                property bool dragged: false
                // When and where the picture was tapped last: two of them close
                // by, and soon, are a double tap, however far apart the finger
                // lands.
                property double tappedAt: 0
                property point tapped
                onPressed: (mouse) => {
                    zooming.stop()
                    pressedAt = Qt.point(mouse.x, mouse.y)
                    pressedPan = full.pan
                    dragged = false
                }
                onPositionChanged: (mouse) => {
                    const dx = mouse.x - pressedAt.x
                    const dy = mouse.y - pressedAt.y
                    if (!dragged && Math.abs(dx) + Math.abs(dy) < Qt.styleHints.startDragDistance)
                        return
                    dragged = true
                    if (full.zoom > 1)
                        full._panTo(pressedPan.x + dx, pressedPan.y + dy)
                }
                // Beside the picture it goes back; on it, a second tap goes in or
                // out.
                onClicked: (mouse) => {
                    if (dragged)
                        return
                    if (!full.zoomable || !frame.contains(frame.mapFromItem(this, mouse.x, mouse.y))) {
                        full.close()
                        return
                    }
                    const now = Date.now()
                    if (now - tappedAt < 350 && Math.abs(mouse.x - tapped.x) + Math.abs(mouse.y - tapped.y) < Theme.dp(120)) {
                        tappedAt = 0
                        full._toggleZoom(Qt.point(mouse.x, mouse.y))
                    } else {
                        tappedAt = now
                        tapped = Qt.point(mouse.x, mouse.y)
                    }
                }
            }
        }
        // For one that fills the screen, with nothing beside it to tap.
        IconButton {
            objectName: "closePicture"
            visible: full.zoomable
            x: parent.width - width - Theme.insetRight - Theme.dp(8)
            y: Theme.insetTop + Theme.dp(8)
            opacity: full.progress
            iconName: "close"
            color: "#FFFFFF"
            // Seen over a light picture too.
            background: Rectangle { radius: width / 2; color: "#80000000" }
            onClicked: full.close()
        }
    }
}
