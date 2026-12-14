import QtQuick

// Puts CloudMus Sign-in on the device, step by step: the download
// (ViewModel::SignInHelperDownload), then Android's installer. The sign-in
// card and the offer of a browser both use it.
Item {
    id: installer

    property QtObject platform: null
    // The download (Backend::signInHelper).
    property QtObject helper: null

    // "installed", "foreign" or "" (Platform::signInHelper).
    readonly property string state: platform && platform.signInHelper ? platform.signInHelper : ""
    // The download's step (SignInHelperDownload::Step).
    readonly property int step: helper && helper.step ? helper.step : 0
    readonly property string file: helper && helper.file ? helper.file : ""
    // Android lets CloudMus install apps: asked again whenever the app comes
    // to the front (from Android's settings).
    property bool mayInstall: false
    // The file is with Android's installer.
    property bool installing: false
    property string installError
    // What went wrong, of the download or of the installer.
    readonly property string error: step === 3 && helper.error ? helper.error : installError

    // The helper is there now, put there by this.
    signal installed()

    readonly property bool _active: Qt.application.state === Qt.ApplicationActive
    // The file handed over by itself once; again only when asked.
    property string _handedOver: ""

    on_ActiveChanged: if (_active) _installIfReady(false)
    onStepChanged: _installIfReady(false)
    onFileChanged: _installIfReady(false)
    Component.onCompleted: _installIfReady(false)

    // From the start, or again from a failure.
    function download() {
        installError = ""
        _handedOver = ""
        helper.download()
    }
    // The downloaded file, to Android's installer, even if it had it already.
    function install() {
        _installIfReady(true)
    }

    function _installIfReady(asked) {
        if (!platform || step !== 2 || file === "" || state !== "")
            return
        mayInstall = platform.canInstallPackages()
        if (!mayInstall || (!asked && file === _handedOver))
            return
        _handedOver = file
        installError = ""
        installing = true
        platform.installSignInHelper(file)
    }

    Connections {
        target: installer.platform
        ignoreUnknownSignals: true
        function onSignInHelperInstallFinished(error) {
            installer.installing = false
            installer.installError = error
            if (error === "" && installer.state === "installed")
                installer.installed()
        }
    }
}
