import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Controls.impl
import QtQuick.Layouts
import Cloudmus.Mobile

// The app's own picker of a folder or a file, over the whole screen: a head
// unit has no system one, and one dialog behaves the same on every device. It
// starts at the storages (the device's, each USB drive and card: Platform's
// storageVolumes), and goes down into their folders. In a folder it takes,
// "Choose this folder" is pinned at the bottom and the files inside are only
// shown, faded; in a file it takes, a tap on a file picks it. Back returns
// from the folders gone into here, and closes from the one it was opened at (the
// Up button is what leaves that one). `picked` says what was chosen.
Popup {
    id: picker

    // Ui::Platform: the storages, and the question for the permission to read them.
    property QtObject platform: null
    // "directory" or "file".
    property string kind: "directory"
    // The files shown in a folder, as extensions (lower case, no dot); none: any file,
    // and in a folder picker, the audio.
    property var extensions: []
    readonly property bool choosingFolder: kind !== "file"
    readonly property var audioExtensions: folder.audioExtensions()
    readonly property var volumes: platform && platform.storageVolumes ? platform.storageVolumes : []
    signal picked(string path)

    // "" at the top: the storages themselves.
    property string currentPath: ""
    // The storage the folder is on, as it was when entered: if it's gone from
    // `volumes` later, it was taken out.
    property string _volumePath: ""
    property string _volumeTitle: ""
    property string removedNotice: ""
    // How many folders down it was taken since it opened: what Back has to return from.
    property int _descended: 0
    readonly property bool atTop: currentPath === ""
    readonly property var currentVolume: volumeOf(currentPath)
    readonly property bool volumeUnreadable: currentVolume !== null && currentVolume.readable === false
    readonly property bool denied: !atTop && (volumeUnreadable || folder.state === FolderModel.Denied)

    // Shows it: `start` is the field's value, a folder, or a file in the folder to
    // start at; anywhere but on a storage, it starts at the top.
    function show(kind, start, extensions) {
        picker.kind = kind
        picker.extensions = extensions || []
        picker.removedNotice = ""
        picker._descended = 0
        let at = start || ""
        // A file's folder, if the value is a file that's there.
        if (at !== "" && !folder.isFolder(at) && folder.isFile(at))
            at = folder.parentPath(at)
        if (at !== "" && folder.isFolder(at) && volumeOf(at) !== null)
            goTo(at)
        else
            goTop()
        open()
    }

    function _trimmed(path) {
        return path.length > 1 && path.endsWith("/") ? path.slice(0, -1) : path
    }
    function volumeOf(path) {
        if (!path)
            return null
        const target = _trimmed(path)
        let best = null
        for (const volume of picker.volumes) {
            const root = _trimmed(volume.path)
            const inside = target === root || target.startsWith(root === "/" ? "/" : root + "/")
            if (inside && (best === null || root.length > _trimmed(best.path).length))
                best = volume
        }
        return best
    }
    function goTo(path) {
        const volume = volumeOf(path)
        currentPath = path
        _volumePath = volume ? volume.path : ""
        _volumeTitle = volume ? volume.title : ""
    }
    // Into a storage or a folder of the one shown.
    function goInto(path) {
        goTo(path)
        ++_descended
    }
    function goTop() {
        currentPath = ""
        _descended = 0
        _volumePath = ""
        _volumeTitle = ""
    }
    // One level up: out of a storage's root to the top.
    function up() {
        if (atTop)
            return
        _descended = Math.max(0, _descended - 1)
        const volume = currentVolume
        const above = folder.parentPath(currentPath)
        if (volume === null || above === "" || _trimmed(volume.path) === _trimmed(currentPath))
            goTop()
        else
            goTo(above)
    }
    // What Back does.
    function back() {
        if (_descended > 0)
            up()
        else
            close()
    }
    function choose(path) {
        picked(path)
        close()
    }
    // The path in readable parts: the storages, the one it's on, the folders in it.
    readonly property var crumbs: {
        const parts = [{ title: qsTr("Storage"), path: "", icon: "" }]
        if (atTop)
            return parts
        // Not `currentVolume`: it may still be of the path before this one.
        const volume = volumeOf(currentPath)
        const root = volume !== null ? _trimmed(volume.path) : "/"
        if (volume !== null)
            parts.push({ title: volume.title, path: volume.path, icon: volume.removable ? "usb_drive" : "smartphone" })
        let at = root === "/" ? "" : root
        for (const name of _trimmed(currentPath).slice(at.length).split("/")) {
            if (name === "")
                continue
            at += "/" + name
            parts.push({ title: name, path: at, icon: "" })
        }
        return parts
    }
    // To a folder the path goes through: as many levels up at once.
    function goToCrumb(index) {
        const levels = crumbs.length - 1 - index
        const path = crumbs[index].path
        if (path === "") {
            goTop()
        } else {
            _descended = Math.max(0, _descended - levels)
            goTo(path)
        }
    }
    readonly property bool compact: height < Theme.dp(480)

    // The storages changed: one that was taken out under the folder in it
    // sends the picker back to the top, with the reason.
    onVolumesChanged: {
        if (_volumePath !== "" && volumes.every(volume => volume.path !== _volumePath)) {
            removedNotice = qsTr("“%1” was removed.").arg(_volumeTitle)
            goTop()
        }
        folder.reload()
    }
    // Its folder is gone with the storage that's still listed: the same.
    Connections {
        target: folder
        function onStateChanged() {
            if (folder.state === FolderModel.Gone && !picker.atTop && picker._volumePath !== "" && !picker.volumeUnreadable
                && !folder.isFolder(picker._volumePath)) {
                picker.removedNotice = qsTr("“%1” was removed.").arg(picker._volumeTitle)
                picker.goTop()
            }
        }
    }

    readonly property SwipeShield _shield: SwipeShield { active: picker.visible }
    parent: Overlay.overlay
    width: parent ? parent.width : 0
    height: parent ? parent.height : 0
    padding: 0
    modal: true
    dim: false
    // Back comes to it: it may have a folder to return to before closing.
    focus: true
    closePolicy: Popup.NoAutoClose

    // Comes up from a little lower and goes back down.
    property real rise: 0
    enter: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; from: 0; to: 1; duration: Theme.durationPage; easing.type: Easing.OutCubic }
            NumberAnimation { property: "rise"; from: 1; to: 0; duration: Theme.durationPage; easing.type: Easing.OutCubic }
        }
    }
    exit: Transition {
        ParallelAnimation {
            NumberAnimation { property: "opacity"; to: 0; duration: Theme.durationFast; easing.type: Easing.InCubic }
            NumberAnimation { property: "rise"; to: 1; duration: Theme.durationFast; easing.type: Easing.InCubic }
        }
    }

    background: Rectangle { color: Theme.surface0 }

    // Nothing of the page is seen under it once it's all the way in, so it
    // isn't drawn: some renderers let its texts and icons through.
    Binding {
        target: picker.parent ? picker.parent.ApplicationWindow.window?.contentItem ?? null : null
        property: "opacity"
        value: 0
        when: picker.opened
    }

    FolderModel {
        id: folder
        path: picker.currentPath
        extensions: picker.extensions.length > 0 ? picker.extensions
                  : picker.choosingFolder ? picker.audioExtensions : []
    }

    contentItem: FocusScope {
        id: root
        focus: true
        // Taken as it's pressed: Android closes the window on the release of a
        // Back nothing took.
        Keys.onBackPressed: (event) => { event.accepted = true; picker.back() }
        Keys.onEscapePressed: (event) => { event.accepted = true; picker.back() }
        transform: Translate { y: picker.rise * Theme.dp(48) }

        // What's under the status bar and the navigation bar is kept clear; the
        // column of a wide screen is not stretched across all of it.
        readonly property real columnWidth: Math.min(width - Theme.insetLeft - Theme.insetRight, Theme.dp(720))

        ColumnLayout {
            anchors.fill: parent
            anchors.topMargin: Theme.insetTop
            anchors.bottomMargin: Theme.insetBottom
            anchors.leftMargin: Theme.insetLeft
            anchors.rightMargin: Theme.insetRight
            spacing: 0

            PageBar {
                Layout.fillWidth: true
                title: picker.choosingFolder ? qsTr("Choose a folder") : qsTr("Choose a file")
                onBackRequested: picker.back()
            }

            // Where it is, and the way up.
            Rectangle {
                Layout.fillWidth: true
                implicitHeight: Theme.touch + Theme.dp(8)
                color: Theme.surface100
                RowLayout {
                    width: root.columnWidth
                    height: parent.height
                    x: (parent.width - width) / 2
                    spacing: 0
                    IconButton {
                        objectName: "pathPickerUp"
                        Layout.leftMargin: Theme.dp(4)
                        iconName: "arrow_upward"
                        enabled: !picker.atTop
                        Accessible.name: qsTr("Up")
                        onClicked: picker.up()
                    }
                    PathCrumbs {
                        objectName: "pathPickerPath"
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        fadeColor: Theme.surface100
                        parts: picker.crumbs
                        onChosen: (index) => picker.goToCrumb(index)
                    }
                }
            }

            Item {
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true

                // 1 at the top (the storages), 0 in a folder: the two lists cross.
                property real topness: picker.atTop ? 1 : 0
                Behavior on topness { NumberAnimation { duration: Theme.durationPage; easing.type: Easing.OutCubic } }
                id: content

                // The storages.
                ScrollList {
                    id: volumeList
                    objectName: "pathPickerVolumes"
                    anchors.fill: parent
                    visible: content.topness > 0
                    opacity: content.topness
                    enabled: picker.atTop
                    clip: true
                    topMargin: Theme.spacing
                    bottomMargin: Theme.padding
                    model: picker.volumes
                    header: Item {
                        width: volumeList.width
                        height: removed.height
                        Item {
                            id: removed
                            width: root.columnWidth
                            x: (parent.width - width) / 2
                            height: picker.removedNotice !== "" ? note.implicitHeight + Theme.padding * 2 : 0
                            clip: true
                            Behavior on height { NumberAnimation { duration: Theme.durationPage; easing.type: Easing.OutCubic } }
                            Rectangle {
                                anchors.fill: parent
                                anchors.leftMargin: Theme.padding
                                anchors.rightMargin: Theme.padding
                                anchors.topMargin: Theme.spacing
                                anchors.bottomMargin: Theme.spacing
                                radius: Theme.radius
                                color: Theme.surface200
                                Text {
                                    id: note
                                    objectName: "pathPickerRemoved"
                                    anchors.verticalCenter: parent.verticalCenter
                                    x: Theme.padding
                                    width: parent.width - Theme.padding * 2
                                    text: picker.removedNotice
                                    textFormat: Text.PlainText
                                    wrapMode: Text.Wrap
                                    color: Theme.ink
                                    font.family: Theme.fontFamily
                                    font.pixelSize: Theme.fontBody
                                }
                            }
                        }
                    }
                    delegate: PickerRow {
                        required property int index
                        required property var modelData
                        objectName: "volume_" + index
                        width: volumeList.width
                        columnWidth: root.columnWidth
                        iconName: modelData.removable ? "usb_drive" : "smartphone"
                        title: modelData.title
                        subtitle: modelData.readable === false ? qsTr("Needs permission to read")
                                : modelData.removable ? qsTr("USB drive or card") : ""
                        chevron: true
                        onClicked: {
                            picker.removedNotice = ""
                            picker.goInto(modelData.path)
                        }
                    }
                }

                // The folder.
                ScrollList {
                    id: folderList
                    objectName: "pathPickerList"
                    anchors.fill: parent
                    visible: content.topness < 1
                    opacity: (1 - content.topness) * (folder.state === FolderModel.Loading ? 0.45 : 1)
                    Behavior on opacity { NumberAnimation { duration: Theme.durationFast } }
                    enabled: !picker.atTop && !picker.denied
                    clip: true
                    topMargin: Theme.spacing
                    bottomMargin: Theme.padding
                    model: picker.atTop || picker.denied ? null : folder
                    // The rows are the last folder's, told anew: another folder
                    // is seen from its beginning, the same one read again from
                    // where it was.
                    property string _listed: ""
                    Connections {
                        target: folder
                        function onStateChanged() {
                            if (folder.state === FolderModel.Loading || folderList._listed === folder.path)
                                return
                            folderList._listed = folder.path
                            folderList.cancelFlick()
                            folderList.positionViewAtBeginning()
                        }
                    }
                    delegate: PickerRow {
                        required property int index
                        required property string name
                        required property string path
                        required property bool isDir
                        objectName: "entry_" + name
                        width: folderList.width
                        columnWidth: root.columnWidth
                        iconName: isDir ? "folder" : "music_note"
                        title: name
                        chevron: isDir
                        // A folder picker only shows the files: they're what
                        // the folder holds, not what's picked.
                        faded: !isDir && picker.choosingFolder
                        enabled: isDir || !picker.choosingFolder
                        onClicked: isDir ? picker.goInto(path) : picker.choose(path)
                    }
                }

                // Nothing to list: why.
                Item {
                    id: notice
                    objectName: "pathPickerNotice"
                    anchors.fill: parent
                    // "loading", "denied", "empty", "gone" or "".
                    readonly property string kind: picker.atTop ? ""
                        : picker.denied ? "denied"
                        : folder.state === FolderModel.Gone ? "gone"
                        : folder.state === FolderModel.Empty ? "empty"
                        : ""
                    property real presence: kind !== "" ? 1 : 0
                    Behavior on presence { NumberAnimation { duration: Theme.durationPage; easing.type: Easing.OutCubic } }
                    visible: presence > 0
                    opacity: presence
                    // Kept while it fades out.
                    property string shownKind: ""
                    onKindChanged: if (kind !== "") shownKind = kind

                    Column {
                        anchors.centerIn: parent
                        anchors.verticalCenterOffset: (1 - notice.presence) * Theme.dp(24)
                        width: Math.min(parent.width - Theme.padding * 2, Theme.dp(420))
                        spacing: Theme.spacing
                        IconImage {
                            anchors.horizontalCenter: parent.horizontalCenter
                            source: "qrc:/icons/" + (notice.shownKind === "denied" ? "block"
                                : notice.shownKind === "gone" ? "usb_drive" : "folder") + ".svg"
                            sourceSize: Qt.size(Theme.dp(56), Theme.dp(56))
                            color: Theme.inkTertiary
                        }
                        Text {
                            objectName: "pathPickerNoticeTitle"
                            width: parent.width
                            text: notice.shownKind === "denied" ? qsTr("CloudMus can't read this yet")
                                : notice.shownKind === "gone" ? qsTr("This folder isn't there any more")
                                : picker.choosingFolder ? qsTr("No music here") : qsTr("Nothing to pick here")
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                            color: Theme.ink
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontTitle
                            font.weight: Font.DemiBold
                        }
                        Text {
                            width: parent.width
                            text: notice.shownKind === "denied" ? qsTr("Allow CloudMus to read files on the device, and what's here will show up.")
                                : notice.shownKind === "gone" ? qsTr("It was moved, deleted or taken out. Go up to look for it.")
                                : picker.choosingFolder ? qsTr("This folder has no audio files in it. You can still choose it, or go into another one.")
                                : qsTr("There is no file here it can open. Go into another folder.")
                            horizontalAlignment: Text.AlignHCenter
                            wrapMode: Text.WordWrap
                            color: Theme.inkSecondary
                            font.family: Theme.fontFamily
                            font.pixelSize: Theme.fontBody
                        }
                        TextButton {
                            objectName: "pathPickerAllow"
                            anchors.horizontalCenter: parent.horizontalCenter
                            visible: notice.shownKind === "denied"
                            enabled: picker.platform !== null
                            text: qsTr("Allow access")
                            tint: Theme.accent
                            onClicked: picker.platform.requestMusicPermission()
                        }
                    }
                }

                CircularLoader {
                    objectName: "pathPickerLoading"
                    anchors.centerIn: parent
                    running: !picker.atTop && !picker.denied && folder.state === FolderModel.Loading && folder.count === 0
                }
            }

            // "Choose this folder", pinned: where it's allowed, and the folder
            // can be read.
            Rectangle {
                id: chooseBar
                Layout.fillWidth: true
                readonly property bool wanted: picker.choosingFolder && !picker.atTop && !picker.denied
                    && folder.state !== FolderModel.Gone
                implicitHeight: wanted ? Theme.touch + (picker.compact ? Theme.spacing : Theme.padding) * 2 : 0
                Behavior on implicitHeight { NumberAnimation { duration: Theme.durationPage; easing.type: Easing.OutCubic } }
                visible: implicitHeight > 0
                clip: true
                color: Theme.surface100
                TextButton {
                    objectName: "pathPickerChoose"
                    width: Math.min(root.columnWidth - Theme.padding * 2, Theme.dp(360))
                    anchors.horizontalCenter: parent.horizontalCenter
                    y: (picker.compact ? Theme.spacing : Theme.padding)
                    enabled: chooseBar.wanted && folder.state !== FolderModel.Loading
                    text: qsTr("Choose this folder")
                    tint: Theme.accent
                    onClicked: picker.choose(picker.currentPath)
                }
            }
        }
    }

    // A row of the lists: a round tile with the icon, the name, a chevron
    // for what opens.
    component PickerRow: ItemDelegate {
        id: row
        property string iconName
        property string title
        property string subtitle
        property bool chevron: false
        property bool faded: false
        property real columnWidth: width

        height: Theme.rowHeight
        leftPadding: 0
        rightPadding: 0
        topPadding: 0
        bottomPadding: 0
        focusPolicy: Qt.NoFocus
        opacity: faded ? 0.45 : 1
        Behavior on opacity { NumberAnimation { duration: Theme.durationFast } }

        background: Item {
            Rectangle {
                width: row.columnWidth
                height: parent.height
                x: (parent.width - width) / 2
                color: row.down && ripple.flat ? Theme.surface300 : "transparent"
                Ripple {
                    id: ripple
                    pressed: row.pressed && row.enabled
                    pressX: row.pressX - parent.x
                    pressY: row.pressY
                    radius: 0
                }
            }
        }
        contentItem: Item {
            RowLayout {
                width: row.columnWidth
                height: parent.height
                x: (parent.width - width) / 2
                spacing: Theme.padding
                Rectangle {
                    Layout.leftMargin: Theme.padding
                    Layout.preferredWidth: Theme.dp(44)
                    Layout.preferredHeight: Theme.dp(44)
                    radius: width / 2
                    color: Theme.surface300
                    IconImage {
                        anchors.centerIn: parent
                        source: "qrc:/icons/" + row.iconName + ".svg"
                        sourceSize: Qt.size(Theme.dp(24), Theme.dp(24))
                        color: Theme.ink
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0
                    Text {
                        Layout.fillWidth: true
                        text: row.title
                        textFormat: Text.PlainText
                        elide: Text.ElideMiddle
                        maximumLineCount: 1
                        color: Theme.ink
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontBody
                        font.weight: Font.Medium
                    }
                    Text {
                        Layout.fillWidth: true
                        visible: row.subtitle !== ""
                        text: row.subtitle
                        textFormat: Text.PlainText
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        color: Theme.inkSecondary
                        font.family: Theme.fontFamily
                        font.pixelSize: Theme.fontSmall
                    }
                }
                IconImage {
                    visible: row.chevron
                    Layout.rightMargin: Theme.padding
                    source: "qrc:/icons/chevron_right.svg"
                    sourceSize: Qt.size(Theme.dp(22), Theme.dp(22))
                    color: Theme.inkTertiary
                    Layout.preferredWidth: Theme.dp(22)
                    Layout.preferredHeight: Theme.dp(22)
                }
            }
        }
    }
}
