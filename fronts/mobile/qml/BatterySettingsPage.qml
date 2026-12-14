import QtQuick
import QtQuick.Layouts
import Cloudmus.Mobile

SettingsSubpage {
    id: page
    title: qsTr("Battery saver")

    // Main.qml's uiSettings.
    property QtObject ui

    SettingsGroup {
        SettingsCell {
            SettingText { title: qsTr("Mode") }
            Flow {
                Layout.fillWidth: true
                spacing: Theme.spacing
                Repeater {
                    model: [{ t: qsTr("Off"), v: "off" }, { t: qsTr("On"), v: "on" },
                            { t: qsTr("Auto"), v: "auto" }]
                    Chip {
                        required property var modelData
                        objectName: "powerSaver_" + modelData.v
                        text: modelData.t
                        checked: page.ui.powerSaver === modelData.v
                        onClicked: {
                            page.ui.powerSaver = modelData.v
                            checked = Qt.binding(() => page.ui.powerSaver === modelData.v)
                        }
                    }
                }
            }
        }
        SettingsCell {
            SettingText { title: qsTr("Slowed animations") }
            Flow {
                Layout.fillWidth: true
                spacing: Theme.spacing
                Repeater {
                    // The usual rates, and whatever else was set.
                    model: {
                        const rates = Array.from(PowerSaver.fpsChoices)
                        return rates.includes(page.ui.ambientFps) ? rates
                            : rates.concat([page.ui.ambientFps]).sort((a, b) => a - b)
                    }
                    Chip {
                        required property int modelData
                        objectName: "ambientFps_" + modelData
                        text: qsTr("%1 FPS").arg(modelData)
                        checked: page.ui.ambientFps === modelData
                        onClicked: {
                            page.ui.ambientFps = modelData
                            checked = Qt.binding(() => page.ui.ambientFps === modelData)
                        }
                    }
                }
            }
        }
        SettingsCell {
            shown: page.ui.powerSaver === "auto"
            SettingText {
                title: page.platform && page.platform.systemPowerSave === true
                    ? qsTr("On now: the device is saving power.")
                    : qsTr("Off now: the device isn't saving power.")
            }
        }
    }
}
