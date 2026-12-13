import QtQuick
import QtQuick.Effects
import Cloudmus.Mobile

// Android Material–style pull-to-refresh indicator styled with CloudMus's
// elevated surface, accent ring and AmbientClock/LoaderStyle spin. Keeps the
// list stationary (Flickable.StopAtBounds) and pulls a floating circular badge
// out from the top edge; releasing past the threshold emits triggered().
Item {
    id: root
    objectName: "pullToRefresh"

    required property Flickable view
    property bool enabled: true
    property bool refreshing: false
    property real topOffset: 0
    // Ensures empty or short vertical Flickables (ScrollArea) still accept a
    // downward overscroll pull.
    property bool forceVerticalFlick: true

    signal triggered()

    readonly property real triggerDistance: Theme.dp(64)
    readonly property real badgeSize: Theme.dp(42)
    readonly property real hiddenY: -badgeSize - Theme.dp(8)
    readonly property real restingY: topOffset + Theme.dp(14)

    readonly property real pullProgress: Math.max(0, Math.min(1, _pull / triggerDistance))
    readonly property bool armed: pullProgress >= 1
    readonly property bool pulling: _pulling && _pull > 0
    readonly property bool active: _active

    parent: view
    anchors.fill: parent
    z: 20

    // Stationary Android overscroll: contentY stays put while verticalOvershoot
    // reports the downward pull distance.
    Binding {
        target: root.view
        property: "boundsBehavior"
        value: Flickable.DragOverBounds
        when: root.enabled
    }
    Binding {
        target: root.view
        property: "boundsMovement"
        value: Flickable.StopAtBounds
        when: root.enabled
    }
    Binding {
        target: root.view
        property: "flickableDirection"
        value: Flickable.VerticalFlick
        when: root.enabled && root.forceVerticalFlick
    }

    property real _pull: 0
    property bool _pulling: false
    property bool _active: false
    property bool _minHold: false
    property bool _seenRefreshing: false
    property real _lastNonZeroPull: 0
    property double _lastNonZeroAt: 0
    property bool _wasArmed: false

    // Subtle scale pop when crossing the arming threshold.
    property real _armPop: 1.0
    SequentialAnimation {
        id: armPulse
        NumberAnimation {
            target: root
            property: "_armPop"
            to: 1.08
            duration: 90
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            target: root
            property: "_armPop"
            to: 1.0
            duration: 130
            easing.type: Easing.OutCubic
        }
    }

    function _pullY(raw) {
        const p = Math.max(0, Math.min(1, raw / triggerDistance))
        const extra = Math.max(0, raw - triggerDistance)
        const elastic = Theme.dp(28) * (1 - Math.exp(-extra / Theme.dp(60)))
        return hiddenY + (restingY - hiddenY) * Math.pow(p, 0.85) + elastic
    }

    function _syncPull() {
        if (!root.enabled || root._active || !root.view)
            return
        if (!root.view.draggingVertically)
            return
        const over = root.view.verticalOvershoot < 0 ? -root.view.verticalOvershoot : 0
        if (over > 0) {
            retractAnim.stop()
            dismissAnim.stop()
            _pulling = true
            _pull = over
            _lastNonZeroPull = over
            _lastNonZeroAt = Date.now()
            badge.y = _pullY(over)
            badge.opacity = Math.min(1, pullProgress * 1.45)
            badge.scale = (0.76 + 0.24 * Math.min(1, pullProgress * 1.25)) * _armPop
            if (armed && !_wasArmed) {
                _wasArmed = true
                armPulse.restart()
            } else if (!armed) {
                _wasArmed = false
            }
            spinner.requestPaint()
        } else if (_pulling) {
            _pull = 0
            _wasArmed = false
            badge.y = hiddenY
            badge.opacity = 0
            spinner.requestPaint()
        }
    }

    function _finishPull() {
        if (!_pulling)
            return
        // Guard against Flickable resetting verticalOvershoot to 0 right before
        // emitting draggingVerticallyChanged(false) on release.
        const recentPull = (_pull === 0 && Date.now() - _lastNonZeroAt < 40
            && root.view.contentY <= root.view.originY + 1) ? _lastNonZeroPull : _pull
        const shouldTrigger = root.enabled && !root._active && recentPull >= triggerDistance
        _pulling = false
        _pull = 0
        _lastNonZeroPull = 0
        _wasArmed = false

        if (shouldTrigger) {
            _active = true
            _minHold = true
            _seenRefreshing = root.refreshing
            minHoldTimer.restart()
            if (_seenRefreshing)
                fallbackTimer.stop()
            else
                fallbackTimer.restart()
            settleAnim.restart()
            spinner.requestPaint()
            root.triggered()
        } else {
            retractAnim.restart()
        }
    }

    function _maybeDismiss() {
        if (!_active || _minHold || root.refreshing)
            return
        if (!_seenRefreshing && fallbackTimer.running)
            return
        _active = false
        minHoldTimer.stop()
        fallbackTimer.stop()
        settleAnim.stop()
        dismissAnim.restart()
    }

    onRefreshingChanged: {
        if (!_active)
            return
        if (refreshing) {
            _seenRefreshing = true
            fallbackTimer.stop()
        } else {
            _maybeDismiss()
        }
    }

    onEnabledChanged: {
        if (!enabled && _pulling) {
            _pulling = false
            _pull = 0
            _lastNonZeroPull = 0
            _wasArmed = false
            retractAnim.restart()
        }
    }

    on_ArmPopChanged: {
        if (_pulling && _pull > 0)
            badge.scale = (0.76 + 0.24 * Math.min(1, pullProgress * 1.25)) * _armPop
    }

    Connections {
        target: root.view
        function onVerticalOvershootChanged() { root._syncPull() }
        function onDraggingVerticallyChanged() {
            if (root.view.draggingVertically)
                root._syncPull()
            else
                root._finishPull()
        }
    }

    // Keep the spinner visible long enough for an instant local refresh to
    // read as a confirmation rather than a single-frame flash.
    Timer {
        id: minHoldTimer
        interval: 380
        onTriggered: {
            root._minHold = false
            root._maybeDismiss()
        }
    }
    // If the triggered action never flips `refreshing` to true (local History,
    // cache recount, or already-offline no-op), dismiss cleanly anyway.
    Timer {
        id: fallbackTimer
        interval: 650
        onTriggered: root._maybeDismiss()
    }

    ParallelAnimation {
        id: settleAnim
        NumberAnimation {
            target: badge
            property: "y"
            to: root.restingY
            duration: Theme.durationFast
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            target: badge
            property: "opacity"
            to: 1
            duration: Theme.durationFast
        }
        NumberAnimation {
            target: badge
            property: "scale"
            to: 1
            duration: Theme.durationFast
            easing.type: Easing.OutCubic
        }
    }

    ParallelAnimation {
        id: retractAnim
        NumberAnimation {
            target: badge
            property: "y"
            to: root.hiddenY
            duration: Theme.durationFast
            easing.type: Easing.OutCubic
        }
        NumberAnimation {
            target: badge
            property: "opacity"
            to: 0
            duration: Theme.durationFast
        }
        NumberAnimation {
            target: badge
            property: "scale"
            to: 0.76
            duration: Theme.durationFast
        }
    }

    ParallelAnimation {
        id: dismissAnim
        NumberAnimation {
            target: badge
            property: "scale"
            to: 0
            duration: Theme.durationFast
            easing.type: Easing.InCubic
        }
        NumberAnimation {
            target: badge
            property: "opacity"
            to: 0
            duration: Theme.durationFast
            easing.type: Easing.InCubic
        }
        onFinished: {
            badge.y = root.hiddenY
            badge.scale = 1
        }
    }

    Item {
        id: badge
        objectName: "pullToRefreshBadge"
        x: Math.round((root.width - width) / 2)
        y: root.hiddenY
        width: root.badgeSize
        height: root.badgeSize
        opacity: 0
        visible: opacity > 0

        // Shadow on its own backdrop so the crisp arc stays outside the effect.
        Rectangle {
            anchors.fill: parent
            radius: width / 2
            color: Theme.dark ? Theme.surface300 : Theme.surface200
            border.width: 1
            border.color: root.armed || root.active
                ? Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, Theme.dark ? 0.55 : 0.4)
                : Theme.border
            Behavior on border.color { ColorAnimation { duration: Theme.durationFast } }
            layer.enabled: badge.visible && GraphicsInfo.api !== GraphicsInfo.Software
                && GraphicsInfo.api !== GraphicsInfo.Unknown
            layer.effect: MultiEffect {
                autoPaddingEnabled: true
                shadowEnabled: true
                shadowColor: "#000000"
                shadowOpacity: Theme.dark ? 0.45 : 0.22
                shadowBlur: 0.55
                shadowVerticalOffset: Theme.dp(3)
            }
        }

        AmbientClock {
            id: clock
            running: root.active && badge.visible
            onTick: spinner.requestPaint()
        }

        Canvas {
            id: spinner
            anchors.centerIn: parent
            width: Theme.dp(34)
            height: width
            onWidthChanged: requestPaint()
            onHeightChanged: requestPaint()
            Connections {
                target: Theme
                function onDarkChanged() { spinner.requestPaint() }
                function onAccentChanged() { spinner.requestPaint() }
            }
            onPaint: {
                const ctx = getContext("2d")
                ctx.reset()
                const cx = width / 2
                const cy = height / 2
                const stroke = Math.max(2, Theme.dp(2.7))
                const radius = Theme.dp(9.5)
                if (radius <= 0)
                    return

                ctx.lineWidth = stroke
                ctx.strokeStyle = Theme.accent
                ctx.fillStyle = Theme.accent

                if (root.active) {
                    // Spinning arc with gentle Material breathing, paced by
                    // LoaderStyle and PowerSaver via AmbientClock.
                    ctx.lineCap = "round"
                    const t = clock.timeMs
                    const baseRad = LoaderStyle.spinAngle(t) * Math.PI / 180
                    const breath = 0.5 - 0.5 * Math.cos((t % 1600) / 1600 * Math.PI * 2)
                    const sweep = (LoaderStyle.spinSweepDeg + breath * 130) * Math.PI / 180
                    const from = -Math.PI / 2 + baseRad
                    ctx.beginPath()
                    ctx.arc(cx, cy, radius, from, from + sweep)
                    ctx.stroke()
                    return
                }

                const p = root.pullProgress
                if (p <= 0.01)
                    return
                ctx.lineCap = "butt"
                const from = -Math.PI / 2 + p * Math.PI * 1.05
                const sweep = Math.max(0.25, p * Math.PI * 1.55)
                const end = from + sweep

                ctx.beginPath()
                ctx.arc(cx, cy, radius, from, end)
                ctx.stroke()

                // Native Android Material arrowhead: 90-degree apex (height == half-base).
                const arrowScale = Math.min(1, p * 1.35)
                const tipX = cx + Math.cos(end) * radius
                const tipY = cy + Math.sin(end) * radius
                const arrowHalf = Theme.dp(5.2) * arrowScale
                const arrowHeight = arrowHalf
                ctx.save()
                ctx.translate(tipX, tipY)
                // Tangent direction clockwise along the circle.
                ctx.rotate(end + Math.PI / 2)
                ctx.beginPath()
                ctx.moveTo(arrowHeight * 0.85, 0)
                ctx.lineTo(-arrowHeight * 0.15, -arrowHalf)
                ctx.lineTo(-arrowHeight * 0.15, arrowHalf)
                ctx.closePath()
                ctx.fill()
                ctx.restore()
            }
        }
    }
}
