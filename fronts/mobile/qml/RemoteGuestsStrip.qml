import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Effects

// Connected web-remote guests on the player chrome:
// - 0 guests: hidden.
// - 1..inlineLimit guests: horizontal row of animal icons; tapping opens the
//   action menu (Disconnect / Block) directly.
// - > inlineLimit guests: smoothly collapses into a single group icon. Tapping
//   it morphs open into an overlay grid of all guests and collapses back when
//   dismissed. When any guest acts while collapsed, the group icon morphs into
//   that guest's animal and pops upward with a ValueBubble.
Item {
    id: strip

    property QtObject remote
    property Item bubbleParent: null
    // Whether the host container is currently visible on screen; prevents
    // hidden strips (e.g. landscape Hero in portrait mode) from spawning
    // floating bubbles in a shared overlay parent.
    property bool hostVisible: true
    // Visual scale for tighter host slots (e.g. mini player).
    property real iconScale: 1.0

    readonly property var guests: remote && remote.connectedGuests ? remote.connectedGuests : []
    // What there is for the row: more guests than fit go into the group icon.
    property real maximumWidth: Infinity
    readonly property int inlineLimit: Math.min(remote && remote.inlineGuestLimit > 0 ? remote.inlineGuestLimit : 3,
                                                Math.max(1, 1 + Math.floor((maximumWidth - _badgeSize) / _rowStep)))
    readonly property int activityMs: remote && remote.activityDisplayMs > 0 ? remote.activityDisplayMs : 2000
    readonly property bool stacked: guests.length > inlineLimit
    readonly property bool hasGuests: guests.length > 0

    readonly property real _fullBadgeSize: Theme.dp(40)
    readonly property real _fullEmojiSide: Theme.dp(32)
    readonly property real _badgeSize: Math.round(_fullBadgeSize * iconScale)
    readonly property real _emojiSide: Math.round(_fullEmojiSide * iconScale)
    readonly property real _rowStep: Math.round(Theme.dp(42) * iconScale)
    readonly property real _headroom: Theme.dp(14)

    property string activeGuestId: ""
    property string activeGuestEmoji: ""
    property string _lastActiveEmoji: ""
    property string activityText: ""
    property bool activityShown: false
    property string _menuGuestId: ""
    property bool trayOpen: false

    // Those of the guests who play the sound along.
    readonly property var _speakerIds: (remote && remote.speakers ? remote.speakers : [])
        .filter((speaker) => !speaker.own).map((speaker) => speaker.id)
    readonly property var _loads: remote && remote.speakerLoads ? remote.speakerLoads : ({})
    readonly property var _inlineGuests: guests.slice(0, inlineLimit)

    visible: hasGuests || trayOverlay.visible
    implicitWidth: !hasGuests ? 0
        : (stacked ? _badgeSize : (guests.length - 1) * _rowStep + _badgeSize)
    implicitHeight: _headroom + _badgeSize

    onHostVisibleChanged: {
        if (!hostVisible) {
            activityTimer.stop()
            activityShown = false
            activeGuestId = ""
            activeGuestEmoji = ""
            trayOpen = false
        }
    }
    onStackedChanged: {
        if (!stacked && trayOpen)
            trayOpen = false
    }
    onGuestsChanged: {
        if (activeGuestId !== "" && !guests.some((g) => g.id === activeGuestId)) {
            activityShown = false
            activeGuestId = ""
            activeGuestEmoji = ""
        }
        if (trayOpen)
            trayOverlay.recomputeLayout()
    }

    function _isStrained(id) {
        return _loads[id] !== undefined && _loads[id].strained === true
    }

    function _openMenuFor(guestId, anchorItem) {
        _menuGuestId = guestId
        if (bubbleParent && anchorItem) {
            const p = anchorItem.mapToItem(bubbleParent, 0, anchorItem.height / 2)
            guestMenu.upwards = p.y > bubbleParent.height / 2
        } else {
            guestMenu.upwards = true
        }
        guestMenu.anchor = anchorItem
        guestMenu.open()
    }

    function _updateBubbleAnchor() {
        if (!activityShown || activeGuestId === "" || !bubbleParent)
            return
        if (trayOpen) {
            const idx = guests.findIndex((g) => g.id === activeGuestId)
            if (idx >= 0) {
                const top = trayOverlay.badgeTopCenterInParent(idx)
                const openBelow = top.y < Theme.dp(56)
                bubble.below = openBelow
                bubble.tipX = top.x
                bubble.tipY = openBelow ? top.y + _fullBadgeSize + Theme.dp(10) : top.y - Theme.dp(6)
            }
            return
        }
        if (stacked) {
            const localX = _badgeSize / 2
            const topMapped = strip.mapToItem(bubbleParent, localX, _headroom - Theme.dp(4))
            const openBelow = topMapped.y < Theme.dp(56)
            bubble.below = openBelow
            bubble.tipX = topMapped.x
            if (openBelow) {
                const botMapped = strip.mapToItem(bubbleParent, localX, _headroom + _badgeSize + Theme.dp(4))
                bubble.tipY = botMapped.y + Theme.dp(6)
            } else {
                bubble.tipY = topMapped.y - Theme.dp(6)
            }
            return
        }
        const slot = guests.findIndex((g) => g.id === activeGuestId)
        if (slot >= 0) {
            const localX = slot * _rowStep + _badgeSize / 2
            const topMapped = strip.mapToItem(bubbleParent, localX, _headroom - Theme.dp(4))
            const openBelow = topMapped.y < Theme.dp(56)
            bubble.below = openBelow
            bubble.tipX = topMapped.x
            if (openBelow) {
                const botMapped = strip.mapToItem(bubbleParent, localX, _headroom + _badgeSize + Theme.dp(4))
                bubble.tipY = botMapped.y + Theme.dp(6)
            } else {
                bubble.tipY = topMapped.y - Theme.dp(6)
            }
        }
    }

    Connections {
        target: strip.remote
        ignoreUnknownSignals: true
        function onGuestActivity(clientId, emoji, text) {
            if (!strip.hostVisible)
                return
            const idx = strip.guests.findIndex((g) => g.id === clientId)
            if (idx < 0)
                return
            const resolvedEmoji = emoji !== "" ? emoji : strip.guests[idx].emoji
            strip.activeGuestId = clientId
            strip.activeGuestEmoji = resolvedEmoji
            strip._lastActiveEmoji = resolvedEmoji
            strip.activityText = text
            strip.activityShown = true
            strip._updateBubbleAnchor()
            activityTimer.restart()
        }
    }

    Timer {
        id: activityTimer
        interval: strip.activityMs
        repeat: false
        onTriggered: {
            strip.activityShown = false
            strip.activeGuestId = ""
            strip.activeGuestEmoji = ""
        }
    }

    // Resting row (<= 3) or single group icon (> 3); hidden while the morphing tray owns drawing.
    Item {
        id: stripContent
        anchors.fill: parent
        visible: !trayOverlay.visible

        // Inline horizontal row when 1..inlineLimit guests are connected.
        Repeater {
            model: strip._inlineGuests
            delegate: AbstractButton {
                id: badge
                required property var modelData
                required property int index
                readonly property bool active: strip.activityShown && strip.activeGuestId === modelData.id

                objectName: "remoteGuestBadge_" + index
                x: strip.stacked ? 0 : index * strip._rowStep
                y: strip._headroom
                width: strip._badgeSize
                height: strip._badgeSize
                z: active ? 20 : index
                opacity: strip.stacked ? 0.0 : 1.0
                visible: opacity > 0.01
                enabled: !strip.stacked
                scale: strip.stacked ? 0.5 : (active ? 1.42 : (pressed ? 0.90 : 1.0))
                padding: 0
                focusPolicy: Qt.NoFocus

                Behavior on x { NumberAnimation { duration: 220; easing.type: Easing.OutCubic } }
                Behavior on opacity { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
                Behavior on scale {
                    NumberAnimation {
                        duration: badge.active ? 200 : 220
                        easing.type: badge.active ? Easing.OutBack : Easing.OutCubic
                    }
                }

                onClicked: strip._openMenuFor(modelData.id, badge)

                background: Item {
                    Ripple {
                        pressed: badge.pressed
                        pressX: badge.pressX
                        pressY: badge.pressY
                        radius: width / 2
                        color: "#FFFFFF"
                    }
                }
                contentItem: Item {
                    Image {
                        anchors.centerIn: parent
                        width: strip._emojiSide
                        height: strip._emojiSide
                        source: badge.modelData.emoji ? "image://emoji/" + encodeURIComponent(badge.modelData.emoji) : ""
                        sourceSize: Qt.size(strip._fullEmojiSide, strip._fullEmojiSide)
                        asynchronous: true
                        mipmap: true
                        fillMode: Image.PreserveAspectFit
                    }
                    SpeakerMark {
                        objectName: "remoteGuestSpeaker"
                        shown: strip._speakerIds.includes(badge.modelData.id)
                        strained: strip._isStrained(badge.modelData.id)
                    }
                }
            }
        }

        // Single group icon when > inlineLimit guests are connected.
        // Swaps to the active guest's animal emoji and pops up on activity.
        AbstractButton {
            id: groupButton
            objectName: "remoteGuestsGroup"
            readonly property bool active: strip.stacked && strip.activityShown && !strip.trayOpen
                && strip.activeGuestEmoji !== ""
            visible: opacity > 0.01
            enabled: strip.stacked
            x: 0
            y: strip._headroom
            width: strip._badgeSize
            height: strip._badgeSize
            z: active ? 20 : 10
            opacity: strip.stacked ? 1.0 : 0.0
            scale: !strip.stacked ? 0.5 : (active ? 1.42 : (pressed ? 0.90 : 1.0))
            padding: 0
            focusPolicy: Qt.NoFocus

            Behavior on opacity { NumberAnimation { duration: 180; easing.type: Easing.OutCubic } }
            Behavior on scale {
                NumberAnimation {
                    duration: groupButton.active ? 200 : 220
                    easing.type: groupButton.active ? Easing.OutBack : Easing.OutCubic
                }
            }

            onClicked: strip.trayOpen = true

            background: Item {
                Ripple {
                    pressed: groupButton.pressed
                    pressX: groupButton.pressX
                    pressY: groupButton.pressY
                    radius: width / 2
                    color: "#FFFFFF"
                }
            }
            contentItem: Item {
                IconImage {
                    anchors.centerIn: parent
                    source: "qrc:/icons/group.svg"
                    sourceSize: Qt.size(strip._fullEmojiSide, strip._fullEmojiSide)
                    width: strip._emojiSide
                    height: strip._emojiSide
                    color: "#FFFFFF"
                    opacity: groupButton.active ? 0.0 : 1.0
                    scale: groupButton.active ? 0.45 : 1.0
                    Behavior on opacity { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
                    Behavior on scale { NumberAnimation { duration: 160; easing.type: Easing.OutCubic } }
                }
                Image {
                    anchors.centerIn: parent
                    width: strip._emojiSide
                    height: strip._emojiSide
                    source: strip._lastActiveEmoji !== ""
                        ? "image://emoji/" + encodeURIComponent(strip._lastActiveEmoji) : ""
                    sourceSize: Qt.size(strip._fullEmojiSide, strip._fullEmojiSide)
                    asynchronous: true
                    mipmap: true
                    fillMode: Image.PreserveAspectFit
                    opacity: groupButton.active ? 1.0 : 0.0
                    scale: groupButton.active ? 1.0 : 0.45
                    Behavior on opacity { NumberAnimation { duration: 140; easing.type: Easing.OutCubic } }
                    Behavior on scale {
                        NumberAnimation {
                            duration: groupButton.active ? 180 : 160
                            easing.type: groupButton.active ? Easing.OutBack : Easing.OutCubic
                        }
                    }
                }
                // Whether any of them does.
                SpeakerMark {
                    objectName: "remoteGuestSpeaker"
                    shown: !groupButton.active && strip._speakerIds.length > 0
                    strained: strip._speakerIds.some((id) => strip._isStrained(id))
                }
            }
        }
    }

    // Morphing overlay in bubbleParent: expands smoothly from the single group
    // icon into the full grid of all guests and collapses back into it.
    Item {
        id: trayOverlay
        objectName: "remoteGuestsTray"
        parent: strip.bubbleParent ? strip.bubbleParent : strip
        anchors.fill: parent
        z: 30

        property real progress: strip.trayOpen ? 1 : 0
        Behavior on progress {
            NumberAnimation {
                duration: strip.trayOpen ? 220 : 180
                easing.type: strip.trayOpen ? Easing.OutCubic : Easing.InOutCubic
            }
        }
        visible: progress > 0.001

        property real collapsedX: 0
        property real collapsedY: 0
        property real collapsedW: strip._badgeSize
        property real collapsedH: strip._badgeSize
        property real expandedX: 0
        property real expandedY: 0
        property real expandedW: strip._fullBadgeSize
        property real expandedH: strip._fullBadgeSize
        property int cols: 1

        readonly property real _pad: Theme.dp(10)
        readonly property real _cellStep: strip._fullBadgeSize + Theme.dp(8)
        readonly property int _maxCols: 6
        readonly property int _maxRows: 4

        function recomputeLayout() {
            if (!parent)
                return
            const topLeft = strip.mapToItem(parent, 0, strip._headroom)
            collapsedX = topLeft.x
            collapsedY = topLeft.y
            collapsedW = strip._badgeSize
            collapsedH = strip._badgeSize

            const margin = Theme.dp(8)
            const availW = Math.max(strip._fullBadgeSize + _pad * 2, parent.width - margin * 2)
            const fitCols = Math.max(1, Math.floor((availW - _pad * 2 + Theme.dp(8)) / _cellStep))
            const count = Math.max(1, strip.guests.length)
            cols = Math.min(_maxCols, fitCols, count)
            const rows = Math.ceil(count / cols)
            const shownRows = Math.min(_maxRows, rows)
            expandedW = cols * strip._fullBadgeSize + Math.max(0, cols - 1) * Theme.dp(8) + _pad * 2
            expandedH = shownRows * strip._fullBadgeSize + Math.max(0, shownRows - 1) * Theme.dp(8) + _pad * 2
            const alignRight = collapsedX + collapsedW / 2 > parent.width * 0.6
            const alignCenter = !alignRight && collapsedX + collapsedW / 2 > parent.width * 0.35
            const rawX = alignRight
                ? collapsedX + collapsedW - expandedW
                : (alignCenter ? collapsedX + (collapsedW - expandedW) / 2 : collapsedX)
            expandedX = Math.max(margin, Math.min(rawX, parent.width - margin - expandedW))
            const openDown = collapsedY + collapsedH / 2 < parent.height / 2
            expandedY = openDown
                ? Math.max(margin, Math.min(collapsedY, parent.height - margin - expandedH))
                : Math.max(margin, Math.min(collapsedY + collapsedH - expandedH, parent.height - margin - expandedH))
        }

        function badgeTopCenterInParent(index) {
            const col = index % cols
            const row = Math.floor(index / cols)
            const ex = expandedX + _pad + col * _cellStep
            const ey = expandedY + _pad + row * _cellStep - trayFlick.contentY
            const x = collapsedX + (ex - collapsedX) * progress
            const y = collapsedY + (ey - collapsedY) * progress
            return Qt.point(x + strip._fullBadgeSize / 2, y - Theme.dp(4))
        }

        Connections {
            target: strip
            function onTrayOpenChanged() {
                if (strip.trayOpen)
                    trayOverlay.recomputeLayout()
            }
        }

        // Tap outside the tray to smoothly collapse back into the group icon.
        MouseArea {
            anchors.fill: parent
            enabled: strip.trayOpen
            onClicked: strip.trayOpen = false
        }

        Rectangle {
            id: trayCard
            x: trayOverlay.collapsedX + (trayOverlay.expandedX - trayOverlay.collapsedX) * trayOverlay.progress
            y: trayOverlay.collapsedY + (trayOverlay.expandedY - trayOverlay.collapsedY) * trayOverlay.progress
            width: trayOverlay.collapsedW + (trayOverlay.expandedW - trayOverlay.collapsedW) * trayOverlay.progress
            height: trayOverlay.collapsedH + (trayOverlay.expandedH - trayOverlay.collapsedH) * trayOverlay.progress
            radius: Theme.radius
            color: Qt.rgba(Theme.surface400.r, Theme.surface400.g, Theme.surface400.b, trayOverlay.progress)
            border.width: trayOverlay.progress > 0.05 ? 1 : 0
            border.color: Qt.rgba(Theme.border.r, Theme.border.g, Theme.border.b, trayOverlay.progress)

            layer.enabled: trayOverlay.progress > 0.2
                && GraphicsInfo.api !== GraphicsInfo.Software && GraphicsInfo.api !== GraphicsInfo.Unknown
            layer.effect: MultiEffect {
                autoPaddingEnabled: true
                shadowEnabled: true
                shadowColor: "#000000"
                shadowOpacity: 0.35 * trayOverlay.progress
                shadowBlur: 0.5
                shadowVerticalOffset: Theme.dp(2)
            }

            // Swallow clicks inside the card so they don't hit the outside scrim.
            MouseArea { anchors.fill: parent }

            Flickable {
                id: trayFlick
                anchors.fill: parent
                clip: trayOverlay.progress > 0.85
                contentWidth: width
                contentHeight: trayOverlay._pad * 2
                    + Math.ceil(Math.max(1, strip.guests.length) / trayOverlay.cols) * trayOverlay._cellStep - Theme.dp(8)
                interactive: contentHeight > height && trayOverlay.progress > 0.9

                Repeater {
                    model: strip.guests
                    delegate: AbstractButton {
                        id: trayBadge
                        required property var modelData
                        required property int index
                        readonly property bool active: strip.activityShown && strip.activeGuestId === modelData.id
                        readonly property int col: index % trayOverlay.cols
                        readonly property int row: Math.floor(index / trayOverlay.cols)
                        readonly property real startX: trayOverlay.collapsedX - trayCard.x
                        readonly property real startY: trayOverlay.collapsedY - trayCard.y
                        readonly property real endX: trayOverlay._pad + col * trayOverlay._cellStep
                        readonly property real endY: trayOverlay._pad + row * trayOverlay._cellStep

                        x: startX + (endX - startX) * trayOverlay.progress
                        y: startY + (endY - startY) * trayOverlay.progress
                        width: strip._badgeSize + (strip._fullBadgeSize - strip._badgeSize) * trayOverlay.progress
                        height: width
                        z: active ? 20 : index
                        opacity: Math.max(0, Math.min(1, (trayOverlay.progress - 0.1) / 0.9))
                        scale: (0.45 + 0.55 * trayOverlay.progress) * (active ? 1.42 : (pressed ? 0.90 : 1.0))
                        padding: 0
                        enabled: trayOverlay.progress > 0.7
                        focusPolicy: Qt.NoFocus

                        Behavior on scale {
                            enabled: trayOverlay.progress > 0.95
                            NumberAnimation { duration: trayBadge.active ? 200 : 220; easing.type: trayBadge.active ? Easing.OutBack : Easing.OutCubic }
                        }

                        onClicked: strip._openMenuFor(modelData.id, trayBadge)

                        background: Item {
                            Ripple {
                                pressed: trayBadge.pressed
                                pressX: trayBadge.pressX
                                pressY: trayBadge.pressY
                                radius: width / 2
                                color: Theme.ink
                            }
                        }
                        contentItem: Item {
                            Image {
                                anchors.centerIn: parent
                                width: strip._emojiSide + (strip._fullEmojiSide - strip._emojiSide) * trayOverlay.progress
                                height: width
                                source: trayBadge.modelData.emoji ? "image://emoji/" + encodeURIComponent(trayBadge.modelData.emoji) : ""
                                sourceSize: Qt.size(strip._fullEmojiSide, strip._fullEmojiSide)
                                asynchronous: true
                                mipmap: true
                                fillMode: Image.PreserveAspectFit
                            }
                            SpeakerMark {
                                objectName: "remoteGuestSpeaker"
                                shown: strip._speakerIds.includes(trayBadge.modelData.id)
                                strained: strip._isStrained(trayBadge.modelData.id)
                            }
                        }
                    }
                }
            }
        }
    }

    // Activity bubble floating in bubbleParent so it never clips.
    ValueBubble {
        id: bubble
        objectName: "remoteGuestActivityBubble"
        parent: strip.bubbleParent ? strip.bubbleParent : strip
        z: 40
        shown: strip.hostVisible && strip.activityShown
        text: strip.activityText
        maxWidth: Theme.dp(240)
    }

    // Action menu for a single guest (Disconnect / Block).
    DropMenu {
        id: guestMenu
        objectName: "remoteGuestMenu"
        upwards: true
        DropMenuItem {
            objectName: "remoteGuestIsSpeaker"
            readonly property bool speaker: strip._speakerIds.includes(strip._menuGuestId)
            available: strip.remote ? strip.remote.speakersAllowed : false
            iconName: "speaker"
            text: speaker ? qsTr("Stop playing as a speaker") : qsTr("Play as a speaker")
            onTriggered: if (strip.remote) strip.remote.setGuestIsSpeaker(strip._menuGuestId, !speaker)
        }
        DropMenuItem {
            objectName: "remoteGuestDisconnect"
            iconName: "logout"
            text: qsTr("Disconnect")
            onTriggered: if (strip.remote && strip._menuGuestId !== "") strip.remote.disconnectGuest(strip._menuGuestId)
        }
        DropMenuItem {
            objectName: "remoteGuestBlock"
            iconName: "block"
            text: qsTr("Block")
            onTriggered: if (strip.remote && strip._menuGuestId !== "") strip.remote.blockGuest(strip._menuGuestId)
        }
    }
}
