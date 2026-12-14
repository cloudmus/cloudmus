import QtQuick

SettingsSubpage {
    id: page
    title: qsTr("Caching")

    readonly property QtObject screen: backend.settingsScreen
    pullRefreshEnabled: screen !== null
    onRefreshRequested: if (screen !== null) screen.refreshCachesUsage()

    // What the covers take on the disk is walked on demand; the page is the
    // demand.
    Component.onCompleted: {
        if (screen !== null)
            screen.refreshCachesUsage()
    }

    SettingsGroup {
        title: qsTr("Tracks")
        SettingStepper {
            objectName: "cacheSize"
            title: qsTr("Disk space for tracks")
            value: page.screen ? page.screen.tracksMaxMb : 0
            to: 65536
            step: 256
            suffix: " " + qsTr("MB")
            onMoved: (value) => page.screen.setTracksMaxMb(value)
        }
        CacheUsageCell {
            usedObjectName: "cacheUsed"
            clearObjectName: "clearCache"
            barObjectName: "cacheBar"
            usedText: page.screen ? page.screen.tracksUsedText : ""
            fraction: page.screen ? page.screen.tracksUsedFraction : 0
            nearlyFull: page.screen ? page.screen.nearlyFullFraction : 1
            onClearRequested: page.screen.clearTracks()
        }
    }

    SettingsGroup {
        title: qsTr("Covers")
        SettingStepper {
            objectName: "coversDiskSize"
            title: qsTr("Disk space for covers")
            value: page.screen ? page.screen.coversDiskMaxMb : 0
            to: 65536
            step: 256
            suffix: " " + qsTr("MB")
            onMoved: (value) => page.screen.setCoversDiskMaxMb(value)
        }
        CacheUsageCell {
            usedObjectName: "coversUsed"
            clearObjectName: "clearCovers"
            barObjectName: "coversBar"
            usedText: page.screen ? page.screen.coversDiskUsedText : ""
            fraction: page.screen ? page.screen.coversDiskUsedFraction : 0
            nearlyFull: page.screen ? page.screen.nearlyFullFraction : 1
            onClearRequested: page.screen.clearCovers()
        }
        SettingStepper {
            objectName: "coversMemory"
            title: qsTr("Memory for covers")
            value: page.screen ? page.screen.coversMemoryMb : 0
            from: page.screen ? page.screen.coversMemoryMinMb : 0
            to: page.screen ? page.screen.coversMemoryMaxMb : 0
            step: 32
            suffix: " " + qsTr("MB")
            onMoved: (value) => page.screen.setCoversMemoryMb(value)
        }
    }

    // Set apart: it's the disk's, not a cache's.
    SettingsGroup {
        SettingStepper {
            objectName: "diskReserve"
            title: qsTr("Keep free on the disk")
            value: page.screen ? page.screen.reserveMb : 0
            to: 65536
            step: 256
            suffix: " " + qsTr("MB")
            onMoved: (value) => page.screen.setReserveMb(value)
        }
        SettingsCell {
            shown: page.screen !== null && page.screen.diskFreeText !== ""
            SettingText {
                objectName: "diskFree"
                title: qsTr("%1 free now").arg(page.screen ? page.screen.diskFreeText : "")
            }
        }
    }
}
