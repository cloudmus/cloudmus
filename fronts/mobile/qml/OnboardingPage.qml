import QtQuick
import Cloudmus.Mobile

// The first launch's slides: what CloudMus does and how to start, over the
// generated background (AuraBackground), its colors flowing from slide to
// slide. The last slide leads to the Library; Skip, Back or "Not now" just
// close them. Over the whole window, status bar too.
Item {
    id: page

    // Gone for good, the fade out done: Main.qml remembers it and drops the page.
    signal finished()
    signal libraryRequested()

    // The slide in view, or being gone to.
    property alias current: deck.current
    readonly property bool onLast: deck.onLast

    // Each slide's art, its words, and the background's seed.
    readonly property var slides: IntroSlides.slides

    function goTo(index) { deck.goTo(index) }
    function next() {
        if (onLast)
            openLibrary()
        else
            goTo(current + 1)
    }
    // The Library is opened under the slides, which then fade off it.
    function openLibrary() {
        if (leaving.running)
            return
        libraryRequested()
        close()
    }
    function close() {
        if (!leaving.running)
            leaving.start()
    }

    // Off when it comes under the fading start screen.
    property bool fadeIn: true
    opacity: fadeIn ? 0 : 1
    Component.onCompleted: if (fadeIn) entering.start()
    NumberAnimation {
        id: entering
        target: page
        property: "opacity"
        to: 1
        duration: Theme.durationPage
        easing.type: Easing.OutCubic
    }
    ParallelAnimation {
        id: leaving
        NumberAnimation { target: page; property: "opacity"; to: 0; duration: Theme.durationPage; easing.type: Easing.InCubic }
        NumberAnimation { target: page; property: "scale"; to: 1.04; duration: Theme.durationPage; easing.type: Easing.InCubic }
        onFinished: page.finished()
    }

    // Nothing under the slides is reached through them.
    MouseArea {
        anchors.fill: parent
        onWheel: (wheel) => wheel.accepted = true
    }

    SlideDeck {
        id: deck
        anchors.fill: parent
        prefix: "onboarding"
        slides: page.slides
        // The status bar, the navigation bar, and Skip above.
        insetTop: Theme.insetTop
        insetBottom: Theme.insetBottom
        insetLeft: Theme.insetLeft
        insetRight: Theme.insetRight
        topRoom: Theme.touch + Theme.spacing

        TextButton {
            objectName: "onboardingNext"
            width: parent.width
            height: Theme.touchLarge
            tint: page.onLast ? Theme.accentOnAura : Qt.rgba(1, 1, 1, 0.22)
            text: page.onLast ? qsTr("Open the Library") : qsTr("Next", "introduction")
            onClicked: page.next()
        }
    }

    QuietButton {
        objectName: "onboardingSkip"
        anchors.right: parent.right
        anchors.rightMargin: Theme.insetRight + Theme.spacing
        y: Theme.insetTop + Theme.spacing
        text: page.onLast ? qsTr("Not now") : qsTr("Skip")
        onClicked: page.close()
    }
}
