pragma Singleton
import QtQuick
import Cloudmus.Mobile

// One estimate keeps the full player and mini player in step between core
// reports. Position and buffer data are published on the same ambient tick,
// so independent reports never add extra frames while saving power.
Item {
    id: position
    property QtObject source: null
    property real positionMs: 0
    property real bufferedMs: -1
    property real durationMs: 0
    property real _reportedAt: 0
    property real _base: 0
    property bool _seeking: false
    property bool _dirty: false
    signal resetApplied()

    function snapshot() {
        bufferedMs = source && source.bufferedMs !== undefined ? source.bufferedMs : -1
        durationMs = source ? source.durationMs : 0
    }
    function reset() {
        _base = source ? source.positionMs : 0
        _reportedAt = AmbientDriver.nowMs()
        positionMs = _base
        snapshot()
        _dirty = false
        resetApplied()
    }
    function report() {
        const now = AmbientDriver.nowMs()
        const expected = _base + (source.playing ? now - _reportedAt : 0)
        const immediate = _seeking || (!Theme.powerSaving
            && (!source.playing || Math.abs(source.positionMs - expected) > 1000))
        _base = source.positionMs
        _reportedAt = now
        _seeking = false
        _dirty = true
        if (immediate) {
            positionMs = _base
            snapshot()
            resetApplied()
        }
    }
    function seek(nowPlaying, targetMs) {
        if (nowPlaying === source) {
            _seeking = true
            _base = Math.max(0, Math.min(source.durationMs, targetMs))
            _reportedAt = AmbientDriver.nowMs()
            positionMs = _base
            resetApplied()
        }
        nowPlaying.seek(targetMs)
    }
    onSourceChanged: { _seeking = false; reset() }
    Connections {
        target: position.source
        ignoreUnknownSignals: true
        function onPositionMsChanged() { position.report() }
        function onPlayingChanged() { position.reset() }
        function onTrackChanged() { position.reset() }
        function onTitleChanged() { position.reset() }
        function onHasTrackChanged() { position.reset() }
        function onDurationMsChanged() { position._dirty = true }
        function onBufferedChanged() { position._dirty = true }
        function onBufferedMsChanged() { position._dirty = true }
    }
    Connections {
        target: Theme
        function onPowerSavingChanged() { position.reset() }
    }
    AmbientClock {
        id: clock
        running: position.source !== null && position.source.hasTrack === true
            && Theme.settled && (position.source.playing === true || position._dirty)
        onTick: {
            position.snapshot()
            position.positionMs = Math.max(0, Math.min(position.durationMs,
                position._base + (position.source.playing ? clock.timeMs - position._reportedAt : 0)))
            position._dirty = false
        }
    }
    function valueFor(nowPlaying) {
        return nowPlaying === source ? positionMs : nowPlaying ? nowPlaying.positionMs : 0
    }
    function bufferFor(nowPlaying) {
        return nowPlaying === source && Theme.powerSaving ? bufferedMs
            : nowPlaying && nowPlaying.bufferedMs !== undefined ? nowPlaying.bufferedMs : -1
    }
    function durationFor(nowPlaying) {
        return nowPlaying === source && Theme.powerSaving ? durationMs : nowPlaying ? nowPlaying.durationMs : 0
    }
}
