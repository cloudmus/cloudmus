import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Effects
import QtQuick.Layouts

// What rises over the page from the bottom on a phone and comes from the right
// on a head unit, where a sheet wouldn't fit under its short screen: glass with
// a grip, taken back by a swipe towards the edge it came from. What's put in it
// is a column that scrolls. The track's details and the speakers are such.
Popup {
    id: sheet

    // What it's glass over.
    property Item behind
    default property alias body: content.data
    spacing: Theme.dp(4)
    readonly property bool wide: parent && parent.width > parent.height * 1.1

    parent: Overlay.overlay
    modal: true
    dim: true
    padding: 0
    bottomPadding: Theme.insetBottom
    // Room for the grip on the edge it came from, clear of what's in it.
    readonly property real _gripRoom: Theme.dp(16)
    topPadding: wide ? Theme.insetTop : _gripRoom
    leftPadding: wide ? _gripRoom : 0
    width: wide ? Math.min(parent.width * 0.5, Theme.dp(460)) : parent.width
    height: wide ? parent.height
                 : Math.min(parent.height * 0.86, content.implicitHeight + Theme.padding * 2 + _gripRoom + Theme.insetBottom)
    // As what's in it comes and goes it grows or shrinks to it, its bottom where
    // it was. Not while it comes up: it'd come up from nothing.
    Behavior on height {
        enabled: sheet.opened && !sheet.wide
        NumberAnimation { duration: Theme.durationPage; easing.type: Easing.OutCubic }
    }
    // Slid out by this share of its size. Not x and y themselves: an animation
    // would replace their bindings, and the sheet's height comes in later.
    property real slide: 1
    x: wide ? parent.width - width * (1 - slide) : 0
    y: wide ? 0 : parent.height - height * (1 - slide)

    enter: Transition {
        NumberAnimation {
            property: "slide"
            from: 1
            to: 0
            duration: Theme.durationPage
            easing.type: Easing.OutCubic
        }
    }
    exit: Transition {
        NumberAnimation {
            property: "slide"
            to: 1
            duration: Theme.durationPage
            easing.type: Easing.InCubic
        }
    }

    // What's behind goes black, and fades in and out with the sheet.
    Overlay.modal: Rectangle {
        color: "#80000000"
        Behavior on opacity { NumberAnimation { duration: Theme.durationPage; easing.type: Easing.OutCubic } }
    }

    // Frosted glass over what's behind, as the desktop's window is. Without a GPU
    // an effect shows nothing at all, the sheet included: then it's plain.
    readonly property bool _glass: behind !== null && background.hasGpu === true
    onAboutToShow: if (_glass) snapshot.scheduleUpdate()

    // What's behind, blurred anew as it changes while the sheet is up
    // (Theme.dynamicBlur, on by default). With that off, as it is when the sheet
    // comes, blurred once and kept: moving the sheet only moves that, and no list
    // scrolling or bars going under it make it blur every frame. In a quarter of
    // the pixels each way: a blur has no use for more, and from fewer it reaches
    // further.
    ShaderEffectSource {
        id: snapshot
        objectName: "sheetSnapshot"
        visible: false
        sourceItem: sheet._glass ? sheet.behind : null
        live: Theme.dynamicBlur && sheet.visible
        width: sheet.behind ? sheet.behind.width : 0
        height: sheet.behind ? sheet.behind.height : 0
        textureSize: Qt.size(width / 4, height / 4)
    }

    // Rounded where it meets what's behind, with a shadow that follows that edge.
    background: Item {
        // From an item: a Popup isn't one, and this can't be asked there.
        // Not known until the window is up: not to be taken for one, for an effect
        // to be made and taken away again.
        readonly property bool hasGpu: GraphicsInfo.api !== GraphicsInfo.Software && GraphicsInfo.api !== GraphicsInfo.Unknown

        Rectangle {
            id: sheetShape
            anchors.fill: parent
            color: Theme.surface100
            topLeftRadius: Theme.dp(20)
            topRightRadius: sheet.wide ? 0 : topLeftRadius
            bottomLeftRadius: sheet.wide ? topLeftRadius : 0
            layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software
            layer.effect: MultiEffect {
                autoPaddingEnabled: true
                shadowEnabled: true
                shadowColor: "#000000"
                shadowOpacity: 0.55
                shadowBlur: 0.7
            }
        }
        // Within that shape: drawn as a whole and cut to it.
        Item {
            id: glass
            anchors.fill: parent
            visible: sheet._glass
            clip: true
            layer.enabled: sheet._glass
            layer.effect: MultiEffect {
                maskEnabled: true
                maskSource: glassShape
                maskThresholdMin: 0.5
                maskSpreadAtMin: 1
            }
            MultiEffect {
                objectName: "sheetGlass"
                // What's under it, wherever it has got to.
                x: -sheet.x
                y: -sheet.y
                width: snapshot.width
                height: snapshot.height
                source: snapshot
                autoPaddingEnabled: false
                blurEnabled: true
                blur: 1
                blurMax: 64
                saturation: 0.2
            }
            Rectangle {
                anchors.fill: parent
                color: Theme.surface100
                opacity: Theme.dark ? 0.88 : 0.84
            }
        }
        // A grip at the edge it can be pushed back over: the top on a phone,
        // the left across a head unit's.
        Rectangle {
            objectName: "sheetHandle"
            x: sheet.wide ? Theme.dp(8) : (parent.width - width) / 2
            y: sheet.wide ? (parent.height - height) / 2 : Theme.dp(8)
            width: sheet.wide ? Theme.dp(4) : Theme.dp(40)
            height: sheet.wide ? Theme.dp(40) : Theme.dp(4)
            radius: width / 2
            color: Theme.inkTertiary
            opacity: 0.5
        }
        // The strip the grip is on, outside the content and its handlers: taken
        // by the grip, it moves the sheet as the content does.
        Item {
            objectName: "sheetGrip"
            width: sheet.wide ? sheet.leftPadding : parent.width
            height: sheet.wide ? parent.height : sheet.topPadding
            DragHandler {
                target: null
                enabled: !Popups.shown
                xAxis.enabled: sheet.wide
                yAxis.enabled: !sheet.wide
                property real velocity: 0
                property double movedAt: 0
                onActiveTranslationChanged: {
                    const distance = sheet.wide ? activeTranslation.x : activeTranslation.y
                    if (!active || distance === 0)
                        return
                    velocity = sheet.wide ? centroid.velocity.x : centroid.velocity.y
                    movedAt = Date.now()
                    slideBack.stop()
                    sheet.slide = Math.max(0, Math.min(1, distance / (sheet.wide ? sheet.width : sheet.height)))
                }
                // A finger that stopped before lifting hasn't thrown anything.
                onActiveChanged: if (!active) sheet._letGo(Date.now() - movedAt < 100 ? velocity : 0)
            }
        }
        // As the sheet's shape, for the mask: drawn only into a texture.
        Rectangle {
            id: glassShape
            anchors.fill: parent
            visible: false
            layer.enabled: sheet._glass
            topLeftRadius: sheetShape.topLeftRadius
            topRightRadius: sheetShape.topRightRadius
            bottomLeftRadius: sheetShape.bottomLeftRadius
        }
    }

    // A swipe towards the edge it came from takes it away, following the finger.
    // Far enough or thrown, it goes on; otherwise it comes back.
    readonly property real _dismissShare: 0.25
    readonly property real _dismissVelocity: Theme.dp(600)
    function _letGo(velocity) {
        if (slide > _dismissShare || velocity > _dismissVelocity) {
            close()
        } else {
            slideBack.to = 0
            slideBack.restart()
        }
    }
    NumberAnimation {
        id: slideBack
        target: sheet
        property: "slide"
        duration: Theme.durationFast
        easing.type: Easing.OutCubic
    }

    contentItem: ScrollArea {
        id: scroller
        // Down a phone: scrolled to the top, what's left of the finger's way moves
        // the sheet. Watched rather than grabbed, as the scrolling may have the
        // finger, from a layer over it all: a row would keep its press from what's
        // behind it, and this one has to see that too.
        Item {
            parent: scroller
            anchors.fill: parent
            z: 1

        PointHandler {
            id: pull
            enabled: !sheet.wide
            readonly property real threshold: Theme.dp(10)
            property real from: 0
            property bool following: false
            // Going sideways: the finger is on a slider, say, till it's lifted.
            property bool across: false
            property real velocity: 0
            property double movedAt: 0
            onPointChanged: {
                if (!active || across)
                    return
                const y = point.scenePosition.y
                if (!following && Math.abs(point.scenePosition.x - point.scenePressPosition.x) > threshold
                        && Math.abs(point.scenePosition.x - point.scenePressPosition.x)
                            > Math.abs(y - point.scenePressPosition.y)) {
                    across = true
                    return
                }
                const distance = y - from
                if (!scroller.atYBeginning || distance <= 0) {
                    from = y
                    if (following)
                        sheet.slide = 0
                    return
                }
                velocity = point.velocity.y
                movedAt = Date.now()
                if (!following) {
                    if (distance < threshold)
                        return
                    following = true
                    from = y
                    slideBack.stop()
                }
                sheet.slide = Math.min(1, (y - from) / sheet.height)
            }
            onActiveChanged: {
                if (active) {
                    across = false
                    from = point.scenePosition.y
                } else if (following) {
                    following = false
                    // A finger that stopped before lifting hasn't thrown anything.
                    sheet._letGo(Date.now() - movedAt < 100 ? velocity : 0)
                }
            }
        }
        }
        // Across a head unit's, back to the edge: the sheet goes with the finger.
        // Up and down is the list's: one or the other per touch, see AxisSwipe.
        AxisSwipe {
            objectName: "sheetSwipe"
            allowed: sheet.wide && !Popups.shown
            view: scroller
            onMoved: (distance) => {
                slideBack.stop()
                sheet.slide = Math.max(0, Math.min(1, distance / sheet.width))
            }
            onReleased: (velocity) => sheet._letGo(velocity)
        }

        contentWidth: width
        contentHeight: content.implicitHeight + Theme.padding * 2
        clip: true
        fadeColor: Theme.surface100
        // Glass isn't one color to fade into: the rows themselves go see-through,
        // where there's more beyond that edge.
        fadeShown: !sheet._glass
        layer.enabled: sheet._glass
        layer.effect: MultiEffect {
            autoPaddingEnabled: false
            maskEnabled: true
            maskSource: dissolve
            // Together: the mask's own alpha, from 0 to 1. A threshold of 0 lets
            // all of it through.
            maskThresholdMin: 0.5
            maskSpreadAtMin: 1
        }
        Item {
            id: dissolve
            parent: scroller
            anchors.fill: parent
            visible: false
            layer.enabled: sheet._glass

            readonly property real depth: Math.min(Theme.dp(28), height / 2)
            property real topDepth: scroller.contentY > scroller.originY + 1 ? depth : 0
            property real bottomDepth: scroller.contentY + scroller.height
                                       < scroller.originY + scroller.contentHeight - 1 ? depth : 0
            Behavior on topDepth { NumberAnimation { duration: 180 } }
            Behavior on bottomDepth { NumberAnimation { duration: 180 } }

            Rectangle {
                width: parent.width
                height: dissolve.topDepth
                gradient: Gradient {
                    GradientStop { position: 0.0; color: "#00FFFFFF" }
                    GradientStop { position: 1.0; color: "#FFFFFFFF" }
                }
            }
            Rectangle {
                y: dissolve.topDepth
                width: parent.width
                height: parent.height - dissolve.topDepth - dissolve.bottomDepth
                color: "#FFFFFFFF"
            }
            Rectangle {
                y: parent.height - height
                width: parent.width
                height: dissolve.bottomDepth
                gradient: Gradient {
                    GradientStop { position: 0.0; color: "#FFFFFFFF" }
                    GradientStop { position: 1.0; color: "#00FFFFFF" }
                }
            }
        }

        ColumnLayout {
            id: content
            // Under a swipe a row pressed at its start isn't pressed any more.
            enabled: !pull.following
            x: Theme.padding
            y: Theme.padding
            width: parent.width - Theme.padding * 2
            spacing: sheet.spacing
        }
    }
}
