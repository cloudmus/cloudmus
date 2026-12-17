import QtQuick
import QtQuick.Effects
import Cloudmus.Mobile

// The main list reordered by its rows' grips: a finger there takes the row at
// once, the list under it neither scrolling nor hearing of a long press. The
// row lifts and follows the finger, the others part for it (the delegate asks
// shiftOf()), and near an edge the list scrolls by itself. What the drag comes
// to is Ui::QueueDrag's.
//
// Laid over the list, at its size.
Item {
    id: reorder

    required property ListView list
    // What's at the bottom of the list's height and not to be seen there.
    property real bottomInset: 0
    // Rows of one height, this one.
    readonly property real rowStep: Theme.rowHeight + Theme.dp(8)
    readonly property bool dragging: drag.state === QueueDrag.Dragging
    readonly property bool busy: drag.state !== QueueDrag.Idle
    // The rows' places are animated: not as the list takes over the order.
    readonly property bool animating: dragging || drag.state === QueueDrag.Waiting
                                      || drag.state === QueueDrag.Returning

    signal moveRequested(var uid, var beforeUid)

    function cancel() { drag.cancel() }
    function refuse(uid) { drag.refuse(uid) }

    // How far this row is from its place, to make room for the dragged one.
    function shiftOf(index) {
        if (!busy)
            return 0
        const from = drag.from
        const to = drag.to
        // Out of the list for a moment, on its way: its place is kept open.
        if (from < 0)
            return index >= to ? rowStep : 0
        if (from < to && index > from && index <= to)
            return -rowStep
        if (to < from && index >= to && index < from)
            return rowStep
        return 0
    }
    // Its row is the one in the air.
    function hides(index) { return busy && index === drag.from }

    property real _fingerY: 0
    // From the row's top to the finger.
    property real _grab: 0
    // What the lifted row shows: taken from its delegate, which the list may
    // destroy as it scrolls away.
    property var _row: ({})
    readonly property real _top: Math.max(0, Math.min(height - rowStep, _fingerY - _grab))

    function _retarget() {
        if (dragging)
            drag.to = Math.floor((list.contentY - list.originY + _top + rowStep / 2) / rowStep)
    }

    QueueDrag {
        id: drag
        model: reorder.list.model
        onMoveRequested: (uid, beforeUid) => reorder.moveRequested(uid, beforeUid)
        // Rows added or gone above: the finger is where it was.
        onRowsChanged: reorder._retarget()
    }
    Connections {
        target: reorder.list
        function onContentYChanged() { reorder._retarget() }
    }

    FrameAnimation {
        running: reorder.dragging
        onTriggered: {
            const list = reorder.list
            const zone = reorder.rowStep
            const above = zone - reorder._fingerY
            const below = reorder._fingerY - (reorder.height - reorder.bottomInset - zone)
            // -1 .. 1: the closer to the edge, the faster.
            const push = above > 0 ? -Math.min(1, above / zone) : below > 0 ? Math.min(1, below / zone) : 0
            if (push === 0)
                return
            const first = list.originY - list.topMargin
            const last = Math.max(first, list.originY + list.contentHeight + list.bottomMargin - list.height)
            const step = push * reorder.rowStep * 9 * Math.min(0.05, frameTime)
            list.contentY = Math.max(first, Math.min(last, list.contentY + step))
        }
    }

    Loader {
        id: lifted
        active: reorder.busy
        width: reorder.width
        height: reorder.rowStep
        y: reorder.dragging ? reorder._top
                            : reorder.list.originY + drag.to * reorder.rowStep - reorder.list.contentY
        Behavior on y {
            enabled: !reorder.dragging
            NumberAnimation { duration: 160; easing.type: Easing.OutCubic }
        }
        sourceComponent: Item {
            objectName: "draggedRow"
            Rectangle {
                anchors.fill: parent
                anchors.margins: Theme.dp(2)
                radius: Theme.dp(12)
                color: Theme.dark ? Theme.surface300 : Theme.surface200
                layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
                    && GraphicsInfo.api !== GraphicsInfo.Unknown
                layer.effect: MultiEffect {
                    autoPaddingEnabled: true
                    shadowEnabled: true
                    shadowColor: "#000000"
                    shadowOpacity: Theme.dark ? 0.55 : 0.28
                    shadowBlur: 0.7
                    shadowVerticalOffset: Theme.dp(4)
                }
            }
            TrackRow {
                anchors.fill: parent
                index: 0
                title: reorder._row.title
                artist: reorder._row.artist
                durationMs: reorder._row.durationMs
                coverUrl: reorder._row.coverUrl
                isCurrent: false
                cached: reorder._row.cached
                downloadProgress: reorder._row.downloadProgress
                liked: reorder._row.liked
                disliked: reorder._row.disliked
                unavailable: reorder._row.unavailable
                playedAt: reorder._row.playedAt
                showMenu: reorder._row.showMenu === true
                sourceIcon: reorder._row.sourceIcon || ""
                isVideo: reorder._row.isVideo === true
                dimmed: reorder._row.dimmed === true
                gripSpace: true
                grip: true
            }
        }
    }

    // The grips' column. A press off a grip goes on to the list as if this
    // weren't here.
    MouseArea {
        objectName: "gripArea"
        x: parent.width - width
        width: Theme.dp(40)
        height: parent.height
        preventStealing: true
        onPressed: (mouse) => {
            const list = reorder.list
            const item = list.itemAt(list.width / 2, list.contentY + mouse.y)
            if (!item || item.grip !== true) {
                mouse.accepted = false
                return
            }
            list.cancelFlick()
            reorder._fingerY = mouse.y
            reorder._grab = mouse.y - (item.y - list.contentY)
            const row = {
                title: item.title, artist: item.artist, durationMs: item.durationMs, coverUrl: item.coverUrl,
                cached: item.cached, downloadProgress: item.downloadProgress, liked: item.liked,
                disliked: item.disliked, unavailable: item.unavailable, playedAt: item.playedAt,
                showMenu: item.showMenu, sourceIcon: item.sourceIcon, isVideo: item.isVideo, dimmed: item.dimmed
            }
            // Not while the last move is waited for: the press is just taken.
            if (!reorder.busy || drag.state === QueueDrag.Settling || drag.state === QueueDrag.Returning) {
                reorder._row = row
                drag.start(item.index)
            }
        }
        onPositionChanged: (mouse) => {
            reorder._fingerY = mouse.y
            reorder._retarget()
        }
        onReleased: drag.release()
        onCanceled: drag.cancel()
    }
}
