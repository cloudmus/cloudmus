import QtQuick
import QtQuick.Controls.Basic
import QtQuick.Layouts

// The shell of a settings page: the bar with the back button, and the groups
// in a column that scrolls. The page's `title` is the bar's.
Page {
    id: page
    bottomPadding: Theme.pageInsetBottom

    property QtObject backend
    property QtObject platform
    default property alias groups: content.data
    signal closeRequested()

    background: Rectangle { color: Theme.surface0 }

    header: PageBar {
        title: page.title
        onBackRequested: page.closeRequested()
    }

    ScrollArea {
        anchors.fill: parent
        anchors.leftMargin: Theme.padding
        anchors.rightMargin: Theme.padding
        contentHeight: content.implicitHeight + Theme.padding * 2
        clip: true

        ColumnLayout {
            id: content
            y: Theme.padding
            width: parent.width
            spacing: Theme.settingsGroupGap
        }
    }
}
