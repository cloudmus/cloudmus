import QtQuick

// Keeps the swipes under a popup off while it's shown, coming and going too:
// it's what `Popups.shown` counts. In every popup a finger may swipe across.
QtObject {
    required property bool active

    property bool _counted: false
    function _count(on) {
        if (on === _counted)
            return
        _counted = on
        Popups._shown += on ? 1 : -1
    }
    onActiveChanged: _count(active)
    Component.onCompleted: _count(active)
    Component.onDestruction: _count(false)
}
