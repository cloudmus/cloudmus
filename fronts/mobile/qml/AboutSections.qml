import QtQuick
import QtQuick.Layouts

// What there is to read about an artist or an album, in the header of their
// tracks: a description, a long one folded behind "Show more", and links that
// open in the browser. What's missing takes no room.
ColumnLayout {
    id: about

    property string text: ""
    // Rows of { title, url, kind }: a list model or a plain list.
    property var links: null
    property int linkCount: 0
    // The artist's own page at the service.
    property string artistPageUrl: ""

    Layout.fillWidth: true
    spacing: 0

    Panel {
        id: description
        objectName: "aboutDescription"
        color: "transparent"
        padding: 0
        spacing: 0
        property bool expanded: false
        // What it showed stays while it folds away.
        property string shownText: ""
        Connections {
            target: about
            function onTextChanged() { description.take() }
        }
        Component.onCompleted: take()
        // Another text starts folded.
        function take() {
            if (about.text === "" || about.text === shownText)
                return
            expanded = false
            shownText = about.text
        }
        // Four lines of it, by the lines it's laid out in: the font's
        // own line spacing is a little short of them, and a text of
        // four lines that fits would offer to show more.
        readonly property int foldedLines: 4
        readonly property bool folds: descriptionText.lineCount > foldedLines
        readonly property real folded: descriptionText.lineCount > 0
            ? descriptionText.implicitHeight * foldedLines / descriptionText.lineCount : 0
        shown: about.text !== ""
        // Held, it can be selected and copied.
        Item {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.padding
            Layout.rightMargin: Theme.padding
            Layout.topMargin: Theme.dp(12)
            implicitHeight: description.expanded || !description.folds ? descriptionText.implicitHeight
                                                                       : description.folded
            clip: true
            TextEdit {
                id: descriptionText
                objectName: "aboutDescriptionText"
                width: parent.width
                readOnly: true
                // A finger drawn over it scrolls the page, which a
                // text that selects by it wouldn't let happen: it
                // takes to selecting once the finger has stayed, a
                // moment before Android makes that a long press.
                property bool holding: false
                selectByMouse: Qt.platform.os !== "android" || holding || selectedText !== ""
                // Kept as the menu to copy it comes; Main takes it
                // back at a press elsewhere.
                persistentSelection: true
                TapHandler {
                    longPressThreshold: 0.25
                    onLongPressed: descriptionText.holding = true
                    onPressedChanged: if (pressed) descriptionText.holding = false
                }
                text: description.shownText
                textFormat: TextEdit.PlainText
                wrapMode: TextEdit.Wrap
                color: Theme.inkSecondary
                selectionColor: Theme.accent
                selectedTextColor: Theme.inkOnAccent
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontBody
            }
        }
        Chip {
            objectName: "aboutMore"
            Layout.leftMargin: Theme.padding
            Layout.topMargin: Theme.dp(8)
            visible: description.folds
            checkable: false
            // An outline: it's about the text above, not a link like
            // the chips under it.
            calm: true
            checked: false
            text: description.expanded ? qsTr("Show less") : qsTr("Show more")
            onClicked: description.expanded = !description.expanded
        }
    }

    Panel {
        id: links
        objectName: "aboutLinks"
        color: "transparent"
        padding: 0
        spacing: 0
        shown: about.artistPageUrl !== "" || about.linkCount > 0
        Flow {
            Layout.fillWidth: true
            Layout.leftMargin: Theme.padding
            Layout.rightMargin: Theme.padding
            Layout.topMargin: Theme.dp(12)
            spacing: Theme.dp(8)
            Repeater {
                model: about.links
                Chip {
                    required property var model
                    // A row of a list model, or an entry of a plain list.
                    readonly property var link: model.modelData !== undefined ? model.modelData : model
                    checkable: false
                    iconSource: "qrc:/icons/public.svg"
                    text: link.kind === "official" ? qsTr("Official site") : link.title || ""
                    readonly property string url: link.url || ""
                    onClicked: if (url !== "") Links.open(url)
                }
            }
            Chip {
                visible: about.artistPageUrl !== ""
                checkable: false
                iconSource: "qrc:/icons/open_in_new.svg"
                text: qsTr("Artist page")
                onClicked: Links.open(about.artistPageUrl)
            }
        }
    }
}
