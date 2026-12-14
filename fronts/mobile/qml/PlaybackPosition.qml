pragma Singleton
import QtQuick
import Cloudmus.Mobile

// One sampler keeps the full player and mini player in step. C++ latches
// replica reports on ambient beats; FrameAnimation supplies full-rate mobile
// estimates between reports when saving is off.
Item {
    id: position
    property QtObject source: null
    readonly property real positionMs: sampler.positionMs
    readonly property real bufferedMs: sampler.bufferedMs
    readonly property real durationMs: sampler.durationMs
    // After a seek, until the core's report and the sampler have both reached
    // it: a bar shows `landingMs` meanwhile, not where the track still is for a
    // moment (the sampler is set at once by the seek, but the core's still-old
    // report resets it, so it alone says nothing yet).
    property bool landing: false
    property real landingMs: 0
    signal resetApplied()
    Timer {
        id: landingTimeout
        interval: 1500
        onTriggered: position.landing = false
    }
    function _checkLanded() {
        if (!landing || !source)
            return
        if (Math.abs(source.positionMs - landingMs) < 1000 && Math.abs(positionMs - landingMs) < 1000) {
            landing = false
            landingTimeout.stop()
        }
    }
    onPositionMsChanged: _checkLanded()
    function reset() {
        if (source)
            sampler.reset(source.positionMs, source.durationMs,
                source.bufferedMs !== undefined ? source.bufferedMs : -1, source.playing === true)
        else
            sampler.reset(0, 0, -1, false)
    }
    function report() { sampler.setPosition(source ? source.positionMs : 0, source ? source.durationMs : 0) }
    function seek(nowPlaying, targetMs) {
        if (nowPlaying === source) {
            sampler.seek(Math.max(0, Math.min(source.durationMs, targetMs)))
            landingMs = Math.max(0, Math.min(source.durationMs, targetMs))
            landing = true
            landingTimeout.restart()
        }
        nowPlaying.seek(targetMs)
    }
    onSourceChanged: reset()
    PlaybackSampler {
        id: sampler
        enabled: position.source !== null && position.source.hasTrack === true && Theme.settled
        extrapolating: true
        onResetApplied: position.resetApplied()
    }
    Connections {
        target: position.source
        ignoreUnknownSignals: true
        function onPositionMsChanged() { position.report(); position._checkLanded() }
        function onPlayingChanged() { position.reset() }
        function onTrackChanged() { position.landing = false; position.reset() }
        function onTitleChanged() { position.reset() }
        function onHasTrackChanged() { position.reset() }
        function onDurationMsChanged() { sampler.setDuration(position.source.durationMs) }
        function onBufferedChanged() { sampler.setBuffered(position.source.bufferedMs) }
        function onBufferedMsChanged() { sampler.setBuffered(position.source.bufferedMs) }
    }
    FrameAnimation {
        running: position.source !== null && position.source.hasTrack === true
            && position.source.playing === true && Theme.settled && !PowerSaver.active
        onTriggered: sampler.frame()
    }
    function valueFor(nowPlaying) { return nowPlaying === source ? (landing ? landingMs : positionMs) : nowPlaying ? nowPlaying.positionMs : 0 }
    function bufferFor(nowPlaying) {
        return nowPlaying === source && PowerSaver.active ? bufferedMs
            : nowPlaying && nowPlaying.bufferedMs !== undefined ? nowPlaying.bufferedMs : -1
    }
    function durationFor(nowPlaying) {
        return nowPlaying === source && PowerSaver.active ? durationMs : nowPlaying ? nowPlaying.durationMs : 0
    }
}
