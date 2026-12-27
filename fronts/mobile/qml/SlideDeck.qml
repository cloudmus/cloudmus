import QtQuick
import Cloudmus.Mobile

// Slides over the generated background (AuraBackground), its colors flowing
// from slide to slide: a picture, a title and the words, with the dots below.
// Wide (a phone on its side, a head unit) the picture is in the left half and
// the words in the right one with the dots under them. The slides glide with
// the finger or to a dot tapped; only the slide in view moves.
//
// What each slide's picture is, and what a button under the dots does, is the
// deck user's: see `artFor`, `artLoaded` and the default property. The
// introduction (OnboardingPage) and a release's slides (ReleaseDeck) use it.
Item {
    id: deck

    // [{ seed, title, text, ... }], at least one.
    property var slides: []
    // The slide's picture, as a Component whose item has `side` (its size) and
    // `running` (it moves): called as a slide comes near, and told to
    // artLoaded() once there.
    property var artFor: (slide) => null
    signal artLoaded(var item, var slide)
    // A page after the slides, over their room: the release's notes.
    property Component lastPage
    // The beginning of the objectNames inside, for tests.
    property string prefix: "deck"
    // What the system's bars cover (the deck may go under them) and what's
    // kept clear above for a button of the user's.
    property real insetTop: 0
    property real insetBottom: 0
    property real insetLeft: 0
    property real insetRight: 0
    property real topRoom: 0
    // Back and Next beside the dots.
    property bool stepButtons: false
    // Under the dots, as they are on each page: a button.
    default property alias controlItems: controlsColumn.data

    // The page in view, or being gone to: a slide, or the last page.
    property int current: 0
    readonly property int count: slides.length + (lastPage ? 1 : 0)
    readonly property bool onLast: current === count - 1
    readonly property bool wide: width > height * 1.1
    // A phone on its side, or less: what's kept clear around the words shrinks.
    readonly property bool low: height < Theme.dp(340)

    // Over to page `index`, gliding: the list's own flick, made for long
    // lists, threw a whole screen past in a blink.
    function goTo(index) {
        current = Math.max(0, Math.min(count - 1, index))
        const to = current * list.width
        const share = Math.min(1, Math.abs(to - list.contentX) / Math.max(1, list.width))
        settling.to = to
        settling.duration = Math.round(320 + 380 * share)
        settling.restart()
    }

    // Wide: the picture in the left part, the words in the right one with the
    // dots and the button under them. In a low room the words get more of it:
    // the picture shrinks first.
    readonly property real _margin: Theme.padding * 1.5
    readonly property real _bottomMargin: low ? Theme.dp(12) : _margin
    readonly property real _rightX: Math.round(width * (height < Theme.dp(360) ? 0.36 : 0.5))
    readonly property real _rightWidth: width - _rightX - insetRight - _margin

    AuraBackground {
        objectName: deck.prefix + "Aura"
        anchors.fill: parent
        // All of it in color: no edges dissolving into the window's.
        edgeFade: 0
        seed: deck.slides[Math.min(deck.current, deck.slides.length - 1)].seed
    }
    // A little darker at the bottom, under the words and the buttons.
    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: parent.height * 0.5
        gradient: Gradient {
            GradientStop { position: 0; color: "#00000000" }
            GradientStop { position: 1; color: "#59000000" }
        }
    }

    NumberAnimation {
        id: settling
        objectName: deck.prefix + "Settling"
        target: list
        property: "contentX"
        easing.type: Easing.OutCubic
    }

    // The pages side by side, page i at i × the width, the view `contentX`
    // along: no list of their own, whose origin moves as a turned screen lays
    // them out anew.
    Item {
        id: list
        objectName: deck.prefix + "Slides"
        anchors.fill: parent
        property real contentX: 0
        readonly property int count: deck.count
        // A screen turned: the page in view stays.
        onWidthChanged: if (!swipe.active) { settling.stop(); contentX = deck.current * width }

        // The pages follow the finger; let go, on to the next one if it went
        // a third of the way or was thrown, else back.
        property real _dragFrom: 0
        DragHandler {
            id: swipe
            target: null
            yAxis.enabled: false
            onActiveChanged: {
                if (active) {
                    settling.stop()
                    list._dragFrom = list.contentX
                    return
                }
                const position = list.contentX / Math.max(1, list.width)
                const velocity = centroid.velocity.x
                let index = Math.round(position)
                if (Math.abs(velocity) > Theme.dp(350))
                    index = velocity < 0 ? Math.ceil(position) : Math.floor(position)
                else if (position - deck.current > 0.33)
                    index = deck.current + 1
                else if (deck.current - position > 0.33)
                    index = deck.current - 1
                deck.goTo(index)
            }
            onTranslationChanged: {
                if (!active)
                    return
                const last = (deck.count - 1) * list.width
                let x = list._dragFrom - translation.x
                // Past either end it gives, but only a little.
                if (x < 0)
                    x *= 0.3
                else if (x > last)
                    x = last + (x - last) * 0.3
                list.contentX = x
            }
        }

        Repeater {
            model: deck.slides
            delegate: Item {
                id: slide
                required property var modelData
                required property int index
                width: list.width
                height: list.height
                x: index * list.width - list.contentX
                // Off the middle, -1 .. 1: the picture lags behind the words.
                readonly property real offset: Math.max(-1, Math.min(1, x / Math.max(1, width)))
                // Only what's in view, or coming into it.
                visible: x > -width && x < width

                // Clear of the status bar and what's above, the dots and the
                // button below; wide, the picture's half has the whole height.
                Item {
                    id: area
                    x: deck.insetLeft + deck._margin
                    y: deck.wide ? deck.insetTop + deck._margin : deck.insetTop + deck.topRoom
                    width: deck.wide ? deck._rightX - x - deck._margin : slide.width - x - deck.insetRight - deck._margin
                    height: deck.wide ? slide.height - y - deck.insetBottom - deck._bottomMargin
                                      : controlsColumn.y - Theme.dp(24) - y
                }
                // Wide: the words' room, over the dots.
                readonly property real wordsTop: deck.insetTop + deck.topRoom
                readonly property real wordsBottom: controlsColumn.y - (deck.low ? Theme.dp(12) : Theme.dp(28))
                // The words take more than there is room for at their size, or
                // than leaves the picture over them any: they're set smaller.
                readonly property real wordsRoom: deck.wide ? wordsBottom - wordsTop : area.height - Theme.dp(110)
                readonly property bool compact: titleProbe.contentHeight + Theme.dp(10) + textProbe.contentHeight > wordsRoom
                Text {
                    id: titleProbe
                    visible: false
                    width: wordsBox.width
                    text: slide.modelData.title
                    wrapMode: Text.WordWrap
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.dp(28)
                    font.weight: Font.Bold
                }
                Text {
                    id: textProbe
                    visible: false
                    width: wordsBox.width
                    text: slide.modelData.text
                    wrapMode: Text.WordWrap
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontTitle
                    lineHeight: 1.15
                }

                // The words are whole, whatever their length: the picture
                // takes what's left (none, if that's too little).
                readonly property real wordsY: deck.wide
                    ? Math.max(wordsTop, wordsBottom - wordsBox.height
                               - Math.max(0, (wordsBottom - wordsTop - wordsBox.height) * 0.35))
                    : Math.min(area.y + area.height * 0.64, area.y + area.height - wordsBox.height)
                readonly property real artRoom: deck.wide ? area.height
                    : Math.min(area.height * 0.62, wordsY - area.y - Theme.dp(8))
                readonly property real artSide: deck.wide
                    ? Math.min(area.height * 0.86, area.width * 0.9, Theme.dp(420))
                    : Math.min(area.width * 0.86, area.height * 0.56, Theme.dp(360), artRoom)
                readonly property bool artShown: artSide >= Theme.dp(64)
                // Looked at, or next to what is: its file is read then, once.
                property bool near: false
                readonly property bool nearView: Math.abs(index - deck.current) <= 1 || visible
                onNearViewChanged: if (nearView) near = true
                Component.onCompleted: near = nearView

                Loader {
                    objectName: deck.prefix + "Art_" + slide.index
                    width: slide.artSide
                    height: slide.artSide
                    active: slide.near && slide.artShown
                    // Further off than its slide: the neighbors' never peek in.
                    x: area.x + (area.width - width) / 2 + slide.offset * slide.width * 0.35
                    y: deck.wide ? area.y + (area.height - height) / 2
                                 : area.y + (slide.artRoom - height) / 2
                    opacity: Math.max(0, 1 - Math.abs(slide.offset) * 1.4)
                    scale: 1 - Math.abs(slide.offset) * 0.15
                    sourceComponent: deck.artFor(slide.modelData)
                    onLoaded: {
                        item.side = Qt.binding(() => slide.artSide)
                        item.running = Qt.binding(() => slide.index === deck.current && deck.visible
                                                         && Qt.application.state === Qt.ApplicationActive)
                        deck.artLoaded(item, slide.modelData)
                    }
                }

                Item {
                    id: wordsBox
                    width: deck.wide ? Math.min(deck._rightWidth, Theme.dp(460)) : Math.min(area.width, Theme.dp(420))
                    // Only if there's less room than the words take, they scroll.
                    height: Math.min(words.height, deck.wide ? slide.wordsBottom - slide.wordsTop : area.height)
                    x: deck.wide ? deck._rightX : area.x + (area.width - width) / 2
                    y: slide.wordsY
                    opacity: Math.max(0, 1 - Math.abs(slide.offset) * 1.5)
                    Flickable {
                        objectName: deck.prefix + "Words"
                        anchors.fill: parent
                        contentHeight: words.height
                        clip: contentHeight > height
                        interactive: contentHeight > height
                        boundsBehavior: Flickable.StopAtBounds
                        Column {
                            id: words
                            spacing: Theme.dp(10)
                            width: wordsBox.width
                            ShadowText {
                                objectName: deck.prefix + "Title"
                                width: parent.width
                                text: slide.modelData.title
                                horizontalAlignment: deck.wide ? Text.AlignLeft : Text.AlignHCenter
                                wrapMode: Text.WordWrap
                                color: "#FFFFFF"
                                font.family: Theme.fontFamily
                                font.pixelSize: Theme.dp(slide.compact ? 22 : 28)
                                font.weight: Font.Bold
                            }
                            ShadowText {
                                objectName: deck.prefix + "Text"
                                width: parent.width
                                text: slide.modelData.text
                                horizontalAlignment: deck.wide ? Text.AlignLeft : Text.AlignHCenter
                                wrapMode: Text.WordWrap
                                color: Qt.rgba(1, 1, 1, 0.9)
                                font.family: Theme.fontFamily
                                font.pixelSize: slide.compact ? Theme.dp(14) : Theme.fontTitle
                                lineHeight: slide.compact ? 1.05 : 1.15
                            }
                        }
                    }
                }
            }
        }

        // After the slides, in all of their room.
        Item {
            id: lastSlot
            visible: deck.lastPage !== null && x > -width && x < width
            width: list.width
            height: list.height
            x: deck.slides.length * list.width - list.contentX
            opacity: Math.max(0, 1 - Math.abs(Math.max(-1, Math.min(1, x / Math.max(1, width)))) * 1.5)
            Loader {
                objectName: deck.prefix + "LastPage"
                readonly property real room: parent.width - deck.insetLeft - deck.insetRight - deck._margin * 2
                width: Math.min(room, Theme.dp(720))
                x: deck.insetLeft + deck._margin + (room - width) / 2
                y: deck.wide ? deck.insetTop + deck._margin : deck.insetTop + deck.topRoom
                height: controlsColumn.y - Theme.dp(16) - y
                sourceComponent: deck.lastPage
            }
        }
    }

    Column {
        id: controlsColumn
        x: deck.wide ? deck._rightX : (parent.width - width) / 2
        y: parent.height - height - deck.insetBottom - deck._bottomMargin
        width: deck.wide ? Math.min(deck._rightWidth, Theme.dp(360))
                         : Math.min(parent.width - deck.insetLeft - deck.insetRight - deck._margin * 2, Theme.dp(380))
        spacing: deck.wide ? (deck.low ? Theme.dp(10) : Theme.dp(18)) : Theme.dp(22)

        // Where we are: the page in view a longer dash; Back and Next beside it.
        Item {
            width: parent.width
            height: deck.stepButtons ? Theme.touch : dots.height
            QuietButton {
                objectName: deck.prefix + "StepBack"
                anchors.left: parent.left
                visible: deck.stepButtons && deck.current > 0
                text: qsTr("Back")
                onClicked: deck.goTo(deck.current - 1)
            }
            Row {
                id: dots
                objectName: deck.prefix + "Dots"
                x: deck.wide && !deck.stepButtons ? 0 : (parent.width - width) / 2
                y: (parent.height - height) / 2
                spacing: Theme.dp(8)
                Repeater {
                    model: deck.count
                    delegate: Rectangle {
                        required property int index
                        readonly property bool shown: index === deck.current
                        width: shown ? Theme.dp(22) : Theme.dp(8)
                        height: Theme.dp(8)
                        radius: height / 2
                        color: Qt.rgba(1, 1, 1, shown ? 1 : 0.45)
                        Behavior on width { NumberAnimation { duration: Theme.durationPage; easing.type: Easing.OutCubic } }
                        TapHandler { onTapped: deck.goTo(index) }
                    }
                }
            }
            QuietButton {
                objectName: deck.prefix + "StepNext"
                anchors.right: parent.right
                visible: deck.stepButtons && !deck.onLast
                text: qsTr("Next")
                onClicked: deck.goTo(deck.current + 1)
            }
        }
    }
}
