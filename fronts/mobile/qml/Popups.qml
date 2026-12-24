pragma Singleton
import QtQuick

// Whether something is over the screen, a picture, a dialog or a menu, for the
// swipes under it to stay off meanwhile. A modal popup doesn't keep the fingers
// from them: Qt hands a press that's been taken on to the pointer handlers under
// it all the same, and a drag one takes the finger over once it moves. A swipe
// across a dialog threw a track out of the queue under it, and a pinch on a
// picture went on as the player folding or the track changing.
QtObject {
    // Each counts itself in and out: see SwipeShield.
    property int _shown: 0
    readonly property bool shown: _shown > 0
}
