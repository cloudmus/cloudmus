import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// "What's New" (ViewModel::HighlightsScreen): the slides of this release over
// the generated background, then its notes; or the notes alone, as the Update
// page shows them, when there are no slides. Opened by Main.qml as the core
// opens it, once after an update and from the About page; leaving it closes it.
Page {
    id: page

    property QtObject backend
    property QtObject platform
    signal closeRequested()

    readonly property QtObject screen: backend ? backend.highlightsScreen : null
    readonly property bool loading: screen !== null && screen.loading === true
    readonly property string error: screen ? screen.error : ""
    readonly property bool slidesShown: !loading && screen !== null && screen.slides.length > 0
    // The slides' picture goes up to the window's edges, the status bar's too.
    readonly property bool auraUnderStatusBar: slidesShown
    readonly property bool auraSpansStatusBar: slidesShown

    // Gone from the stack by any way: the core's view is closed too.
    StackView.onRemoved: if (screen && screen.open === true) screen.close()

    background: Rectangle { color: Theme.surface0 }

    PageBar {
        id: bar
        visible: !page.slidesShown
        anchors.left: parent.left
        anchors.right: parent.right
        title: qsTr("What's New")
        onBackRequested: page.closeRequested()
    }

    // The slides, and the notes as their last page.
    Loader {
        id: deckLoader
        objectName: "whatsNewSlides"
        anchors.fill: parent
        anchors.topMargin: -Theme.insetTop
        anchors.leftMargin: -Theme.insetLeft
        anchors.rightMargin: -Theme.insetRight
        active: page.slidesShown
        sourceComponent: ReleaseDeck {
            id: deck
            objectName: "whatsNewDeck"
            slides: page.screen.slides
            notes: page.screen.notes
            stepButtons: false
            insetTop: Theme.insetTop
            insetBottom: Theme.pageInsetBottom
            insetLeft: Theme.insetLeft
            insetRight: Theme.insetRight
            topRoom: Theme.touch + Theme.spacing
            onSeen: page.screen.slidesSeen()

            TextButton {
                objectName: "whatsNewMain"
                width: parent.width
                height: Theme.touchLarge
                tint: deck.onLast ? Theme.accentOnAura : Qt.rgba(1, 1, 1, 0.22)
                text: deck.onLast ? qsTr("Done") : qsTr("Next", "introduction")
                onClicked: deck.onLast ? page.closeRequested() : deck.goTo(deck.current + 1)
            }
        }
    }
    QuietButton {
        objectName: "whatsNewSkip"
        visible: deckLoader.item !== null && !deckLoader.item.onLast
        anchors.right: parent.right
        anchors.rightMargin: Theme.spacing
        y: Theme.spacing
        text: qsTr("Skip")
        onClicked: page.closeRequested()
    }

    // The rest: under the bar, clear of the mini player.
    Item {
        anchors.top: bar.bottom
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Theme.pageInsetBottom
        visible: !page.slidesShown

        Column {
            objectName: "whatsNewLoading"
            anchors.centerIn: parent
            visible: page.loading
            spacing: Theme.padding
            CircularLoader {
                anchors.horizontalCenter: parent.horizontalCenter
                width: Theme.dp(40)
                height: Theme.dp(40)
            }
            Text {
                text: qsTr("Loading…")
                color: Theme.inkSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontBody
            }
        }

        Column {
            objectName: "whatsNewError"
            anchors.centerIn: parent
            width: parent.width - Theme.padding * 2
            visible: !page.loading && page.error !== ""
            spacing: Theme.padding
            Text {
                width: parent.width
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                text: page.error
                color: Theme.ink
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontTitle
            }
            TextButton {
                objectName: "whatsNewClose"
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("Close")
                onClicked: page.closeRequested()
            }
        }

        // No slides: the notes alone.
        ColumnLayout {
            anchors.fill: parent
            anchors.leftMargin: Theme.padding
            anchors.rightMargin: Theme.padding
            visible: !page.loading && page.error === ""
            spacing: Theme.spacing
            ReleaseNotes {
                objectName: "whatsNewNotes"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.topMargin: Theme.padding
                text: page.screen ? page.screen.notes : ""
            }
            TextButton {
                objectName: "whatsNewDone"
                Layout.alignment: Qt.AlignRight
                Layout.bottomMargin: Theme.padding
                text: qsTr("Done")
                tint: Theme.accent
                onClicked: page.closeRequested()
            }
        }
    }
}
