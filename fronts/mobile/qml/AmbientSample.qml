import QtQuick
import Cloudmus.Mobile

// Incoming reports can have their own cadence. Keep them off the scene until
// the shared ambient tick; ordinary mode continues to expose them immediately.
Item {
    id: sample
    property var value: null
    property var _sampled: null
    property bool _dirty: true
    property bool resetWithPlayback: false
    readonly property var shown: PowerSaver.active ? _sampled : value

    function latch() {
        // QVariantLists can reference a live QObject property. Copy plain data
        // so a later report cannot change the displayed snapshot between ticks.
        _sampled = value !== null && typeof value === "object"
            ? JSON.parse(JSON.stringify(value)) : value
        _dirty = false
    }
    onValueChanged: _dirty = true
    Component.onCompleted: latch()
    Connections {
        target: PowerSaver
        function onChanged() { sample.latch() }
    }
    Connections {
        target: PlaybackPosition
        function onResetApplied() { if (sample.resetWithPlayback) sample.latch() }
    }
    // Visibility may itself depend on the snapshot (an empty preload strip),
    // so pending data must also be sampled before such a control is visible.
    AmbientClock {
        running: PowerSaver.active && Theme.settled && sample._dirty
        onTick: sample.latch()
    }
}
