import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// An update of the app, as the desktop's update dialog takes it, one step
// after another (ViewModel::UpdateScreen): what's new, the download, and the
// install — Android's package installer, after the user allowed CloudMus to
// install apps, or the store the app came from (Platform.updateChannel).
Page {
    id: page
    bottomPadding: Theme.pageInsetBottom

    property QtObject backend
    property QtObject platform
    signal closeRequested()

    readonly property QtObject screen: backend ? backend.updateScreen : null
    readonly property int step: screen ? screen.step : 0
    // ViewModel::UpdateScreen::Step and Via.
    readonly property int stepOffer: 1
    readonly property int stepDownloading: 2
    readonly property int stepReady: 3
    readonly property int stepInstalling: 4
    readonly property int stepFailed: 5
    readonly property bool viaStore: screen !== null && screen.via === 1
    readonly property bool viaPage: screen !== null && screen.via === 2
    readonly property string version: screen ? screen.version : ""
    // The offer has slides: they come first, its notes the last page of them.
    readonly property bool slidesShown: step === stepOffer && screen !== null && screen.slides.length > 0
    // On its side the slides need the height: Install and Skip go up into the bar.
    readonly property bool actionsInBar: slidesShown && width > height * 1.1

    // Ready, and Android doesn't let CloudMus install apps yet: asked again
    // whenever the app comes back to the front (from Android's settings).
    property bool allowed: platform ? platform.canInstallPackages() : false
    readonly property bool active: Qt.application.state === Qt.ApplicationActive
    onActiveChanged: if (active) _installIfReady()
    onStepChanged: _installIfReady()
    Component.onCompleted: _installIfReady()

    // The file handed to Android's installer: once. The core's step, a
    // replica's, follows a moment later.
    property string _handedOver: ""
    // Ready again: Android's question was turned down.
    readonly property bool _turnedDown: step === stepReady && allowed && screen !== null
        && screen.downloadedFile !== "" && screen.downloadedFile === _handedOver
    Connections {
        target: page.screen
        ignoreUnknownSignals: true
        function onDownloadedFileChanged() { page._installIfReady() }
    }
    function _installIfReady() {
        if (step !== stepReady || !platform || !screen.downloadedFile || screen.downloadedFile === _handedOver)
            return
        allowed = platform.canInstallPackages()
        if (!allowed)
            return
        _handedOver = screen.downloadedFile
        const playing = backend.nowPlaying !== null && backend.nowPlaying.playing === true
        platform.installUpdate(screen.downloadedFile, playing, qsTr("Updates"),
            qsTr("CloudMus is updated to %1"), qsTr("Tap to open it"))
        screen.installStarted()
    }

    function install() {
        if (viaPage) {
            screen.releasePageOpened()
            Links.open(screen.releasePage)
            return
        }
        screen.install()
        if (viaStore)
            platform.startStoreUpdate()
    }

    // Leaving the page during the download doesn't stop it: Ready brings the
    // page back (Main.qml). Anywhere else it's backing out.
    function leave() {
        if (screen && step !== stepDownloading && step !== stepInstalling)
            screen.close()
        page.closeRequested()
    }

    background: Rectangle { color: Theme.surface0 }

    header: PageBar {
        id: bar
        title: qsTr("CloudMus Update")
        onBackRequested: page.leave()
        Loader {
            parent: bar.trailing
            active: page.actionsInBar
            sourceComponent: actionButtons
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.leftMargin: Theme.padding
        anchors.rightMargin: Theme.padding
        spacing: Theme.spacing

        // The slides run to the page's sides; the version, Install and Skip
        // stay under them.
        Loader {
            objectName: "updateSlides"
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.leftMargin: -Theme.padding
            Layout.rightMargin: -Theme.padding
            active: page.slidesShown
            visible: active
            sourceComponent: ReleaseDeck {
                objectName: "updateDeck"
                slides: page.screen.slides
                notes: page.screen.notes
                topRoom: Theme.dp(12)
                onSeen: page.screen.slidesSeen()
            }
        }

        Text {
            objectName: "updateHeading"
            visible: !page.slidesShown
            Layout.fillWidth: true
            Layout.topMargin: Theme.padding
            wrapMode: Text.Wrap
            color: Theme.ink
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontTitle
            font.weight: Font.Bold
            text: page.step === page.stepDownloading ? qsTr("Downloading CloudMus %1").arg(page.version)
                : page.step === page.stepReady && !page.allowed ? qsTr("Allow CloudMus to install the update")
                : page.step === page.stepReady && page._turnedDown ? qsTr("CloudMus %1 is downloaded").arg(page.version)
                : page.step === page.stepReady || page.step === page.stepInstalling
                    ? qsTr("Installing CloudMus %1").arg(page.version)
                : page.step === page.stepFailed ? qsTr("The update didn't work out")
                : qsTr("A new version of CloudMus is available")
        }

        BodyText {
            objectName: "updateText"
            visible: text !== "" && !page.actionsInBar
            textFormat: Text.StyledText
            color: Theme.inkSecondary
            text: !page.screen ? ""
                : page.step === page.stepOffer
                    ? qsTr("Version <b>%1</b> is out — you have <b>%2</b>.")
                          .arg(page.version).arg(page.screen.currentVersionText || "")
                : page.step === page.stepReady && !page.allowed
                    ? qsTr("Android asks once to let CloudMus install apps. Turn on “Allow from this source”, then come back: the update goes on by itself.")
                : page.step === page.stepInstalling && page.viaStore
                    ? qsTr("The store downloads the update, then restarts CloudMus in the new version.")
                : page.step === page.stepInstalling
                    ? qsTr("Confirm the update in Android's window. CloudMus closes and opens again in the new version.")
                : page.step === page.stepFailed
                    ? qsTr("%1\n\nYou can try again later or download the new version yourself.")
                          .arg(page.screen.error).replace(/\n/g, "<br>")
                : ""
        }

        // Why it can't install by itself.
        Panel {
            shown: page.step === page.stepOffer && page.screen !== null && page.screen.unavailableReason !== ""
            padding: Theme.dp(10)
            radius: Theme.dp(8)
            color: Qt.rgba(Theme.accent.r, Theme.accent.g, Theme.accent.b, 0.18)
            BodyText {
                font.weight: Font.DemiBold
                text: page.screen ? page.screen.unavailableReason : ""
            }
        }

        // The releases' notes, when there are no slides to have them last.
        ReleaseNotes {
            id: notesArea
            objectName: "updateNotes"
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: page.step === page.stepOffer && !page.slidesShown
            text: page.screen ? page.screen.notes : ""
        }

        // The download, or the store's.
        Panel {
            id: progress
            Layout.topMargin: Theme.padding
            color: "transparent"
            radius: 0
            padding: 0
            spacing: Theme.dp(8)
            shown: page.step === page.stepDownloading
                || (page.step === page.stepInstalling && page.viaStore)
                || (page.step === page.stepReady && page.allowed && !page._turnedDown)
            readonly property real fraction: page.step === page.stepDownloading
                ? (page.screen ? page.screen.progress : -1)
                : page.viaStore && page.platform ? page.platform.storeUpdateProgress : -1
            // A thin bar; while the size isn't known, a piece of it runs to and fro.
            Rectangle {
                id: track
                objectName: "updateProgress"
                AmbientSample {
                    id: sampledProgress
                    value: ({ fraction: progress.fraction, text: page.screen ? page.screen.progressText : "" })
                }
                readonly property real fraction: sampledProgress.shown === null ? -1 : sampledProgress.shown.fraction
                Layout.fillWidth: true
                implicitHeight: Theme.dp(6)
                radius: height / 2
                color: Theme.surface300
                clip: true
                Rectangle {
                    id: fill
                    height: parent.height
                    radius: height / 2
                    color: Theme.accent
                    width: track.fraction < 0 ? track.width * 0.3 : track.fraction * track.width
                    readonly property real phase: (indicatorClock.timeMs % 1800) / 900
                    readonly property real triangle: phase < 1 ? phase : 2 - phase
                    x: track.fraction < 0 ? track.width * 0.7 * (triangle < 0.5
                        ? 2 * triangle * triangle : 1 - Math.pow(-2 * triangle + 2, 2) / 2) : 0
                    AmbientClock { id: indicatorClock; running: track.fraction < 0 && track.visible }
                }
            }
            Text {
                Layout.fillWidth: true
                visible: page.step === page.stepDownloading
                text: sampledProgress.shown ? sampledProgress.shown.text : ""
                color: Theme.inkSecondary
                font.family: Theme.fontFamily
                font.pixelSize: Theme.fontSmall
            }
        }

        Item { Layout.fillHeight: true; visible: !notesArea.visible && !page.slidesShown }

        Loader {
            Layout.alignment: Qt.AlignRight
            Layout.bottomMargin: Theme.padding
            active: !page.actionsInBar
            visible: active
            sourceComponent: actionButtons
        }
    }

    // The step's actions, Install and Skip with them: under the slides, or in the bar.
    Component {
        id: actionButtons
        RowLayout {
            spacing: Theme.spacing
            TextButton {
                objectName: "updateSkip"
                visible: page.step === page.stepOffer
                text: qsTr("Skip This Version")
                onClicked: {
                    page.screen.skip()
                    page.closeRequested()
                }
            }
            TextButton {
                objectName: "updateReleasePage"
                visible: page.step === page.stepFailed && !page.viaPage
                text: qsTr("Open Release Page")
                onClicked: {
                    page.screen.releasePageOpened()
                    Links.open(page.screen.releasePage)
                }
            }
            TextButton {
                objectName: "updateCancel"
                visible: page.step === page.stepDownloading
                text: qsTr("Cancel")
                onClicked: page.screen.close()
            }
            TextButton {
                objectName: "updateClose"
                visible: page.step === page.stepFailed || page.step === page.stepInstalling
                text: qsTr("Close")
                onClicked: page.leave()
            }
            TextButton {
                objectName: "updatePermission"
                visible: page.step === page.stepReady && !page.allowed
                text: qsTr("Open Settings")
                tint: Theme.accent
                onClicked: page.platform.requestInstallPermission()
            }
            TextButton {
                objectName: "updateInstall"
                readonly property bool _again: page._turnedDown
                visible: page.step === page.stepOffer || page.step === page.stepFailed || _again
                text: page.viaPage ? qsTr("Open Release Page")
                    : page.step === page.stepOffer ? qsTr("Install") : qsTr("Try again")
                tint: Theme.accent
                onClicked: {
                    if (_again) {
                        page._handedOver = ""
                        page._installIfReady()
                    } else {
                        page.install()
                    }
                }
            }
        }
    }
}
