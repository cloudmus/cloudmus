import QtQuick
import QtQuick.Shapes

// A chip with a pointer down at `tipX`, saying a value over what's being
// dragged: the desktop slider's value bubble. It pops in from its pointer's tip
// and out again with `shown`. Set `tipX` / `tipY` in the parent's coordinates;
// the chip keeps inside the parent, the pointer staying on the tip.
Item {
    id: bubble

    property string text
    property bool shown: false
    property real tipX: 0
    // Where the pointer's tip is, from the top of the parent.
    property real tipY: 0
    // Optional cap on text width before eliding (0 = unlimited).
    property real maxWidth: 0
    // When true, the chip sits below `tipY` with its pointer pointing up.
    property bool below: false

    readonly property real _pointer: Theme.dp(6)
    readonly property real _radius: Theme.dp(8)
    readonly property real _textWidth: maxWidth > 0 ? Math.min(label.implicitWidth, maxWidth) : label.implicitWidth
    readonly property real _chipWidth: _textWidth + Theme.dp(24)
    readonly property real _chipHeight: label.implicitHeight + Theme.dp(12)
    readonly property real _left: parent
        ? Math.max(0, Math.min(parent.width - _chipWidth, tipX - _chipWidth / 2)) : 0
    // 0 at rest out of sight, 1 shown; OutBack overshoots a little.
    property real _t: shown ? 1 : 0
    Behavior on _t {
        NumberAnimation {
            duration: 140
            easing.type: bubble.shown ? Easing.OutBack : Easing.InCubic
        }
    }

    visible: _t > 0
    x: _left
    y: below ? tipY : tipY - _chipHeight - _pointer
    width: _chipWidth
    height: _chipHeight + _pointer
    opacity: Math.min(1, _t)
    // Grows from the tip, rising a little as it appears.
    transform: [
        Scale {
            origin.x: bubble._pointerX
            origin.y: bubble.below ? 0 : bubble.height
            xScale: 0.6 + 0.4 * bubble._t
            yScale: xScale
        },
        Translate { y: (bubble.below ? -1 : 1) * (1 - bubble._t) * Theme.dp(4) }
    ]

    // The pointer's x on the chip, kept clear of the rounded corners.
    readonly property real _pointerX: Math.max(_radius + _pointer,
        Math.min(_chipWidth - _radius - _pointer, tipX - _left))

    Shape {
        anchors.fill: parent
        visible: !bubble.below
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: Theme.border
            strokeWidth: 1
            fillColor: Theme.surface400
            startX: bubble._radius
            startY: 0.5
            PathLine { x: bubble._chipWidth - bubble._radius; y: 0.5 }
            PathArc { x: bubble._chipWidth - 0.5; y: bubble._radius; radiusX: bubble._radius; radiusY: bubble._radius }
            PathLine { x: bubble._chipWidth - 0.5; y: bubble._chipHeight - bubble._radius }
            PathArc { x: bubble._chipWidth - bubble._radius; y: bubble._chipHeight - 0.5; radiusX: bubble._radius; radiusY: bubble._radius }
            PathLine { x: bubble._pointerX + bubble._pointer; y: bubble._chipHeight - 0.5 }
            PathLine { x: bubble._pointerX; y: bubble._chipHeight + bubble._pointer }
            PathLine { x: bubble._pointerX - bubble._pointer; y: bubble._chipHeight - 0.5 }
            PathLine { x: bubble._radius; y: bubble._chipHeight - 0.5 }
            PathArc { x: 0.5; y: bubble._chipHeight - bubble._radius; radiusX: bubble._radius; radiusY: bubble._radius }
            PathLine { x: 0.5; y: bubble._radius }
            PathArc { x: bubble._radius; y: 0.5; radiusX: bubble._radius; radiusY: bubble._radius }
        }
    }
    Shape {
        anchors.fill: parent
        visible: bubble.below
        preferredRendererType: Shape.CurveRenderer
        ShapePath {
            strokeColor: Theme.border
            strokeWidth: 1
            fillColor: Theme.surface400
            startX: bubble._radius
            startY: bubble._pointer + 0.5
            PathLine { x: bubble._pointerX - bubble._pointer; y: bubble._pointer + 0.5 }
            PathLine { x: bubble._pointerX; y: 0.5 }
            PathLine { x: bubble._pointerX + bubble._pointer; y: bubble._pointer + 0.5 }
            PathLine { x: bubble._chipWidth - bubble._radius; y: bubble._pointer + 0.5 }
            PathArc { x: bubble._chipWidth - 0.5; y: bubble._pointer + bubble._radius; radiusX: bubble._radius; radiusY: bubble._radius }
            PathLine { x: bubble._chipWidth - 0.5; y: bubble._pointer + bubble._chipHeight - bubble._radius }
            PathArc { x: bubble._chipWidth - bubble._radius; y: bubble._pointer + bubble._chipHeight - 0.5; radiusX: bubble._radius; radiusY: bubble._radius }
            PathLine { x: bubble._radius; y: bubble._pointer + bubble._chipHeight - 0.5 }
            PathArc { x: 0.5; y: bubble._pointer + bubble._chipHeight - bubble._radius; radiusX: bubble._radius; radiusY: bubble._radius }
            PathLine { x: 0.5; y: bubble._pointer + bubble._radius }
            PathArc { x: bubble._radius; y: bubble._pointer + 0.5; radiusX: bubble._radius; radiusY: bubble._radius }
        }
    }
    Text {
        id: label
        x: Theme.dp(12)
        y: (bubble.below ? bubble._pointer : 0) + Theme.dp(6)
        width: bubble._textWidth
        text: bubble.text
        textFormat: Text.PlainText
        elide: Text.ElideRight
        color: Theme.ink
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontBody
        font.weight: Font.DemiBold
    }
}
