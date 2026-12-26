import QtQuick

// A text with emojis in it. They're pictures (EmojiImageProvider): on Android
// Qt can't draw the glyphs of the system's color font.
BodyText {
    id: line

    // As it is, not markup.
    property string content

    textFormat: Text.StyledText
    text: {
        const side = Math.round(font.pixelSize * 1.2)
        return content.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/>/g, "&gt;").replace(
            /(?:[\uD83C-\uD83E][\uDC00-\uDFFF]|[\u2600-\u27BF])(?:\uFE0F|\u200D(?:[\uD83C-\uD83E][\uDC00-\uDFFF]|[\u2600-\u27BF]))*/g,
            (emoji) => "<img src=\"image://emoji/" + encodeURIComponent(emoji) + "\" width=\"" + side
                       + "\" height=\"" + side + "\" align=\"middle\">")
    }
    Accessible.role: Accessible.StaticText
    Accessible.name: content
}
