import QtQuick

// A tap on something that changes at once and lies in a page that scrolls. Qt's
// own takes three swipes for one: a short one, as the page goes by the finger's
// speed before the finger is out of a tap's reach; one whose last way comes with
// the finger already up; and a touch that only stops a page still going.
TapHandler {
    id: tap

    // Instead of `tapped`.
    signal confirmed()

    readonly property real _reach: Theme.dp(10)
    // How long after the page last went a touch is still one that stopped it.
    readonly property int _stopping: 120
    property Flickable _view: null
    property double _scrolledAt: 0
    property bool _strayed: false

    function _findView() {
        let item = parent
        while (item && !(item instanceof Flickable))
            item = item.parent
        _view = item
    }
    function _far(point) {
        return Math.abs(point.scenePosition.x - point.scenePressPosition.x) > _reach
            || Math.abs(point.scenePosition.y - point.scenePressPosition.y) > _reach
    }

    Component.onCompleted: _findView()
    onParentChanged: _findView()
    onPressedChanged: if (pressed) _strayed = Date.now() - _scrolledAt < _stopping
    onPointChanged: if (pressed && _far(point)) _strayed = true
    onTapped: (point) => {
        if (!_strayed && !_far(point))
            confirmed()
    }

    property Connections _scrolling: Connections {
        target: tap._view
        function onContentYChanged() {
            tap._scrolledAt = Date.now()
            if (tap.pressed)
                tap._strayed = true
        }
    }
}
