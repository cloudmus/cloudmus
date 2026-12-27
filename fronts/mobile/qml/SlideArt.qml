import QtQuick
import Cloudmus.Mobile

// A release slide's picture, a Lottie file (LottieArt) moved by the ambient
// clock while `running`, from its first frame each time; still on that
// frame while not. The deck's contract for a slide's picture: `side` and
// `running`.
LottieArt {
    id: art

    property real side
    property bool running

    width: side
    height: side
    time: Math.max(0, clock.timeMs - _origin)

    property real _origin: 0
    onRunningChanged: if (running) _origin = CoreAmbientClock.nowMs()
    AmbientClock { id: clock; running: art.running }
}
