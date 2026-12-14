import QtQuick

SettingsSubpage {
    id: page
    title: qsTr("Playback")

    readonly property QtObject screen: backend.settingsScreen

    SettingsGroup {
        SettingSwitch {
            objectName: "autoplay"
            title: qsTr("Play when the system starts")
            checked: page.backend.settings ? page.backend.settings.autoplay : false
            onToggled: (checked) => page.backend.settings.setAutoplay(checked)
        }
    }

    SettingsGroup {
        description: qsTr("Tracks downloaded in advance play on through a bad connection.")
        SettingStepper {
            objectName: "preloadPlaylist"
            title: qsTr("Tracks ahead in a playlist")
            value: page.screen ? page.screen.playlistTracks : 0
            to: 50
            onMoved: (value) => page.screen.setPlaylistTracks(value)
        }
        SettingStepper {
            title: qsTr("Tracks ahead in a radio")
            value: page.screen ? page.screen.radioTracks : 0
            to: 50
            onMoved: (value) => page.screen.setRadioTracks(value)
        }
    }
}
