import QtQuick
import QtQuick.Layouts
import Cloudmus.Mobile

SettingsSubpage {
    id: page
    title: qsTr("Interface")

    // Main.qml's uiSettings.
    property QtObject ui
    // Ui::Localizer: the language of the views.
    property QtObject localizer

    Snow { id: season }

    SettingsGroup {
        SettingsCell {
            SettingText { title: qsTr("Theme") }
            Flow {
                Layout.fillWidth: true
                spacing: Theme.spacing
                Repeater {
                    model: [{ t: qsTr("Auto"), v: "auto" }, { t: qsTr("Light"), v: "light" },
                            { t: qsTr("Dark"), v: "dark" }]
                    Chip {
                        required property var modelData
                        objectName: "scheme_" + modelData.v
                        text: modelData.t
                        checked: page.ui.colorScheme === modelData.v
                        onClicked: {
                            page.ui.colorScheme = modelData.v
                            checked = Qt.binding(() => page.ui.colorScheme === modelData.v)
                        }
                    }
                }
            }
        }
        // A list: there will be more languages.
        SettingsCell {
            shown: page.localizer !== null
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.padding
                SettingText { title: qsTr("Language") }
                AppComboBox {
                    objectName: "language"
                    Layout.fillWidth: false
                    Layout.preferredWidth: Math.min(Theme.dp(220), page.width * 0.5)
                    // Auto, then every language in its own name.
                    readonly property var choices: page.localizer
                        ? [{ name: qsTr("Auto"), code: "" }].concat(page.localizer.languages) : []
                    model: choices
                    textRole: "name"
                    valueRole: "code"
                    // Looked up in the list itself, not with indexOfValue(): that
                    // doesn't depend on the model, so the binding wouldn't rerun
                    // once the list arrives or comes back retranslated, and the
                    // field would stay at Auto.
                    currentIndex: page.localizer
                        ? Math.max(0, choices.findIndex(entry => entry.code === page.localizer.setting)) : 0
                    onActivated: page.localizer.setSetting(currentValue)
                }
            }
        }
        // A head unit has the track on its main screen, and no mini player.
        SettingSwitch {
            objectName: "miniPlayerEverywhere"
            shown: page.width <= page.height * 1.1
            title: qsTr("Mini player on every screen")
            checked: page.ui.miniPlayerEverywhere
            onToggled: (checked) => page.ui.miniPlayerEverywhere = checked
        }
        // Out of season it would be a riddle, and there's nothing to switch.
        SettingSwitch {
            objectName: "holidayMood"
            shown: season.inSeason
            title: qsTr("Holiday mood")
            checked: page.ui.holidayMood
            onToggled: (checked) => page.ui.holidayMood = checked
        }
        SettingsCell {
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.padding
                SettingText { title: qsTr("Scale") }
                BodyText {
                    Layout.fillWidth: false
                    text: Theme.scale.toFixed(2) + "×"
                }
                TextButton {
                    text: qsTr("Auto")
                    enabled: page.ui.scale > 0
                    onClicked: page.ui.scale = -1
                }
            }
            // Applied as the finger lets go: the page rescaled under the
            // finger would jump about. The bubble says where it's going.
            AppSlider {
                id: scaleSlider
                objectName: "scale"
                from: 0.75
                to: 2.5
                stepSize: 0.05
                value: Theme.scale
                bubbleText: value.toFixed(2) + "×"
                onPressedChanged: {
                    if (pressed)
                        return
                    page.ui.scale = value
                    value = Qt.binding(() => Theme.scale)
                }
            }
        }
    }
}
