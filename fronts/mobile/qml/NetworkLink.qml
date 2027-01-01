import QtQuick
import QtQuick.Layouts

// The address encoded in a local-network QR code, and "Another network" to
// cycle through the device's interfaces when it has more than one.
ColumnLayout {
    id: root

    property string link
    property int index: 0
    property int count: 0
    property string addressObjectName: "networkAddress"
    property string nextObjectName: "nextNetwork"
    signal nextRequested()

    readonly property string _address: {
        const match = /^https?:\/\/([^/]+)/.exec(link)
        return match ? match[1] : ""
    }

    Layout.fillWidth: true
    spacing: Theme.dp(12)

    BodyText {
        objectName: root.addressObjectName
        visible: root._address !== ""
        text: root.count > 1
              ? qsTr("Address in the code: %1 (network %2 of %3). If the phone can't open it, try another network.")
                    .arg(root._address).arg(root.index + 1).arg(root.count)
              : qsTr("Address in the code: %1").arg(root._address)
        color: Theme.inkSecondary
        font.pixelSize: Theme.fontSmall
    }
    TextButton {
        objectName: root.nextObjectName
        visible: root.count > 1
        Layout.fillWidth: true
        text: qsTr("Another network")
        onClicked: root.nextRequested()
    }
}
