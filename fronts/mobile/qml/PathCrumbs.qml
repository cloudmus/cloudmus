import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl

// A path as a row of chips, from the top to where it is: a tap on one goes back
// to it. One longer than the row is shown by its end, and is swiped through to
// its beginning; it dissolves at an edge with more beyond it.
Item {
    id: crumbs

    // [{ title, path, icon }], the last one being where it is.
    property var parts: []
    // What's behind it, for the chips to dissolve into.
    property alias fadeColor: fade.color
    signal chosen(int index)

    implicitHeight: Theme.touch

    // Kept at its end, till it's swiped to look at the rest.
    property bool _following: true
    property real _startX: 0
    property real _finalX: 0
    // Of a change of the path: chips that come grow in as those that go shrink,
    // and the row slides to its new end with them.
    property real _progress: 1

    // Counted here, not bound: a binding to these may not have caught up yet in
    // the handler of their change.
    function _follow() {
        if (_following && !change.running)
            view.contentX = Math.max(0, view.contentWidth - view.width)
    }

    onPartsChanged: _sync()
    Component.onCompleted: _sync()

    // Only what's different comes and goes: the rest are the same chips.
    function _sync() {
        change.stop()
        _settle()
        let same = 0
        while (same < shown.count && same < parts.length
               && shown.get(same).path === parts[same].path && shown.get(same).title === parts[same].title)
            ++same
        if (same === shown.count && same === parts.length)
            return
        for (let gone = same; gone < shown.count; ++gone)
            shown.setProperty(gone, "leaving", true)
        for (let come = same; come < parts.length; ++come)
            shown.append({ title: parts[come].title, path: parts[come].path, icon: parts[come].icon || "",
                           leaving: false, entering: true })
        _following = true
        if (!visible) {
            _settle()
            _follow()
            return
        }
        let total = row.leftPadding + row.rightPadding
        for (let i = 0; i < shown.count; ++i) {
            if (!shown.get(i).leaving)
                total += chips.itemAt(i).fullWidth
        }
        _startX = view.contentX
        _finalX = Math.max(0, total - view.width)
        change.start()
    }
    function _settle() {
        for (let i = shown.count - 1; i >= 0; --i) {
            if (shown.get(i).leaving)
                shown.remove(i)
            else
                shown.setProperty(i, "entering", false)
        }
        _progress = 1
    }
    on_ProgressChanged: if (change.running && _following) view.contentX = _startX + (_finalX - _startX) * _progress

    NumberAnimation {
        id: change
        target: crumbs
        property: "_progress"
        from: 0
        to: 1
        duration: Theme.durationPage
        easing.type: Easing.OutCubic
        onFinished: {
            crumbs._settle()
            crumbs._follow()
        }
    }

    ListModel { id: shown }

    Flickable {
        id: view
        objectName: "pathCrumbsView"
        anchors.fill: parent
        clip: true
        contentWidth: row.implicitWidth
        contentHeight: height
        flickableDirection: Flickable.HorizontalFlick
        boundsBehavior: Flickable.StopAtBounds
        boundsMovement: Flickable.StopAtBounds
        maximumFlickVelocity: Theme.flickMaxVelocity
        flickDeceleration: Theme.flickDeceleration
        onMovementStarted: crumbs._following = false
        onWidthChanged: crumbs._follow()
        onContentWidthChanged: crumbs._follow()

        Row {
            id: row
            height: view.height
            leftPadding: Theme.dp(4)
            rightPadding: Theme.padding
            Repeater {
                id: chips
                model: shown
                delegate: Item {
                    id: crumb
                    required property int index
                    required property string title
                    required property string icon
                    required property bool leaving
                    required property bool entering
                    readonly property bool current: !leaving && index === shown.count - 1
                    readonly property real presence: leaving ? 1 - crumbs._progress : entering ? crumbs._progress : 1
                    readonly property real fullWidth: chip.x + chip.width
                    width: fullWidth * presence
                    height: row.height
                    opacity: presence
                    clip: presence < 1

                    IconImage {
                        id: separator
                        visible: crumb.index > 0
                        anchors.verticalCenter: parent.verticalCenter
                        source: "qrc:/icons/chevron_right.svg"
                        sourceSize: Qt.size(Theme.dp(18), Theme.dp(18))
                        width: Theme.dp(18)
                        height: Theme.dp(18)
                        color: Theme.inkTertiary
                    }
                    AbstractButton {
                        id: chip
                        objectName: "crumb_" + crumb.index
                        x: crumb.index > 0 ? separator.width : 0
                        // The finger has the row's whole height; the chip is lower.
                        height: parent.height
                        width: Math.ceil(face.implicitWidth) + leftPadding + rightPadding
                        leftPadding: Theme.dp(12)
                        rightPadding: Theme.dp(12)
                        topPadding: 0
                        bottomPadding: 0
                        topInset: (height - Theme.dp(34)) / 2
                        bottomInset: topInset
                        focusPolicy: Qt.NoFocus
                        // Where it is already: nowhere to go.
                        enabled: !crumb.current && !crumb.leaving
                        text: crumb.title
                        onClicked: crumbs.chosen(crumb.index)
                        readonly property color inkColor: crumb.current ? Theme.ink : Theme.inkSecondary

                        background: Rectangle {
                            radius: height / 2
                            color: crumb.current || (chip.down && ripple.flat) ? Theme.surface400 : Theme.surface300
                            Behavior on color { ColorAnimation { duration: Theme.durationPage } }
                            Ripple {
                                id: ripple
                                pressed: chip.pressed
                                pressX: chip.pressX
                                pressY: chip.pressY - chip.topInset
                                radius: parent.radius
                            }
                        }
                        contentItem: Item {
                            id: face
                            implicitWidth: label.x + label.width
                            IconImage {
                                id: picture
                                visible: crumb.icon !== ""
                                anchors.verticalCenter: parent.verticalCenter
                                source: visible ? "qrc:/icons/" + crumb.icon + ".svg" : ""
                                sourceSize: Qt.size(Theme.dp(18), Theme.dp(18))
                                width: Theme.dp(18)
                                height: Theme.dp(18)
                                color: chip.inkColor
                            }
                            Text {
                                id: label
                                x: picture.visible ? picture.width + Theme.dp(6) : 0
                                anchors.verticalCenter: parent.verticalCenter
                                // One long name leaves room for its neighbours.
                                width: Math.min(Math.ceil(implicitWidth), Theme.dp(200))
                                text: crumb.title
                                textFormat: Text.PlainText
                                elide: Text.ElideMiddle
                                maximumLineCount: 1
                                color: chip.inkColor
                                Behavior on color { ColorAnimation { duration: Theme.durationPage } }
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.fontSmall
                                font.weight: Font.DemiBold
                            }
                        }
                    }
                }
            }
        }
    }

    ScrollEdgeFade {
        id: fade
        view: view
        orientation: Qt.Horizontal
    }
}
