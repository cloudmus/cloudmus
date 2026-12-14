import QtQuick
import Cloudmus.Mobile

// Share the process timer while saving power so consumers draw together and
// rendering sleeps between beats. Otherwise follow the display's frames;
// short transitions keep Qt's usual animation driver.
Item {
    id: clock
    property bool running: false
    property real timeMs: 0
    signal tick(real dtMs)
    property real _lastMs: 0
    property bool _held: false

    function synchronize() {
        const hold = running && PowerSaver.active
        if (hold === _held)
            return
        _held = hold
        if (hold)
            CoreAmbientClock.acquire()
        else
            CoreAmbientClock.release()
    }
    onRunningChanged: {
        _lastMs = CoreAmbientClock.nowMs()
        synchronize()
    }
    Component.onCompleted: {
        _lastMs = CoreAmbientClock.nowMs()
        synchronize()
    }
    Component.onDestruction: {
        if (_held) {
            _held = false
            CoreAmbientClock.release()
        }
    }

    function step(nowMs) {
        const dt = Math.max(0, nowMs - _lastMs)
        _lastMs = nowMs
        timeMs = nowMs
        tick(dt)
    }
    FrameAnimation {
        running: clock.running && !PowerSaver.active
        onTriggered: clock.step(CoreAmbientClock.nowMs())
    }
    Connections {
        target: PowerSaver
        function onChanged() { clock._lastMs = CoreAmbientClock.nowMs(); clock.synchronize() }
    }
    Connections {
        target: CoreAmbientClock
        function onTick(nowMs) { if (clock.running && clock._held) clock.step(nowMs) }
    }
}
