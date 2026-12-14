import QtQuick
import Cloudmus.Mobile

// The one loader for a round button or a round cover: a ring along its edge
// (lay it over the round thing, `anchors.fill: parent`; the desktop's
// Ui::CircularLoader is the same). Two modes: an arc going round while
// there's nothing to measure (`progress` < 0), or the ring filled clockwise
// from the top to `progress`. Where there's no round edge to run along (a
// rounded square, a line of text) it's the same loader, centred.
// What it looks like and how it moves: core/src/Loader/LoaderStyle.h.
Item {
    id: loader

    // 0..1, or -1: unknown.
    property real progress: -1
    property color color: Theme.accent
    property color trackColor: Qt.rgba(color.r, color.g, color.b, LoaderStyle.trackAlpha)
    property real lineWidth: LoaderStyle.lineWidth(Math.min(width, height))
    property bool running: true

    visible: running
    implicitWidth: Theme.dp(28)
    implicitHeight: Theme.dp(28)

    property real _sampledProgress: -1
    property bool _dirty: true
    readonly property bool _known: (PowerSaver.active ? _sampledProgress : progress) >= 0
    onProgressChanged: _dirty = true
    Component.onCompleted: _sampledProgress = progress
    // Eased, so that it doesn't jump by a track's share at a time.
    property real _shown: 0

    AmbientClock {
        id: clock
        running: loader.visible && loader.running && (!loader._known || loader._dirty
            || Math.abs(loader._shown - Math.min(1, Math.max(0, loader.progress))) > 0.0001)
        onTick: (dtMs) => {
            loader._sampledProgress = loader.progress
            loader._dirty = false
            if (loader.progress < 0)
                return
            const target = Math.min(1, Math.max(0, loader.progress))
            const next = LoaderStyle.ease(loader._shown, target, dtMs)
            loader._shown = Math.abs(next - target) < 0.0001 ? target : next
        }
    }

    Canvas {
        id: canvas
        anchors.fill: parent
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        // The arc going round is the whole canvas turning; a filled ring stays.
        rotation: loader._known ? 0 : LoaderStyle.spinAngle(clock.timeMs)
        Connections {
            target: loader
            function on_ShownChanged() { canvas.requestPaint() }
            function on_KnownChanged() { canvas.requestPaint() }
            function onColorChanged() { canvas.requestPaint() }
            function onTrackColorChanged() { canvas.requestPaint() }
            function onLineWidthChanged() { canvas.requestPaint() }
        }
        onPaint: {
            const context = getContext("2d")
            context.reset()
            const radius = Math.min(width, height) / 2 - loader.lineWidth / 2
            // Not laid out yet.
            if (radius <= 0)
                return
            context.lineWidth = loader.lineWidth
            context.strokeStyle = loader.trackColor
            context.beginPath()
            context.arc(width / 2, height / 2, radius, 0, Math.PI * 2)
            context.stroke()
            const from = -Math.PI / 2
            const sweep = loader._known ? Math.PI * 2 * loader._shown
                                        : LoaderStyle.spinSweepDeg * Math.PI / 180
            if (sweep <= 0)
                return
            context.strokeStyle = loader.color
            context.lineCap = "round"
            context.beginPath()
            context.arc(width / 2, height / 2, radius, from, from + sweep)
            context.stroke()
        }
    }
}
