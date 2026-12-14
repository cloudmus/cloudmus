pragma Singleton
import QtQuick

// Whether a picture is over the screen (FullScreenPicture), for the swipes
// under it to stay off meanwhile. A modal popup doesn't keep the fingers from
// them: Qt hands a press that's been taken on to the pointer handlers under it
// all the same, and a drag one takes the finger over once it moves. The
// picture keeps its first finger (its MouseArea's preventStealing); the second
// one, its PinchArea's, it can't, and a pinch went on as the player folding
// or the track changing.
QtObject {
    // FullScreenPicture counts itself in and out.
    property int _shown: 0
    readonly property bool shown: _shown > 0
}
