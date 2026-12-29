import QtQuick

// A list that scrolls like Android's own: a fast swipe flies far, the ends
// stop it without a bounce, and its items dissolve at an edge with more beyond
// it. Every list of the front is one of these.
ListView {
    id: list

    // What's behind it, for the items to dissolve into.
    property alias fadeColor: edgeFade.color
    property bool pullRefreshEnabled: false
    property bool refreshing: false
    property real pullRefreshTopOffset: 0
    signal refreshRequested()

    // For a list with a header that comes or grows: it does it upwards, taking
    // what's on screen with it; the place from its top is kept instead.
    property bool keepsPlace: false
    property real fromTop: 0
    onContentYChanged: if (moving) fromTop = contentY - originY
    onOriginYChanged: if (keepsPlace && !moving) contentY = originY + fromTop

    boundsBehavior: Flickable.StopAtBounds
    boundsMovement: Flickable.StopAtBounds
    maximumFlickVelocity: Theme.flickMaxVelocity
    flickDeceleration: Theme.flickDeceleration
    pixelAligned: true

    ScrollEdgeFade {
        id: edgeFade
        // The view's, not its content's: it stays put as that scrolls.
        parent: list
        view: list
    }

    PullToRefresh {
        view: list
        enabled: list.pullRefreshEnabled
        refreshing: list.refreshing
        topOffset: list.pullRefreshTopOffset
        onTriggered: list.refreshRequested()
    }
}
