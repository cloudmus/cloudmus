import QtQuick
import QtQuick.Layouts

SettingsSubpage {
    id: page
    title: qsTr("Saving tracks")

    readonly property QtObject saving: backend.downloadsScreen
    signal downloadsRequested()

    SettingsGroup {
        SettingSwitch {
            objectName: "enableDownloads"
            title: qsTr("Allow saving tracks to this device")
            description: qsTr("For your own listening only.")
            checked: page.saving ? page.saving.enabled : false
            onToggled: (checked) => page.saving.setEnabled(checked)
        }
        SettingsRow {
            objectName: "downloadsRow"
            shown: page.saving !== null && page.saving.enabled === true
            text: qsTr("Downloads")
            subtitle: page.saving !== null ? page.saving.summary : ""
            onClicked: page.downloadsRequested()
        }
        // As the desktop's Downloads settings.
        SettingsCell {
            shown: page.saving !== null && page.saving.enabled === true
            SettingText {
                title: qsTr("Subfolders")
                description: page.saving ? qsTr("Tracks are saved to %1/").arg(
                    page.saving.directory + ["", "/<source>", "/<artist>", "/<artist>/<album>"][page.saving.layout])
                                         : ""
            }
            Flow {
                Layout.fillWidth: true
                spacing: Theme.spacing
                Repeater {
                    model: [{ t: qsTr("None"), v: 0 }, { t: qsTr("By source"), v: 1 },
                            { t: qsTr("By artist"), v: 2 }, { t: qsTr("By artist and album"), v: 3 }]
                    Chip {
                        required property var modelData
                        objectName: "layout_" + modelData.v
                        text: modelData.t
                        checked: page.saving !== null
                                 && page.saving.layout === modelData.v
                        onClicked: {
                            page.saving.setLayout(modelData.v)
                            checked = Qt.binding(() => page.saving !== null
                                                       && page.saving.layout === modelData.v)
                        }
                    }
                }
            }
        }
    }
}
