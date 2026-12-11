import QtQuick

SettingsSubpage {
    id: page
    title: qsTr("Network")

    // `proxy`: the row of the one to edit, null for a new one.
    signal proxyRequested(var proxy)

    SettingsGroup {
        description: qsTr("Choose a source's proxy in that source's settings.")
        Repeater {
            model: page.backend.settingsProxies
            SettingsRow {
                required property var model
                objectName: "proxyRow_" + model.title
                text: model.title
                subtitle: model.host + ":" + model.port
                // The model is a replica that fetches a role on its first read, and
                // only the title and the address are read to draw the row. Reading
                // the rest here as well gets them in before a tap, which would
                // otherwise find the id empty and open a new proxy half filled in.
                readonly property var proxy: ({
                    proxyId: model.proxyId, name: model.name, kind: model.kind, host: model.host,
                    port: model.port, username: model.username, password: model.password })
                onClicked: if (proxy.proxyId !== "") page.proxyRequested(proxy)
            }
        }
        SettingsRow {
            objectName: "addProxy"
            text: qsTr("Add proxy")
            onClicked: page.proxyRequested(null)
        }
    }
}
