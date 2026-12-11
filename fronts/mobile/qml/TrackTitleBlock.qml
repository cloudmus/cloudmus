import QtQuick
import QtQuick.Effects
import QtQuick.Window
import Cloudmus.Mobile

// The track's title and artist over the generated background, as one block that
// changes like a wipe in Star Wars: a soft-edged front crosses it and leaves the
// new text behind, left to right for what comes next (`direction` 1), right to
// left for what came before (-1). Only as far as the text goes.
//
// The layers and their masks stay on at rest, the mask wide open, the old text
// behind it. Layers switched on for a wipe come a frame late, and for that frame
// the new text shows whole. Without a GPU, where a mask doesn't work, one block
// fades into the other.
Item {
    id: root

    property string title
    property string artist
    property int direction: 1
    property color titleColor
    property color artistColor
    property int titleSize: Theme.fontTitle + Theme.dp(3)
    property int artistSize: Theme.fontBody
    property int titleWeight: Font.Bold
    property int duration: 600
    // The artist can be tapped.
    property bool artistLink: false
    signal artistTapped()
    // Held: the track is to be copied.
    property bool copyable: false
    signal held()

    readonly property bool wiping: wipe.running
    readonly property string currentTitle: incomingTitle.text
    readonly property string currentArtist: incomingArtist.text
    readonly property bool _masked: GraphicsInfo.api !== GraphicsInfo.Software

    // Its width is the layout's to give: a long title mustn't ask for more.
    implicitWidth: 0
    implicitHeight: incoming.implicitHeight

    Component.onCompleted: _showAtOnce()
    onTitleChanged: _gather()
    onArtistChanged: _gather()

    // Whether to show the change with no wipe: asked of Theme.settled as the
    // text changes, as by the time it's gathered the app may have caught up.
    property bool _atOnce: false
    function _gather() {
        if (!Theme.settled)
            _atOnce = true
        gathering.restart()
    }

    // A title and an artist come one after the other, over a process boundary
    // on Android: they go in one wipe.
    Timer {
        id: gathering
        interval: 30
        onTriggered: root._change()
    }

    function _showAtOnce() {
        outgoingTitle.text = incomingTitle.text = title
        outgoingArtist.text = incomingArtist.text = artist
        _startScrolling()
    }

    function _change() {
        const atOnce = _atOnce
        _atOnce = false
        if (title === incomingTitle.text && artist === incomingArtist.text)
            return
        wipe.stop()
        _progress = 1
        // Nothing to wipe away, or nothing to wipe to, or it changed while the
        // app was away: no wipe.
        if (atOnce || !Theme.settled || (incomingTitle.text === "" && incomingArtist.text === "") || (title === "" && artist === "")) {
            _showAtOnce()
            return
        }
        // Whatever was coming in is what the front now crosses. All in one go,
        // with the mask shut, between two frames.
        _direction = direction
        _titleKept = title === incomingTitle.text
        _artistKept = artist === incomingArtist.text
        _progress = 0
        // Where it had got to, for the old text not to jump as it goes.
        outgoingTitle.text = incomingTitle.text
        outgoingTitle.phase = scrollPhase
        outgoingArtist.text = incomingArtist.text
        outgoingArtist.phase = scrollPhase
        incomingTitle.text = title
        incomingArtist.text = artist
        wipe.start()
        _startScrolling()
    }

    // Lines that don't fit go back and forth as one: a single course for the two,
    // as long as the longer one's way takes, each going its own way along it. On
    // courses of their own, of different lengths, they'd drift apart.
    property int pauseMs: 1800
    property real speed: Theme.dp(36) // per second, on the longer way
    property real scrollPhase: 0
    readonly property real _longestWay: Math.max(incomingTitle.maxOffset, incomingArtist.maxOffset)
    readonly property int _wayDuration: Math.max(1, _longestWay / speed * 1000)
    // Settling first: the width changes every frame as the screen changes mode.
    on_LongestWayChanged: settling.restart()
    onVisibleChanged: _startScrolling()
    Timer {
        id: settling
        interval: 300
        onTriggered: root._startScrolling()
    }
    property real _scrollStart: 0
    function _startScrolling() {
        _scrollStart = CoreAmbientClock.nowMs()
        scrollPhase = 0
    }
    AmbientClock {
        id: scrolling
        running: root.visible && root._longestWay > 0
        onTick: {
            const way = root._wayDuration
            const pause = root.pauseMs
            const t = (timeMs - root._scrollStart) % (2 * (pause + way))
            const phase = t < pause ? 0 : t < pause + way ? (t - pause) / way
                : t < 2 * pause + way ? 1 : 1 - (t - 2 * pause - way) / way
            root.scrollPhase = (1 - Math.cos(Math.PI * phase)) / 2
        }
    }

    // A line whose text stays through a wipe isn't wiped: the old and the new
    // copy of it, each half there along the front, would make it flicker. It's
    // drawn by a layer of its own, with no mask, while the wipe lasts.
    property bool _titleKept: false
    property bool _artistKept: false
    readonly property bool _titleSteady: wipe.running && _titleKept
    readonly property bool _artistSteady: wipe.running && _artistKept

    property int _direction: 1
    property real _progress: 1
    NumberAnimation {
        id: wipe
        target: root
        property: "_progress"
        from: 0
        to: 1
        duration: root.duration
        easing.type: Easing.InOutSine
    }

    // Room around the text for its shadow, which the mask would cut off.
    readonly property real _pad: Theme.dp(6)
    readonly property real _maskWidth: Math.max(1, width + _pad * 2)
    readonly property real _span: Math.min(width, Math.max(outgoingTitle.contentWidth, outgoingArtist.contentWidth,
                                                           incomingTitle.contentWidth, incomingArtist.contentWidth))
                                  + _pad * 2
    readonly property real _soft: Math.max(Theme.dp(32), _span * 0.3)
    // Where the front has got to, in the mask: from its soft edge to its hard one
    // in the direction it's going, in from outside the text and out past it.
    readonly property real _front: _direction > 0
        ? _progress * (_span + _soft) - _soft
        : _span - _progress * (_span + _soft)

    // A solid part and a soft edge that move along, rather than a gradient with
    // moving stops: those misdraw when they meet at an end, as they do at the
    // very start of a wipe, and then the new text shows whole.
    Item {
        id: mask
        width: root._maskWidth
        height: root.height + root._pad * 2
        visible: false
        layer.enabled: root._masked
        // The new text shows where this is opaque, the old one where it isn't.
        // At rest that's everywhere the text is.
        Rectangle {
            color: "white"
            height: parent.height
            x: root._direction > 0 ? 0 : root._front + root._soft
            width: root._direction > 0 ? Math.max(0, root._front) : Math.max(0, parent.width - x)
        }
        Rectangle {
            x: root._front
            width: root._soft
            height: parent.height
            gradient: Gradient {
                orientation: Gradient.Horizontal
                GradientStop { position: 0; color: root._direction > 0 ? "#FFFFFFFF" : "#00FFFFFF" }
                GradientStop { position: 1; color: root._direction > 0 ? "#00FFFFFF" : "#FFFFFFFF" }
            }
        }
    }

    Item {
        objectName: "trackTitleHold"
        anchors.fill: parent
        visible: root.copyable
        TapHandler { onLongPressed: root.held() }
    }
    // Over the artist's line, a little taller than it for a finger.
    Item {
        objectName: "artistLink"
        z: 1
        x: -Theme.dp(8)
        y: incomingArtist.y - Theme.dp(6)
        width: Math.min(root.width, incomingArtist.contentWidth) + Theme.dp(16)
        height: incomingArtist.height + Theme.dp(12)
        visible: root.artistLink && incomingArtist.text !== ""
        TapHandler {
            id: artistTap
            onTapped: root.artistTapped()
            onLongPressed: root.held()
        }
        Ripple {
            pressed: artistTap.pressed
            pressX: artistTap.point.pressPosition.x
            pressY: artistTap.point.pressPosition.y
            radius: Theme.radius
            color: root.titleColor
        }
    }

    Column {
        objectName: "steadyLayer"
        width: root.width
        spacing: Theme.dp(2)
        MarqueeText {
            opacity: root._titleSteady ? 1 : 0
            phase: root.scrollPhase
            width: parent.width
            text: incomingTitle.text
            color: root.titleColor
            font: incomingTitle.font
        }
        MarqueeText {
            opacity: root._artistSteady ? 1 : 0
            phase: root.scrollPhase
            width: parent.width
            text: incomingArtist.text
            color: root.artistColor
            font: incomingArtist.font
        }
    }
    Item {
        objectName: "outgoingLayer"
        x: -root._pad
        y: -root._pad
        width: root._maskWidth
        height: mask.height
        opacity: root._masked ? 1 : 1 - root._progress
        layer.enabled: root._masked
        layer.smooth: true // for the panel scaling it on its way
        layer.effect: MultiEffect {
            maskEnabled: true
            maskInverted: true
            maskSource: mask
            // Follows the mask's whole soft edge rather than cutting it.
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1
        }
        Column {
            x: root._pad
            y: root._pad
            width: root.width
            spacing: Theme.dp(2)
            MarqueeText {
                id: outgoingTitle
                opacity: root._titleSteady ? 0 : 1
                width: parent.width
                color: root.titleColor
                font: incomingTitle.font
            }
            MarqueeText {
                id: outgoingArtist
                opacity: root._artistSteady ? 0 : 1
                width: parent.width
                color: root.artistColor
                font: incomingArtist.font
            }
        }
    }
    Item {
        x: -root._pad
        y: -root._pad
        width: root._maskWidth
        height: mask.height
        opacity: root._masked ? 1 : root._progress
        layer.enabled: root._masked
        layer.smooth: true // for the panel scaling it on its way
        layer.effect: MultiEffect {
            maskEnabled: true
            maskSource: mask
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1
        }
        Column {
            id: incoming
            x: root._pad
            y: root._pad
            width: root.width
            spacing: Theme.dp(2)
            MarqueeText {
                id: incomingTitle
                objectName: "incomingTitle"
                opacity: root._titleSteady ? 0 : 1
                phase: root.scrollPhase
                width: parent.width
                color: root.titleColor
                font.family: Theme.fontFamily
                font.pixelSize: root.titleSize
                font.weight: root.titleWeight
            }
            MarqueeText {
                id: incomingArtist
                objectName: "incomingArtist"
                opacity: root._artistSteady ? 0 : 1
                phase: root.scrollPhase
                width: parent.width
                color: root.artistColor
                font.family: Theme.fontFamily
                font.pixelSize: root.artistSize
            }
        }
    }
}
