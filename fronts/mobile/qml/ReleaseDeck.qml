import QtQuick

// The slides of a release (ViewModel::UpdateScreen's and HighlightsScreen's
// `slides`: { seed, title, text, art }) in a SlideDeck, their pictures Lottie
// files, and the release's notes as the last page when there are any. Going
// through them has Back and Next beside the dots, unless the user has a
// button of its own under them (`stepButtons`).
SlideDeck {
    id: deck

    // Markdown.
    property string notes
    // The last page came into view, the first time: the slides have been through.
    signal seen()
    property bool _seen: false
    function _reachEnd() {
        if (onLast && !_seen) {
            _seen = true
            seen()
        }
    }

    prefix: "release"
    stepButtons: true
    lastPage: notes !== "" ? notesPage : null
    artFor: (slide) => artPicture
    onArtLoaded: (item, slide) => item.source = slide.art
    onOnLastChanged: _reachEnd()
    Component.onCompleted: _reachEnd()

    Component { id: artPicture; SlideArt { } }
    Component { id: notesPage; ReleaseNotes { text: deck.notes; onAura: true } }
}
