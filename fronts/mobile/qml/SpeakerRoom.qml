import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Layouts

// Who plays what in the room (docs/web-remote.md, "Guest speakers"): the
// room's nine places with this device and the guests in them, and a row for
// each with its volume and its correction in time. A tap on a speaker's chip
// chooses it, one on a place then puts it there.
ColumnLayout {
    id: room

    property QtObject remote
    property QtObject platform
    property QtObject nowPlaying
    property alias choosesMicrophone: calibration.choosesMicrophone
    readonly property bool calibrating: calibration.running
    readonly property var _signals: calibration.seen && calibration.state.signals ? calibration.state.signals : ({})
    readonly property var _limited: calibration.seen && calibration.state.limited ? calibration.state.limited : []
    readonly property var speakers: remote && remote.speakers ? remote.speakers : []
    readonly property var places: remote && remote.speakerPlaces ? remote.speakerPlaces : []
    readonly property int offsetMax: remote && remote.speakerOffsetMaxMs ? remote.speakerOffsetMaxMs : 0
    readonly property int offsetStep: remote && remote.speakerOffsetStepMs ? remote.speakerOffsetStepMs : 1
    // A guest's id; empty: this device, also once the guest is gone.
    property string chosenId
    readonly property var chosen: speakers.find((speaker) => speaker.id === chosenId)
                                  || (speakers.length > 0 ? speakers[0] : null)
    readonly property bool guestChosen: chosen !== null && !chosen.own

    spacing: Theme.dp(12)

    GridLayout {
        objectName: "speakerPlaces"
        Layout.fillWidth: true
        columns: 3
        uniformCellWidths: true
        columnSpacing: Theme.spacing
        rowSpacing: Theme.spacing
        Repeater {
            model: room.places
            AbstractButton {
                id: place
                required property var modelData
                readonly property bool chosen: room.chosen !== null && room.chosen.place === modelData.place
                readonly property var here: room.speakers.filter((speaker) => speaker.place === modelData.place)
                objectName: "speakerPlace-" + modelData.place
                Layout.fillWidth: true
                implicitHeight: Theme.dp(68)
                implicitWidth: Theme.dp(80)
                focusPolicy: Qt.NoFocus
                Accessible.name: modelData.name
                enabled: !room.calibrating
                onClicked: if (room.remote && room.chosen) room.remote.setSpeakerPlace(room.chosen.id, modelData.place)
                background: Rectangle {
                    radius: Theme.radius
                    color: place.chosen || (place.down && ripple.flat) ? Theme.surface300 : Theme.surface0
                    border.width: place.chosen ? Theme.dp(2) : 0
                    border.color: Theme.accent
                    Behavior on color { ColorAnimation { duration: Theme.durationFast } }
                    Ripple {
                        id: ripple
                        pressed: place.pressed
                        pressX: place.pressX
                        pressY: place.pressY
                        radius: parent.radius
                        color: Theme.ink
                    }
                }
                contentItem: Item {
                    Column {
                        anchors.centerIn: parent
                        width: parent.width - Theme.dp(8)
                        spacing: Theme.dp(4)
                        Text {
                            width: parent.width
                            horizontalAlignment: Text.AlignHCenter
                            text: place.modelData.name
                            textFormat: Text.PlainText
                            wrapMode: Text.Wrap
                            maximumLineCount: 2
                            elide: Text.ElideRight
                            color: place.chosen ? Theme.ink : Theme.inkSecondary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontSmall
                            font.weight: place.chosen ? Font.DemiBold : Font.Normal
                        }
                        Row {
                            anchors.horizontalCenter: parent.horizontalCenter
                            visible: place.here.length > 0
                            // More than fit lie over each other.
                            spacing: place.here.length > 3 ? -Theme.dp(8) : Theme.dp(4)
                            Repeater {
                                model: place.here
                                Item {
                                    id: who
                                    required property var modelData
                                    width: Theme.dp(20)
                                    height: Theme.dp(20)
                                    IconImage {
                                        anchors.fill: parent
                                        visible: who.modelData.own
                                        source: who.modelData.own ? "qrc:/icons/speaker.svg" : ""
                                        sourceSize: Qt.size(width, height)
                                        color: Theme.ink
                                    }
                                    Image {
                                        anchors.fill: parent
                                        visible: !who.modelData.own
                                        source: who.modelData.emoji
                                                ? "image://emoji/" + encodeURIComponent(who.modelData.emoji) : ""
                                        sourceSize: Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
                                    }
                                }
                            }
                        }
                    }
                }
            }
        }
    }

    // Everyone's at once. A phone's own volume is its keys', as with the guests.
    // Left low, it's here also once the others are gone.
    RowLayout {
        id: overall
        readonly property real level: room.nowPlaying && room.nowPlaying.volume !== undefined ? room.nowPlaying.volume : 100
        objectName: "speakersOverall"
        Layout.fillWidth: true
        visible: room.speakers.length > 1 || level < 100
        spacing: Theme.dp(12)
        IconImage {
            Layout.preferredWidth: Theme.dp(56)
            Layout.preferredHeight: Theme.dp(24)
            // Beside the slider, not the words over it.
            Layout.alignment: Qt.AlignBottom
            Layout.bottomMargin: (overallVolume.height - height) / 2
            source: "qrc:/icons/volume_up.svg"
            sourceSize: Qt.size(Theme.dp(24), Theme.dp(24))
            fillMode: Image.PreserveAspectFit
            color: Theme.inkSecondary
        }
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 0
            BodyText {
                text: qsTr("Overall volume")
                color: Theme.inkSecondary
                font.pixelSize: Theme.fontSmall
            }
            AppSlider {
                id: overallVolume
                objectName: "speakersOverallVolume"
                enabled: !room.calibrating
                Accessible.name: qsTr("Overall volume")
                from: 0
                to: 100
                stepSize: 1
                onMoved: if (room.nowPlaying) room.nowPlaying.setVolume(Math.round(value))
                Binding on value {
                    when: !overallVolume.pressed
                    value: overall.level
                    restoreMode: Binding.RestoreNone
                }
            }
        }
        Text {
            Layout.preferredWidth: Theme.dp(44)
            Layout.alignment: Qt.AlignBottom
            Layout.preferredHeight: overallVolume.height
            verticalAlignment: Text.AlignVCenter
            horizontalAlignment: Text.AlignRight
            text: qsTr("%1%").arg(Math.round(overallVolume.value))
            color: Theme.inkSecondary
            font.family: Theme.fontFamily
            font.pixelSize: Theme.fontSmall
        }
    }

    // A row for each, so that all are adjusted side by side.
    Repeater {
        model: room.speakers.length
        ColumnLayout {
            id: row
            required property int index
            readonly property var speaker: room.speakers[index] || null
            readonly property string speakerId: speaker ? speaker.id : ""
            readonly property bool own: speaker !== null && speaker.own === true
            objectName: "speakerRow"
            Layout.fillWidth: true
            visible: room.speakers.length > 1
            spacing: 0
            RowLayout {
                Layout.fillWidth: true
                spacing: Theme.dp(12)
                Chip {
                    id: chip
                    objectName: "speakerChip"
                    Layout.preferredWidth: Theme.dp(56)
                    checkable: false
                    checked: room.chosen !== null && room.chosen.id === row.speakerId
                    iconSource: row.own ? "qrc:/icons/speaker.svg" : ""
                    Accessible.name: row.own ? qsTr("This device") : row.speaker ? row.speaker.emoji : ""
                    onClicked: room.chosenId = row.speakerId
                    Image {
                        anchors.centerIn: parent
                        visible: !row.own
                        width: Theme.dp(24)
                        height: Theme.dp(24)
                        source: row.speaker && !row.own ? "image://emoji/" + encodeURIComponent(row.speaker.emoji) : ""
                        sourceSize: Qt.size(width * Screen.devicePixelRatio, height * Screen.devicePixelRatio)
                    }
                }
                AppSlider {
                    id: volume
                    objectName: "speakerVolume"
                    Layout.fillWidth: true
                    enabled: !room.calibrating
                    Accessible.name: qsTr("Volume")
                    from: 0
                    to: 100
                    stepSize: 1
                    onMoved: if (room.remote) room.remote.setSpeakerVolume(row.speakerId, Math.round(value))
                    Binding on value {
                        when: !volume.pressed
                        value: row.speaker && row.speaker.volume !== undefined ? row.speaker.volume : 100
                        restoreMode: Binding.RestoreNone
                    }
                }
                Text {
                    Layout.preferredWidth: Theme.dp(44)
                    horizontalAlignment: Text.AlignRight
                    text: qsTr("%1%").arg(Math.round(volume.value))
                    color: Theme.inkSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSmall
                }
            }
            RowLayout {
                Layout.fillWidth: true
                BodyText {
                    text: qsTr("Correction")
                    color: Theme.inkSecondary
                    font.pixelSize: Theme.fontSmall
                }
                SpeakerWave {
                    objectName: "speakerSignal"
                    signal: room._signals[row.speakerId]
                }
                Text {
                    objectName: "speakerLimited"
                    // As loud as it goes.
                    visible: room._limited.indexOf(row.speakerId) >= 0
                    text: qsTr("max")
                    color: Theme.inkSecondary
                    font.family: Theme.fontFamily
                    font.pixelSize: Theme.fontSmall
                }
                Stepper {
                    id: offset
                    objectName: "speakerOffset"
                    // What it has been stepped to: sent once the taps are over,
                    // as every change makes the speaker start anew.
                    property int pending: 0
                    value: settled.running ? pending : row.speaker ? Math.round(row.speaker.offsetMs) : 0
                    enabled: !room.calibrating
                    from: -room.offsetMax
                    to: room.offsetMax
                    step: room.offsetStep
                    suffix: " " + qsTr("%1 ms").arg("").trim()
                    onMoved: (value) => {
                        pending = value
                        settled.restart()
                    }
                    Timer {
                        id: settled
                        interval: 300
                        onTriggered: if (room.remote) room.remote.setSpeakerOffset(row.speakerId, offset.pending)
                    }
                }
                IconButton {
                    objectName: "speakerStop"
                    opacity: row.own ? 0 : 1
                    enabled: !row.own
                    iconName: "close"
                    color: Theme.inkSecondary
                    Accessible.name: qsTr("Stop")
                    onClicked: if (room.remote) room.remote.stopSpeaker(row.speakerId)
                }
            }
        }
    }

    SpeakerCalibration {
        id: calibration
        Layout.fillWidth: true
        remote: room.remote
        platform: room.platform
        visible: room.speakers.length > 1 && room.remote !== null && room.remote.calibrationAvailable === true
    }

    BodyText {
        objectName: "speakerHint"
        text: room.speakers.length < 2
              ? qsTr("No speakers yet. Open the remote on another device, then its player, and tap the speaker icon at the top.")
              : calibration.seen && room.remote.calibrationHint
              ? room.remote.calibrationHint
              : !room.guestChosen
              ? qsTr("The others keep in step with this device. If its own sound is heard late, as with a Bluetooth speaker, move towards the minus.")
              : qsTr("If this speaker is heard late, move towards the minus until the echo is gone. Bluetooth speakers need it.")
        color: Theme.inkSecondary
        font.pixelSize: Theme.fontSmall
    }
}
