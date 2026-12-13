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
    property alias pullRefreshEnabled: scroll.pullRefreshEnabled
    property alias refreshing: scroll.refreshing
    default property alias groups: content.data
    signal closeRequested()
    signal refreshRequested()

    background: Rectangle { color: Theme.surface0 }

    header: PageBar {
        title: page.title
        onBackRequested: page.closeRequested()
    }

    ScrollArea {
        id: scroll
        anchors.fill: parent
        anchors.leftMargin: Theme.padding
        anchors.rightMargin: Theme.padding
        contentHeight: content.implicitHeight + Theme.padding * 2
        clip: true
        onRefreshRequested: page.refreshRequested()

        ColumnLayout {
            id: content
            y: Theme.padding
            width: parent.width
            spacing: Theme.settingsGroupGap
        }
    }
}
