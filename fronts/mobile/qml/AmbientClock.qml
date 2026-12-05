import QtQuick
import Cloudmus.Mobile

// Saving power uses the UI's single 1000/FPS timer, so every consumer draws
// together and rendering sleeps between ticks. Otherwise FrameAnimation follows
// the display; short transitions keep Qt's usual animation driver.
Item {
    id: clock
    property bool running: false
    property real timeMs: 0
    signal tick(real dtMs)
    property real _lastMs: 0
    property bool _held: false

    function synchronize() {
        const hold = running && AmbientDriver.saving
        if (hold === _held)
            return
        _held = hold
        if (hold)
            AmbientDriver.acquire()
        else
            AmbientDriver.release()
    }
    onRunningChanged: {
        _lastMs = AmbientDriver.nowMs()
        synchronize()
    }
    Component.onCompleted: {
        _lastMs = AmbientDriver.nowMs()
        synchronize()
    }
    Component.onDestruction: {
        if (_held) {
            _held = false
            AmbientDriver.release()
        }
    }

    function step(nowMs) {
        const dt = Math.max(0, nowMs - _lastMs)
        _lastMs = nowMs
        timeMs = nowMs
        tick(dt)
    }
    FrameAnimation {
        running: clock.running && !AmbientDriver.saving
        onTriggered: clock.step(AmbientDriver.nowMs())
    }
    Connections {
        target: AmbientDriver
        function onSavingChanged() { clock.synchronize() }
        function onTick(nowMs) { if (clock.running && clock._held) clock.step(nowMs) }
    }
}
