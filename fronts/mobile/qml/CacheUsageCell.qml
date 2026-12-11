import QtQuick
import QtQuick.Layouts

// What a cache takes on the disk: how much, a button to empty it, and a bar of
// how full the space set aside for it is.
SettingsCell {
    id: cell

    property string usedText
    // 0 to 1, of what the cache may take.
    property real fraction
    // From which the bar turns red.
    property real nearlyFull
    property string usedObjectName
    property string clearObjectName
    property string barObjectName
    signal clearRequested()

    RowLayout {
        Layout.fillWidth: true
        spacing: Theme.padding
        SettingText {
            objectName: cell.usedObjectName
            title: qsTr("%1 used").arg(cell.usedText)
        }
        TextButton {
            objectName: cell.clearObjectName
            text: qsTr("Clear")
            onClicked: cell.clearRequested()
        }
    }
    Rectangle {
        objectName: cell.barObjectName
        Layout.fillWidth: true
        implicitHeight: Theme.dp(8)
        radius: height / 2
        color: Theme.surface300
        Rectangle {
            width: parent.width * cell.fraction
            height: parent.height
            radius: height / 2
            color: cell.fraction > cell.nearlyFull ? Theme.danger : Theme.accent
            Behavior on width { NumberAnimation { duration: Theme.durationFast } }
        }
    }
}
