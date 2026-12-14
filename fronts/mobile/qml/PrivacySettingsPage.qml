import QtQuick

SettingsSubpage {
    id: page
    title: qsTr("Privacy")

    readonly property QtObject screen: backend.settingsScreen

    SettingsGroup {
        SettingSwitch {
            objectName: "analytics"
            title: qsTr("Send usage statistics to Google Analytics")
            checked: page.screen ? page.screen.analytics : false
            onToggled: (checked) => page.screen.setAnalytics(checked)
        }
        SettingSwitch {
            objectName: "crashReports"
            shown: page.platform.crashReportsAvailable
            title: qsTr("Send crash reports to Sentry")
            description: qsTr("Applies after the app restarts.")
            checked: page.platform.crashReports
            onToggled: (checked) => page.platform.setCrashReports(checked)
        }
    }
}
