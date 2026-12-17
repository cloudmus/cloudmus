import QtQuick
import QtQuick.Window
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Effects
import QtQuick.Layouts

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
    // goes between the two; a single tap closes it (a moment late, to be sure
    // no second one comes).
    property bool zoomable: false
    // It's there to be seen instead of the one in its place; not by one that
    // shows its picture whole inside, over a blurred copy of itself (a Cover not
    // `crop`ped): that one stays, as the picture comes out of the part of it that
    // is the picture, and goes back into it.
    readonly property bool away: visible && image.status === Image.Ready && !_inset
    // What the picture is of, bottom left, over it: maps of `target` ("artist",
    // "album", "track"), `icon` and `text` (Covers::ImageCaption::linesVariant()).
    // A tap on a line closes the picture and says which one (captionClicked).
    property var captionLines: []
    signal captionClicked(string target)
    // For a camera: the screen stays on, at full brightness (Ui::Platform).
    property QtObject screenKeeper: null

    // 0 in its place on the page, 1 over the screen.
    property real progress: 0
    property rect from
    property bool _awake: false
    // The place is a Cover that fits a picture that isn't square into itself, with
    // the rest of it a blurred copy: the picture comes out of where it lies in it.
    // For a place that isn't itself the Cover: whether the Cover in it fits.
    property bool originFits: origin.crop === false
    readonly property bool _inset: originFits && Math.abs(_aspect - 1) > 0.01
    on_AspectChanged: {
        // Known only once it's loaded, maybe after it set out.
        if (visible && progress < 1 && _inset)
            from = _place()
    }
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
    onWidthChanged: {
        _panTo(pan.x, pan.y)
        _screenChanged()
    }
    onHeightChanged: _screenChanged()
    // Turning the screen has Android make the window's surface anew, and what the
    // pictures drew with is gone: they're black, in this orientation and the one
    // back, till they're loaded again.
    property bool _fresh: true
    property bool _stale: false
    // The screen's size as last seen: the first one, from nothing, is no turn.
    property size _seenScreen: Qt.size(0, 0)
    function _reloadPictures() {
        _fresh = false
        _fresh = true
        _stale = false
    }
    function _screenChanged() {
        const turned = _seenScreen.width > 0 && _seenScreen.height > 0
        _seenScreen = Qt.size(width, height)
        if (!turned)
            return
        gliding.stop()
        _stale = true
        if (visible)
            _reloadPictures()
    }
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

    // Let go of on the move, it goes on and slows down as the lists do, each way
    // no further than its edge.
    FrameAnimation {
        id: gliding
        property point from
        property real speed: 0
        // Of `speed`, one long.
        property point way
        onTriggered: {
            const time = Math.min(elapsedTime, speed / Theme.flickDeceleration)
            const distance = speed * time - Theme.flickDeceleration * time * time / 2
            const x = full.pan.x
            const y = full.pan.y
            full._panTo(from.x + way.x * distance, from.y + way.y * distance)
            // At the edges already, or come to rest.
            if (time > 0 && full.pan.x === x && full.pan.y === y)
                stop()
        }
    }
    // `velocity` in pixels a second.
    function _glide(velocity) {
        const speed = Math.hypot(velocity.x, velocity.y)
        if (speed <= 0)
            return
        gliding.from = Qt.point(pan.x, pan.y)
        gliding.speed = Math.min(speed, Theme.flickMaxVelocity)
        gliding.way = Qt.point(velocity.x / speed, velocity.y / speed)
        gliding.restart()
    }
    function _holdStill() {
        zooming.stop()
        gliding.stop()
    }

    // Back to the whole of it, for a picture that's another one now.
    function unzoom() {
        _holdStill()
        zoom = 1
        pan = Qt.point(0, 0)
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
        _holdStill()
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
        // As it's seen: a place that's scaled (the cover that breathes) isn't as large as it says.
        const from = origin.mapToItem(full.parent, 0, 0)
        const to = origin.mapToItem(full.parent, origin.width, origin.height)
        const side = Math.min(to.x - from.x, to.y - from.y)
        const x = (from.x + to.x - side) / 2
        const y = (from.y + to.y - side) / 2
        // As wide and as high as the picture is in the square, not more.
        const w = _inset && _aspect < 1 ? side * _aspect : side
        const h = _inset && _aspect > 1 ? side / _aspect : side
        return Qt.rect(x + (side - w) / 2, y + (side - h) / 2, w, h)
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
        if (_stale)
            _reloadPictures()
        _holdStill()
        zoom = 1
        pan = Qt.point(0, 0)
        from = _place()
        keepAwake(true)
    }
    onAboutToHide: {
        // The page may have been laid out anew meanwhile (the screen turned).
        if (origin.visible)
            from = _place()
        gliding.stop()
        keepAwake(false)
    }
    // Coming and going too: the swipes under it stay off (Pictures).
    property bool _counted: false
    function _count(on) {
        if (on === _counted)
            return
        _counted = on
        Pictures._shown += on ? 1 : -1
    }
    onVisibleChanged: _count(visible)
    Component.onDestruction: {
        keepAwake(false)
        _count(false)
    }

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

            // On the way only, for its corners and the part of it that fills the
            // place: at rest the pictures are drawn as they are. (After the screen
            // turned, a picture drawn through the shader alone came out black.)
            readonly property bool shaded: GraphicsInfo.api !== GraphicsInfo.Software && full.progress < 1
            component Picture: Item {
                id: shown
                required property Image picture
                anchors.fill: parent
                visible: frame.shaded && picture.status === Image.Ready && opacity > 0
                // Made anew at each opening, and after the screen turned: one that has
                // lived through the window's surface being made again draws black.
                Loader {
                    anchors.fill: parent
                    active: full._fresh && full.visible
                    sourceComponent: ShaderEffect {
                        property var source: shown.picture
                        property real radius: full._inset ? 0 : full.originRadius * (1 - full.progress)
                        property size size: Qt.size(width, height)
                        property size part: frame.part
                        fragmentShader: "qrc:/shaders/picture.frag.qsb"
                    }
                }
            }
            Image {
                id: image
                anchors.fill: parent
                // At rest, or without a GPU: drawn as it is, its corners square.
                visible: !frame.shaded
                clip: true
                // One of a size of its own is square, and cached under how it's
                // filled: as the page has it.
                fillMode: full.pictureSize.width > 0 ? Image.Stretch : Image.PreserveAspectCrop
                // One of a size of its own (a QR code) is the page's: kept as it is.
                source: full._fresh || full.pictureSize.width > 0 ? full.picture : ""
                sourceSize: full.pictureSize.width > 0 ? full.pictureSize : undefined
                asynchronous: true
                // A cover's file isn't kept between openings: what was kept was black
                // once the screen had turned. One of a size of its own (a QR code) is
                // the page's own picture, drawn once for both.
                cache: full.pictureSize.width > 0
            }
            Image {
                id: largeImage
                anchors.fill: parent
                visible: !frame.shaded && status === Image.Ready
                clip: true
                fillMode: Image.PreserveAspectCrop
                source: full.visible && full._fresh ? full.largePicture : ""
                asynchronous: true
                cache: false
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
                full._holdStill()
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
                // a modal popup doesn't keep that from happening. The pinch's
                // second finger: see Pictures.
                preventStealing: true
                property point pressedAt
                property point pressedPan
                property bool dragged: false
                // The press stopped it on the move: no tap that closes it.
                property bool caught: false
                // Where the finger was of late, for how fast it lets go.
                property var trail: []
                function follow(mouse) {
                    const now = Date.now()
                    trail = trail.filter(at => now - at.time < 100)
                    trail.push({ time: now, x: mouse.x, y: mouse.y })
                }
                // None by a finger that stopped first.
                function velocity() {
                    const now = Date.now()
                    const late = trail.filter(at => now - at.time < 100)
                    if (late.length < 2)
                        return Qt.point(0, 0)
                    const first = late[0]
                    const last = late[late.length - 1]
                    const seconds = Math.max(1, last.time - first.time) / 1000
                    return Qt.point((last.x - first.x) / seconds, (last.y - first.y) / seconds)
                }
                // When and where the picture was tapped last: two of them close
                // by, and soon, are a double tap, however far apart the finger
                // lands.
                property double tappedAt: 0
                property point tapped
                // The first tap of a picture goes back once there's no second one.
                Timer {
                    id: closing
                    interval: 350
                    onTriggered: full.close()
                }
                onPressed: (mouse) => {
                    // A finger down again is the second tap, or something else.
                    closing.stop()
                    caught = gliding.running
                    full._holdStill()
                    trail = []
                    follow(mouse)
                    pressedAt = Qt.point(mouse.x, mouse.y)
                    pressedPan = full.pan
                    dragged = false
                }
                onPositionChanged: (mouse) => {
                    follow(mouse)
                    const dx = mouse.x - pressedAt.x
                    const dy = mouse.y - pressedAt.y
                    if (!dragged && Math.abs(dx) + Math.abs(dy) < Qt.styleHints.startDragDistance)
                        return
                    dragged = true
                    if (full.zoom > 1)
                        full._panTo(pressedPan.x + dx, pressedPan.y + dy)
                }
                onReleased: {
                    if (dragged && full.zoom > 1)
                        full._glide(velocity())
                }
                // A tap goes back, on the picture too, once no second one follows
                // it; two of them go in or out.
                onClicked: (mouse) => {
                    if (dragged)
                        return
                    // The one that caught it on the move is no tap.
                    if (caught)
                        return
                    // Not zoomable, or beside the picture: nothing to wait for.
                    if (!full.zoomable || !frame.contains(frame.mapFromItem(this, mouse.x, mouse.y))) {
                        full.close()
                        return
                    }
                    const now = Date.now()
                    if (now - tappedAt < 350 && Math.abs(mouse.x - tapped.x) + Math.abs(mouse.y - tapped.y) < Theme.dp(120)) {
                        tappedAt = 0
                        closing.stop()
                        full._toggleZoom(Qt.point(mouse.x, mouse.y))
                    } else {
                        tappedAt = now
                        tapped = Qt.point(mouse.x, mouse.y)
                        closing.restart()
                    }
                }
            }
        }
        // Over the picture, as little of it as it can: small text and no plate
        // under it, a shadow keeping it apart from what's light in the picture.
        Item {
            id: plate
            objectName: "pictureCaption"
            visible: full.captionLines.length > 0
            readonly property real _pad: Theme.dp(4)
            readonly property real _icon: Theme.dp(16)
            x: Theme.insetLeft + Theme.padding
            y: parent.height - Theme.insetBottom - Theme.padding - height
            width: lines.implicitWidth + _pad * 2
            height: lines.implicitHeight + _pad * 2
            opacity: full.progress
            // Text and icons as one: one shadow, under both.
            layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software && visible
            layer.effect: MultiEffect {
                autoPaddingEnabled: true
                shadowEnabled: true
                shadowColor: "#000000"
                shadowOpacity: 0.85
                shadowBlur: 0.5
                shadowVerticalOffset: Theme.dp(1)
            }
            // Taps on the plate aren't taps beside the picture.
            MouseArea { anchors.fill: parent }
            Column {
                id: lines
                x: plate._pad
                y: plate._pad
                Repeater {
                    model: full.captionLines
                    delegate: Item {
                        id: line
                        required property var modelData
                        required property int index
                        implicitWidth: row.implicitWidth
                        implicitHeight: Math.max(Theme.dp(26), row.implicitHeight)
                        RowLayout {
                            id: row
                            anchors.verticalCenter: parent.verticalCenter
                            spacing: Theme.dp(6)
                            IconImage {
                                Layout.preferredWidth: plate._icon
                                Layout.preferredHeight: plate._icon
                                source: "qrc:/icons/" + line.modelData.icon + ".svg"
                                sourceSize.width: plate._icon
                                sourceSize.height: plate._icon
                                color: "#FFFFFF"
                            }
                            Text {
                                objectName: "pictureCaptionLine"
                                // The plate takes the width of the longest, within the screen.
                                Layout.maximumWidth: full._roomWidth - Theme.padding * 2 - plate._pad * 2
                                    - plate._icon - Theme.dp(6)
                                text: line.modelData.text
                                color: line.index === 0 ? "#FFFFFF" : "#E6FFFFFF"
                                font.family: Theme.fontFamily
                                font.pixelSize: line.index === 0 ? Theme.fontBody : Theme.fontSmall
                                font.weight: line.index === 0 ? Font.DemiBold : Font.Normal
                                elide: Text.ElideRight
                                opacity: tap.pressed ? 0.6 : 1
                            }
                        }
                        MouseArea {
                            id: tap
                            objectName: "pictureCaptionTap"
                            // The whole row, beyond the text: a finger needs it.
                            anchors.fill: parent
                            onClicked: {
                                full.close()
                                full.captionClicked(line.modelData.target)
                            }
                        }
                    }
                }
            }
        }
    }
}
