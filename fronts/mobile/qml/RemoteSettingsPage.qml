import QtQuick
import QtQuick.Layouts

// The web remote (docs/web-remote.md): on or off, its QR code and link, and
// a new key when old links should stop working.
SettingsSubpage {
    id: page
    title: qsTr("Web remote")

    readonly property QtObject remote: backend ? backend.remoteControl : null
    readonly property bool remoteEnabled: remote !== null && remote.enabled === true
    readonly property bool running: remote !== null && remote.running === true
    readonly property var links: remote && remote.links ? remote.links : []
    readonly property string shownLink: remote && remote.shownLink ? remote.shownLink : ""
    readonly property int shownIndex: remote && remote.shownIndex !== undefined ? remote.shownIndex : 0
    readonly property int clients: remote && remote.clients !== undefined ? remote.clients : 0
    readonly property string errorText: remote && remote.error ? remote.error : ""

    function _refresh() {
        if (page.remote)
            page.remote.refreshAddresses()
    }
    Component.onCompleted: _refresh()
    onRemoteChanged: if (visible) _refresh()

    // A hotspot coming up isn't told of everywhere.
    Timer {
        interval: 5000
        repeat: true
        running: page.visible && page.remote !== null
        onTriggered: page._refresh()
    }

    SettingsGroup {
        SettingSwitch {
            objectName: "remoteEnabled"
            title: qsTr("Let devices on this network control the music")
            description: qsTr("Anyone who scans the code or gets the link can play, skip and change the queue. Your playlists and likes aren't shown.")
            checked: page.remoteEnabled
            onToggled: (checked) => { if (page.remote) page.remote.setEnabled(checked) }
        }
        SettingsCell {
            objectName: "remoteError"
            shown: page.errorText !== ""
            BodyText {
                text: page.errorText
                color: Theme.danger
            }
        }
        SettingsCell {
            objectName: "remoteNoNetwork"
            shown: page.running && page.shownLink === ""
            BodyText {
                text: qsTr("This device isn't connected to a network. Connect it to Wi-Fi or turn on its hotspot.")
                color: Theme.inkSecondary
            }
        }
        SettingsCell {
            id: codeCell
            objectName: "remoteCode"
            shown: page.running && page.shownLink !== ""
            spacing: Theme.dp(12)
            QrCode {
                id: qr
                objectName: "remoteQr"
                readonly property real side: Math.min(Math.max(0, codeCell.width - codeCell.padding * 2), Theme.dp(260))
                text: page.shownLink
                platform: page.platform
                Layout.preferredWidth: side
                Layout.preferredHeight: side
                Layout.alignment: Qt.AlignHCenter
                // Room for the corner button, which sticks out.
                Layout.topMargin: Theme.dp(4)
                Layout.bottomMargin: Theme.dp(8)
            }
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.dp(8)
                BodyText {
                    objectName: "remoteLink"
                    Layout.fillWidth: true
                    text: page.shownLink
                    font.family: Theme.monoFamily
                    font.pixelSize: Theme.fontSmall
                    wrapMode: Text.WrapAnywhere
                    TapHandler { onTapped: copyLink.clicked() }
                }
                CopyButton {
                    id: copyLink
                    objectName: "copyRemoteLink"
                    content: page.shownLink
                    platform: page.platform
                }
            }
            NetworkLink {
                link: page.shownLink
                index: page.shownIndex
                count: page.links.length
                addressObjectName: "remoteAddress"
                nextObjectName: "remoteNextNetwork"
                onNextRequested: if (page.remote) page.remote.showNextLink()
            }
            BodyText {
                objectName: "remoteClients"
                visible: page.clients > 0
                text: qsTr("Open now: %1").arg(page.clients)
                color: Theme.inkSecondary
                font.pixelSize: Theme.fontSmall
            }
        }
        SettingsCell {
            objectName: "remoteNewCodeCell"
            shown: page.running
            TextButton {
                objectName: "remoteNewCode"
                Layout.fillWidth: true
                text: qsTr("New code")
                onClicked: if (page.remote) page.remote.newCode()
            }
            BodyText {
                text: qsTr("Links given out before stop working.")
                color: Theme.inkSecondary
                font.pixelSize: Theme.fontSmall
            }
        }
    }
}
