import QtQuick

// A link with no browser to open it in (a head unit has none): offers
// CloudMus Sign-in, which has one, and fetches it. The link opens in it once
// it's there.
ConfirmDialog {
    id: offer

    property QtObject platform: null
    // The download (Backend::signInHelper).
    property QtObject helper: null

    // The link to open once there's a browser, and Platform::browserNeeded()'s
    // reason: "absent", "foreign" or "outdated".
    property string url: ""
    property string reason: "absent"

    // The link was to open in it whatever the device has (Developer tools).
    property bool ownOnly: false

    function show(url, reason) {
        offer.url = url
        offer.reason = reason
        offer.heading = qsTr("No browser on this device")
        open()
    }

    readonly property bool _canInstall: !!platform && platform.canInstallSignInHelper === true

    keepOpen: true
    danger: false
    actionBusy: installer.installing
    text: {
        if (reason === "foreign")
            return qsTr("The CloudMus Sign-in installed here is signed with another key than this CloudMus. Remove it, then install the one from the same release.")
        if (reason === "outdated")
            return qsTr("The CloudMus Sign-in installed here has no browser. Install the one from the same release as this CloudMus.")
        if (installer.error !== "")
            return installer.error
        if (installer.step === 1)
            return helper && helper.progress >= 0
                   ? qsTr("Downloading… %1%").arg(Math.round(helper.progress * 100))
                   : qsTr("Downloading…")
        if (installer.step === 2)
            return installer.mayInstall ? qsTr("Downloaded. Install it to open the link.")
                                        : qsTr("Downloaded. Android has to allow CloudMus to install apps first.")
        if (!_canInstall)
            return qsTr("Links open in CloudMus Sign-in's browser, a separate app (about 100 MB). Install the file %1 from the same release as this CloudMus, at %2.")
                .arg("CloudMus-" + (platform && platform.version ? platform.version : "")
                     + (helper && helper.assetSuffix ? helper.assetSuffix : "-signin.apk"))
                .arg("github.com/cloudmus/cloudmus/releases")
        return qsTr("Links open in the browser of CloudMus Sign-in, a separate app (about 100 MB, 200 MB installed). Download it? The same app signs in to YouTube. You can remove it in CloudMus Settings.")
    }
    actionText: {
        if (reason !== "absent" || (!_canInstall && installer.step === 0))
            return ""
        if (installer.step === 1)
            return ""
        if (installer.step === 2)
            return installer.mayInstall ? qsTr("Install") : qsTr("Allow CloudMus to install apps")
        return qsTr("Download and install")
    }
    onAccepted: {
        if (installer.step === 2)
            installer.mayInstall ? installer.install() : platform.requestInstallPermission()
        else
            installer.download()
    }
    // Backed out of: the download goes no further.
    onClosed: if (installer.step === 1) helper.cancel()

    HelperInstaller {
        id: installer
        platform: offer.platform
        helper: offer.helper
        onInstalled: {
            offer.close()
            offer.platform.openUrl(offer.url, Theme.scale, Links.theme, offer.ownOnly)
        }
    }
}
