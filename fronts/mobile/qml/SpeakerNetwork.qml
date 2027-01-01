import QtQuick
import QtQuick.Layouts

// How busy the network is with the speakers' sound (docs/web-remote.md, "Guest
// speakers"): the worst of them on the bar, each one's under it.
ColumnLayout {
    id: network

    property QtObject remote
    readonly property var total: remote && remote.speakerNetwork ? remote.speakerNetwork : ({})
    readonly property var loads: remote && remote.speakerLoads ? remote.speakerLoads : ({})
    readonly property var guests: (remote && remote.speakers ? remote.speakers : []).filter((speaker) => !speaker.own)
    // One speaker's trouble shows on that one alone.
    readonly property bool overloaded: total.overloaded === true

    spacing: Theme.dp(6)

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.dp(12)
        BodyText {
            Layout.fillWidth: false
            text: qsTr("Network")
            color: Theme.inkSecondary
            font.pixelSize: Theme.fontSmall
        }
        Meter {
            objectName: "speakerNetworkMeter"
            Accessible.name: qsTr("Network")
            value: (network.total.percent || 0) / 100
            fill: network.overloaded ? Theme.danger : Theme.inkSecondary
        }
        Text {
            objectName: "speakerNetworkText"
            text: network.total.text || "–"
            color: network.overloaded ? Theme.danger : Theme.inkSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSmall
        }
    }
    // With a single guest it would say the same again.
    Flow {
        Layout.fillWidth: true
        visible: network.guests.length > 1
        spacing: Theme.dp(16)
        Repeater {
            model: network.guests
            Row {
                id: guest
                required property var modelData
                readonly property var load: network.loads[modelData.id] || ({})
                spacing: Theme.dp(4)
                Image {
                    width: Theme.dp(18)
                    height: width
                    source: guest.modelData.emoji ? "image://emoji/" + encodeURIComponent(guest.modelData.emoji) : ""
                    sourceSize: Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
                }
                Text {
                    objectName: "speakerLoad"
                    anchors.verticalCenter: parent.verticalCenter
                    text: guest.load.text || "–"
                    color: guest.load.strained === true ? Theme.danger : Theme.inkSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSmall
                }
            }
        }
    }
}
