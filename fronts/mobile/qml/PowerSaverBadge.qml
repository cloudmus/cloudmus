import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import Cloudmus.Mobile

// A quiet way back to the setting that slows ongoing motion. Reusing the
// settings context keeps its label identical in every language.
IconButton {
    id: badge

    property bool iconOnly: false

    objectName: "powerSaverBadge"
    visible: PowerSaver.active
    iconName: "battery_saver"
    iconSize: Theme.dp(20)
    color: Theme.inkSecondary
    text: qsTranslate("SettingsPage", "Battery saver")
    implicitWidth: iconOnly ? size : label.implicitWidth + Theme.dp(16)

    contentItem: IconLabel {
        id: label
        icon: badge.icon
        text: badge.text
        color: badge.color
        font.family: Theme.fontFamily
        font.pixelSize: Theme.fontSmall
        display: badge.iconOnly ? AbstractButton.IconOnly : AbstractButton.TextBesideIcon
        spacing: Theme.dp(6)
        alignment: Qt.AlignCenter
    }
}
