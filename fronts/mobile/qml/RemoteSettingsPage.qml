import QtQuick
import QtQuick.Layouts

// The web remote (docs/web-remote.md): on or off, its QR code and link, and
// a new key when old links should stop working.
SettingsSubpage {
    id: page
    title: qsTr("Remote and speakers")

    // To the sheet with the speakers.
    signal speakersRequested()

    readonly property QtObject remote: backend ? backend.remoteControl : null
    readonly property bool remoteEnabled: remote !== null && remote.enabled === true
    readonly property bool running: remote !== null && remote.running === true
    readonly property var links: remote && remote.links ? remote.links : []
    readonly property string shownLink: remote && remote.shownLink ? remote.shownLink : ""
    readonly property int shownIndex: remote && remote.shownIndex !== undefined ? remote.shownIndex : 0
    readonly property int clients: remote && remote.clients !== undefined ? remote.clients : 0
    readonly property int activitySeconds: remote && remote.activityDisplaySeconds !== undefined ? remote.activityDisplaySeconds : 2
    readonly property int activityMinSeconds: remote && remote.activityDisplayMinSeconds !== undefined ? remote.activityDisplayMinSeconds : 1
    readonly property int activityMaxSeconds: remote && remote.activityDisplayMaxSeconds !== undefined ? remote.activityDisplayMaxSeconds : 10
    readonly property var blockedGuests: remote && remote.blockedGuests ? remote.blockedGuests : []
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
            title: qsTr("Let devices on this network connect")
            description: qsTr("A phone or a computer that scans the code or opens the link becomes a remote: it can play, skip and change the queue. If you allow it below, it's a speaker too. Your playlists and likes aren't shown.")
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
        SettingSwitch {
            objectName: "remoteSpeakers"
            shown: page.remoteEnabled
            title: qsTr("Let guests play the sound on their devices")
            description: qsTr("Phones and computers with the remote open can play the music together with this device, each as a speaker in the room.")
            checked: page.remote !== null && page.remote.speakersAllowed === true
            onToggled: (checked) => { if (page.remote) page.remote.setSpeakersAllowed(checked) }
        }
        SettingsCell {
            shown: page.remoteEnabled && page.remote.speakersAllowed === true
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.padding
                SettingText {
                    title: qsTr("Sound for the speakers")
                    description: qsTr("Opus sounds the same to most ears and takes a third of the network FLAC does.")
                }
                AppComboBox {
                    objectName: "remoteSpeakerFormat"
                    Layout.fillWidth: false
                    Layout.preferredWidth: Math.min(Theme.dp(180), page.width * 0.45)
                    readonly property var choices: page.remote && page.remote.speakerFormats ? page.remote.speakerFormats : []
                    model: choices
                    textRole: "name"
                    valueRole: "id"
                    currentIndex: Math.max(0, choices.findIndex((choice) => choice.id === page.remote.speakerFormat))
                    onActivated: (index) => page.remote.setSpeakerFormat(choices[index].id)
                }
            }
        }
        // The player's button leads there too, on a phone; a head unit has only this.
        SettingsRow {
            objectName: "remoteSpeakerRoom"
            shown: page.remoteEnabled && page.remote.speakersAllowed === true
            text: qsTr("Speakers")
            subtitle: qsTr("Who plays what in the room, how loud, and adjusting by microphone.")
            onClicked: page.speakersRequested()
        }
        SettingStepper {
            objectName: "remoteActivitySeconds"
            shown: page.remoteEnabled
            title: qsTr("Activity notifications")
            description: qsTr("How long a guest's action stays on screen.")
            value: page.activitySeconds
            from: page.activityMinSeconds
            to: page.activityMaxSeconds
            //: Seconds, after a number: "2 s"
            suffix: " " + qsTr("s")
            onMoved: (value) => { if (page.remote) page.remote.setActivityDisplaySeconds(value) }
        }
        SettingsCell {
            objectName: "remoteBlockedCell"
            shown: page.blockedGuests.length > 0
            spacing: Theme.dp(8)
            BodyText {
                text: qsTr("Blocked devices")
                font.weight: Font.DemiBold
            }
            Repeater {
                model: page.blockedGuests
                delegate: RowLayout {
                    required property var modelData
                    Layout.fillWidth: true
                    spacing: Theme.dp(8)
                    Image {
                        Layout.preferredWidth: Theme.dp(24)
                        Layout.preferredHeight: Theme.dp(24)
                        source: modelData.emoji ? "image://emoji/" + encodeURIComponent(modelData.emoji) : ""
                        sourceSize: Qt.size(Theme.dp(24), Theme.dp(24))
                        asynchronous: true
                        mipmap: true
                        fillMode: Image.PreserveAspectFit
                    }
                    BodyText {
                        Layout.fillWidth: true
                        text: modelData.address ? modelData.address : ""
                        font.family: Theme.monoFamily
                        font.pixelSize: Theme.fontSmall
                        color: Theme.inkSecondary
                        elide: Text.ElideRight
                    }
                    TextButton {
                        objectName: "remoteUnblockButton"
                        text: qsTr("Unblock")
                        onClicked: if (page.remote) page.remote.unblockGuest(modelData.id)
                    }
                }
            }
        }
    }
}
