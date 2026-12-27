import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import Cloudmus.Mobile

// The first launch's slides: what CloudMus does and how to start, over the
// generated background (AuraBackground), its colors flowing from slide to
// slide. The pictures are drawn here from the app's own icons, and move only
// on the slide in view. The last slide leads to the Library; Skip, Back or
// "Not now" just close them. Over the whole window, status bar too.
Item {
    id: page

    property QtObject backend
    // The pictures drawn by the core, as on the desktop (IntroArt), instead of
    // the items below: an experiment, on the Developer page.
    property bool painted: false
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

    // What's white over the background, the pictures' parts.
    readonly property color glass: Qt.rgba(1, 1, 1, 0.16)
    readonly property color glassEdge: Qt.rgba(1, 1, 1, 0.38)

    component Disc: Rectangle {
        property real side
        width: side
        height: side
        radius: side / 2
    }
    // A white disc with an icon in it, in the background's warm accent.
    component Badge: Disc {
        id: badge
        property string iconSource
        property real iconShare: 0.52
        color: "#FFFFFF"
        IconImage {
            anchors.centerIn: parent
            source: badge.iconSource
            sourceSize.width: badge.side * badge.iconShare
            sourceSize.height: badge.side * badge.iconShare
            color: Theme.accentOnAura
        }
    }
    // Up and down a little, forever, while `running`.
    component Float: Item {
        id: floater
        property bool running: false
        property real amplitude: Theme.dp(6)
        property int period: 3200
        property real shift: 0
        transform: Translate { y: floater.shift }
        SequentialAnimation on shift {
            running: floater.running
            loops: Animation.Infinite
            NumberAnimation { from: -floater.amplitude; to: floater.amplitude; duration: floater.period / 2; easing.type: Easing.InOutSine }
            NumberAnimation { from: floater.amplitude; to: -floater.amplitude; duration: floater.period / 2; easing.type: Easing.InOutSine }
        }
    }

    // 1. The logo among clouds drifting by.
    Component {
        id: logoArt
        Item {
            id: art
            property real side
            property bool running
            Disc {
                anchors.centerIn: parent
                side: art.side * 0.72
                color: Qt.rgba(1, 1, 1, 0.12)
                SequentialAnimation on scale {
                    running: art.running
                    loops: Animation.Infinite
                    NumberAnimation { from: 0.92; to: 1.06; duration: 1600; easing.type: Easing.InOutSine }
                    NumberAnimation { from: 1.06; to: 0.92; duration: 1600; easing.type: Easing.InOutSine }
                }
            }
            Disc {
                anchors.centerIn: parent
                side: art.side * 0.52
                color: Qt.rgba(1, 1, 1, 0.14)
            }
            Repeater {
                // x, y (of the side, from the center), width, opacity, period.
                model: [
                    [-0.36, -0.30, 0.30, 0.55, 3600],
                    [0.34, -0.20, 0.22, 0.45, 4200],
                    [-0.30, 0.30, 0.20, 0.40, 3900],
                    [0.30, 0.32, 0.28, 0.60, 3300],
                ]
                delegate: Float {
                    required property var modelData
                    running: art.running
                    period: modelData[4]
                    width: art.side * modelData[2]
                    height: width * 5 / 8
                    x: art.width / 2 + art.side * modelData[0] - width / 2
                    y: art.height / 2 + art.side * modelData[1] - height / 2
                    ColorImage {
                        anchors.fill: parent
                        source: "qrc:/icons/cloud.svg"
                        sourceSize.width: 192
                        sourceSize.height: 120
                        color: "#FFFFFF"
                        opacity: modelData[3]
                    }
                }
            }
            Float {
                anchors.centerIn: parent
                width: art.side * 0.38
                height: width
                running: art.running
                amplitude: Theme.dp(4)
                Image {
                    anchors.fill: parent
                    source: "qrc:/icons/logo.svg"
                    sourceSize.width: width * 1.5
                    sourceSize.height: height * 1.5
                    smooth: true
                }
            }
        }
    }

    // 2. Sources going round the logo: the ones this app has, outside; the
    // phone, a folder and a song inside, the other way round.
    Component {
        id: sourcesArt
        Item {
            id: art
            property real side
            property bool running
            readonly property real outer: side * 0.45
            readonly property real inner: side * 0.28

            Disc {
                anchors.centerIn: parent
                side: art.outer * 2
                color: "transparent"
                border.color: page.glassEdge
                border.width: Theme.dp(1)
            }
            Disc {
                anchors.centerIn: parent
                side: art.inner * 2
                color: "transparent"
                border.color: page.glassEdge
                border.width: Theme.dp(1)
            }
            Disc {
                anchors.centerIn: parent
                side: art.side * 0.3
                color: page.glass
                border.color: page.glassEdge
                border.width: Theme.dp(1)
                Image {
                    anchors.centerIn: parent
                    width: parent.width * 0.6
                    height: width
                    source: "qrc:/icons/logo.svg"
                    sourceSize.width: width * 1.5
                    sourceSize.height: height * 1.5
                }
            }

            Item {
                id: outerOrbit
                anchors.fill: parent
                NumberAnimation on rotation {
                    running: art.running
                    from: 0
                    to: 360
                    duration: 48000
                    loops: Animation.Infinite
                }
                Repeater {
                    id: sources
                    model: page.backend ? page.backend.sources : null
                    delegate: Badge {
                        required property int index
                        required property var iconUrl
                        readonly property real angle: 2 * Math.PI * index / Math.max(1, sources.count) - Math.PI / 2
                        side: art.side * 0.18
                        x: art.width / 2 + Math.cos(angle) * art.outer - side / 2
                        y: art.height / 2 + Math.sin(angle) * art.outer - side / 2
                        rotation: -outerOrbit.rotation
                        iconSource: iconUrl ? iconUrl : "qrc:/icons/music_note.svg"
                    }
                }
            }
            Item {
                id: innerOrbit
                anchors.fill: parent
                NumberAnimation on rotation {
                    running: art.running
                    from: 360
                    to: 0
                    duration: 36000
                    loops: Animation.Infinite
                }
                Repeater {
                    model: ["smartphone", "folder", "music_note"]
                    delegate: Badge {
                        required property int index
                        required property string modelData
                        readonly property real angle: 2 * Math.PI * index / 3 + Math.PI / 6
                        side: art.side * 0.13
                        x: art.width / 2 + Math.cos(angle) * art.inner - side / 2
                        y: art.height / 2 + Math.sin(angle) * art.inner - side / 2
                        rotation: -innerOrbit.rotation
                        iconSource: "qrc:/icons/" + modelData + ".svg"
                    }
                }
            }
        }
    }

    // 3. Rings going out from the radio, on and on.
    Component {
        id: waveArt
        Item {
            id: art
            property real side
            property bool running
            property real phase: 0
            NumberAnimation on phase {
                running: art.running
                from: 0
                to: 1
                duration: 3000
                loops: Animation.Infinite
            }
            Repeater {
                model: 3
                delegate: Disc {
                    required property int index
                    readonly property real share: (art.phase + index / 3) % 1
                    anchors.centerIn: parent
                    side: art.side * 0.95
                    color: "transparent"
                    border.color: "#FFFFFF"
                    border.width: Theme.dp(2) / Math.max(0.3, scale)
                    scale: 0.36 + 0.64 * share
                    opacity: 0.75 * (1 - share)
                }
            }
            Disc {
                anchors.centerIn: parent
                side: art.side * 0.5
                color: page.glass
            }
            Badge {
                anchors.centerIn: parent
                side: art.side * 0.34
                iconShare: 0.5
                iconSource: "qrc:/icons/radio.svg"
            }
            // What plays, under it.
            Rectangle {
                anchors.horizontalCenter: parent.horizontalCenter
                y: parent.height / 2 + art.side * 0.28
                width: bars.width + Theme.dp(28)
                height: Theme.dp(34)
                radius: height / 2
                color: page.glass
                border.color: page.glassEdge
                border.width: Theme.dp(1)
                // In step with the rings: one clock for the whole picture.
                Row {
                    id: bars
                    anchors.centerIn: parent
                    height: Theme.dp(16)
                    spacing: Theme.dp(3)
                    Repeater {
                        model: [[2, 0.0], [3, 0.3], [2, 0.6], [1, 0.15]]
                        delegate: Rectangle {
                            required property var modelData
                            anchors.bottom: parent.bottom
                            width: Theme.dp(4)
                            radius: width / 2
                            color: "#FFFFFF"
                            height: bars.height * (0.3 + 0.7 * Math.abs(Math.sin(Math.PI * (art.phase * modelData[0] + modelData[1]))))
                        }
                    }
                }
            }
        }
    }

    // 4. Covers, the front one being saved.
    Component {
        id: offlineArt
        Item {
            id: art
            property real side
            property bool running
            readonly property real cover: side * 0.5

            Repeater {
                // x shift (of the side), rotation, fill.
                model: [[-0.17, -12, 0.20], [0.17, 11, 0.26]]
                delegate: Rectangle {
                    required property var modelData
                    width: art.cover
                    height: art.cover
                    radius: Theme.coverRadius
                    x: (art.width - width) / 2 + art.side * modelData[0]
                    y: (art.height - height) / 2 + Theme.dp(6)
                    rotation: modelData[1]
                    color: Qt.rgba(1, 1, 1, modelData[2])
                    border.color: page.glassEdge
                    border.width: Theme.dp(1)
                    IconImage {
                        anchors.centerIn: parent
                        source: "qrc:/icons/music_note.svg"
                        sourceSize.width: parent.width * 0.36
                        sourceSize.height: parent.width * 0.36
                        color: "#FFFFFF"
                        opacity: 0.8
                    }
                }
            }
            Float {
                width: art.cover
                height: art.cover
                x: (art.width - width) / 2
                y: (art.height - height) / 2 - Theme.dp(6)
                running: art.running
                Rectangle {
                    anchors.fill: parent
                    radius: Theme.coverRadius
                    color: "#FFFFFF"
                    IconImage {
                        anchors.centerIn: parent
                        source: "qrc:/icons/album.svg"
                        sourceSize.width: parent.width * 0.46
                        sourceSize.height: parent.width * 0.46
                        color: Theme.accentOnAura
                    }
                }
                // Being saved: round and round, then again.
                Item {
                    width: art.side * 0.24
                    height: width
                    x: parent.width - width * 0.62
                    y: parent.height - height * 0.62
                    Disc {
                        anchors.centerIn: parent
                        side: parent.width
                        color: Theme.accentOnAura
                        border.color: "#FFFFFF"
                        border.width: Theme.dp(3)
                    }
                    CircularLoader {
                        id: ring
                        anchors.fill: parent
                        anchors.margins: Theme.dp(6)
                        color: "#FFFFFF"
                        lineWidth: Theme.dp(3)
                        progress: 0
                        SequentialAnimation on progress {
                            running: art.running
                            loops: Animation.Infinite
                            NumberAnimation { from: 0; to: 1; duration: 2200; easing.type: Easing.InOutQuad }
                            PauseAnimation { duration: 700 }
                        }
                    }
                    IconImage {
                        anchors.centerIn: parent
                        source: ring.progress >= 1 ? "qrc:/icons/check.svg" : "qrc:/icons/file_download.svg"
                        sourceSize.width: parent.width * 0.42
                        sourceSize.height: parent.width * 0.42
                        color: "#FFFFFF"
                    }
                }
            }
            // No internet, and it plays on.
            Rectangle {
                x: (art.width - art.cover) / 2 - art.side * 0.17 - width * 0.5
                y: (art.height - art.cover) / 2 - height * 0.6
                width: Theme.dp(44)
                height: Theme.dp(44)
                radius: width / 2
                color: page.glass
                border.color: page.glassEdge
                border.width: Theme.dp(1)
                IconImage {
                    anchors.centerIn: parent
                    source: "qrc:/icons/cloud_off.svg"
                    sourceSize.width: Theme.dp(22)
                    sourceSize.height: Theme.dp(22)
                    color: "#FFFFFF"
                }
            }
        }
    }

    // 5. The Library, in a phone: a source is tapped.
    Component {
        id: startArt
        Item {
            id: art
            property real side
            property bool running
            // 0..1 over a tap: the finger comes down, the row lights up, and
            // it all settles again.
            property real tap: 0
            SequentialAnimation on tap {
                running: art.running
                loops: Animation.Infinite
                PauseAnimation { duration: 600 }
                NumberAnimation { from: 0; to: 1; duration: 900; easing.type: Easing.OutCubic }
                PauseAnimation { duration: 1200 }
                NumberAnimation { from: 1; to: 0; duration: 400 }
            }

            Float {
                id: phone
                anchors.centerIn: parent
                width: art.side * 0.6
                height: art.side * 0.95
                running: art.running
                amplitude: Theme.dp(4)
                readonly property real rowsTop: Theme.dp(42)
                readonly property real rowGap: Theme.dp(6)
                readonly property real rowHeight: (height - rowsTop - Theme.dp(14) - rowGap * 3) / 4
                Rectangle {
                    anchors.fill: parent
                    radius: Theme.dp(22)
                    color: page.glass
                    border.color: page.glassEdge
                    border.width: Theme.dp(1.5)
                }
                // The Library's bar.
                Rectangle {
                    x: Theme.dp(14)
                    y: Theme.dp(18)
                    width: parent.width * 0.4
                    height: Theme.dp(8)
                    radius: height / 2
                    color: Qt.rgba(1, 1, 1, 0.7)
                }
                Column {
                    x: Theme.dp(8)
                    y: phone.rowsTop
                    width: parent.width - Theme.dp(16)
                    spacing: phone.rowGap
                    Repeater {
                        model: ["smartphone", "cloud", "person", "folder"]
                        delegate: Rectangle {
                            id: row
                            required property int index
                            required property string modelData
                            readonly property bool picked: index === 1
                            width: parent.width
                            height: phone.rowHeight
                            radius: Theme.dp(10)
                            color: picked ? Qt.rgba(1, 1, 1, 0.12 + 0.83 * art.tap) : Qt.rgba(1, 1, 1, 0.12)
                            Disc {
                                id: icon
                                x: Theme.dp(8)
                                anchors.verticalCenter: parent.verticalCenter
                                side: Math.min(parent.height - Theme.dp(12), Theme.dp(34))
                                color: row.picked && art.tap > 0.5 ? Theme.accentOnAura : "#FFFFFF"
                                IconImage {
                                    anchors.centerIn: parent
                                    source: row.modelData === "cloud" ? "qrc:/icons/cloud.svg"
                                                                      : "qrc:/icons/" + row.modelData + ".svg"
                                    sourceSize.width: parent.width * 0.56
                                    sourceSize.height: parent.width * 0.56
                                    color: row.picked && art.tap > 0.5 ? "#FFFFFF" : Theme.accentOnAura
                                }
                            }
                            Column {
                                anchors.left: icon.right
                                anchors.leftMargin: Theme.dp(8)
                                anchors.right: parent.right
                                anchors.rightMargin: Theme.dp(10)
                                anchors.verticalCenter: parent.verticalCenter
                                spacing: Theme.dp(5)
                                Rectangle {
                                    width: parent.width * (0.8 - 0.12 * (row.index % 2))
                                    height: Theme.dp(6)
                                    radius: height / 2
                                    color: row.picked && art.tap > 0.5 ? Theme.accentOnAura : Qt.rgba(1, 1, 1, 0.75)
                                }
                                Rectangle {
                                    width: parent.width * 0.5
                                    height: Theme.dp(5)
                                    radius: height / 2
                                    color: row.picked && art.tap > 0.5 ? Qt.rgba(0.8, 0.3, 0.15, 0.5) : Qt.rgba(1, 1, 1, 0.4)
                                }
                            }
                        }
                    }
                }
                // The finger's touch, on the row picked.
                Disc {
                    side: art.side * 0.2
                    x: parent.width * 0.62 - side / 2
                    y: phone.rowsTop + phone.rowHeight * 1.5 + phone.rowGap - side / 2
                    color: "transparent"
                    border.color: "#FFFFFF"
                    border.width: Theme.dp(2.5)
                    scale: 0.4 + 0.8 * art.tap
                    opacity: art.tap > 0 ? 0.9 * (1 - art.tap) + 0.1 : 0
                }
            }
        }
    }

    Component {
        id: paintedArt
        Item {
            id: art
            property real side
            property bool running
            property string name
            IntroArt {
                id: picture
                anchors.centerIn: parent
                width: Math.ceil(art.side * reach * 2)
                height: width
                art: art.name
                side: art.side
                accent: Theme.accentOnAura
                function collectIcons() {
                    const urls = []
                    for (let i = 0; i < icons.count; ++i) {
                        const item = icons.itemAt(i)
                        if (item)
                            urls.push(item.iconUrl ? String(item.iconUrl) : "")
                    }
                    sourceIcons = urls
                }
                // Only for what the sources' rows say.
                Repeater {
                    id: icons
                    model: page.backend ? page.backend.sources : null
                    onCountChanged: picture.collectIcons()
                    delegate: Item {
                        required property var iconUrl
                        onIconUrlChanged: picture.collectIcons()
                    }
                }
                FrameAnimation {
                    running: art.running
                    onTriggered: picture.time += frameTime * 1000
                }
            }
        }
    }

    readonly property var _arts: ({ logo: logoArt, sources: sourcesArt, wave: waveArt, offline: offlineArt, start: startArt })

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
        artFor: (slide) => page.painted ? paintedArt : page._arts[slide.art]
        onArtLoaded: (item, slide) => {
            if (page.painted)
                item.name = slide.art
        }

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
