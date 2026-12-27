import QtQuick

// The notes of the releases offered, Markdown, scrolling. In the theme's
// colors, or over the generated background (`onAura`): white, on a dim panel.
ScrollArea {
    id: area

    property string text
    property bool onAura: false
    readonly property real _pad: onAura ? Theme.dp(14) : 0

    contentWidth: width
    contentHeight: notes.implicitHeight + _pad * 2 + (onAura ? 0 : Theme.padding)
    clip: true
    fadeShown: !onAura

    Rectangle {
        visible: area.onAura
        width: area.width
        height: area.contentHeight
        radius: Theme.dp(12)
        color: Qt.rgba(0, 0, 0, 0.32)
    }
    Text {
        id: notes
        objectName: "releaseNotes"
        x: area._pad
        y: area._pad
        width: area.width - area._pad * 2
        wrapMode: Text.Wrap
        textFormat: Text.MarkdownText
        color: area.onAura ? "#FFFFFF" : Theme.ink
        linkColor: area.onAura ? Theme.accentOnAura : Theme.accent
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontBody
        text: area.text
        onLinkActivated: (link) => Links.open(link)
    }
}
