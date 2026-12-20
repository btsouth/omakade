import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

Rectangle {
    id: panel
    objectName: "gamingSetupPanel"
    required property var host
    readonly property bool couchMode: host.couchMode
    readonly property real uiScale: couchMode ? 1.15 : UiMetrics.textScale
    anchors.fill: parent
    z: 86
    visible: GamingSetup !== null && GamingSetup.panelOpen
    color: Qt.alpha(Theme.background, 0.78)

    function focusFirst() {
        Qt.callLater(function() {
            if (!panel.visible) return
            doneButton.forceActiveFocus()
        })
    }

    function reveal(item) {
        if (!item || !host.isWithin(item, scroll)) return
        const position = item.mapToItem(scroll, 0, 0)
        const margin = 16
        if (position.y < margin) {
            scroll.contentY = Math.max(scroll.originY, scroll.contentY + position.y - margin)
        } else if (position.y + item.height > scroll.height - margin) {
            scroll.contentY = Math.min(
                        scroll.originY + Math.max(0, scroll.contentHeight - scroll.height),
                        scroll.contentY + position.y + item.height - scroll.height + margin)
        }
    }

    onVisibleChanged: {
        if (visible) {
            if (GamingSetup) GamingSetup.refresh()
            GameModeShortcut.refresh()
            GameModeGuideButton.refresh()
            focusFirst()
        }
    }

    MouseArea {
        anchors.fill: parent
        onClicked: {
            if (GamingSetup) GamingSetup.closePanel()
            Qt.callLater(host.focusCurrentSurface)
        }
    }

    Rectangle {
        id: card
        anchors.centerIn: parent
        width: Math.min(parent.width - 48, Math.round(740 * panel.uiScale))
        height: Math.min(parent.height - 48, Math.round(680 * panel.uiScale))
        radius: panel.couchMode ? 18 : 12
        color: Theme.lighterBackground
        border.color: Qt.alpha(Theme.foreground, 0.16)
        border.width: 1

        MouseArea { anchors.fill: parent }

        ColumnLayout {
            anchors.fill: parent
            anchors.margins: panel.couchMode ? 24 : 20
            spacing: 14

            RowLayout {
                Layout.fillWidth: true
                spacing: 12
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 4
                    Text {
                        textFormat: Text.PlainText
                        text: "GAMING SETUP"
                        color: Theme.accent
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * panel.uiScale
                        font.weight: Font.Bold
                    }
                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: "Turn on Game Mode shortcuts, the controller Home button, Highlights, and Omarchy gaming tools."
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting * panel.uiScale
                    }
                }
                GlassButton {
                    id: refreshButton
                    objectName: "gamingSetupRefreshButton"
                    compact: true
                    text: "REFRESH"
                    onClicked: {
                        if (GamingSetup) GamingSetup.refresh()
                        GameModeShortcut.refresh()
                        GameModeGuideButton.refresh()
                    }
                }
            }

            Rectangle {
                Layout.fillWidth: true
                height: 1
                color: Qt.alpha(Theme.foreground, 0.12)
            }

            Flickable {
                id: scroll
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                contentWidth: width
                contentHeight: contentColumn.implicitHeight
                boundsBehavior: Flickable.StopAtBounds

                ColumnLayout {
                    id: contentColumn
                    width: scroll.width
                    spacing: 14

                    Text {
                        textFormat: Text.PlainText
                        text: "ESSENTIAL CONTROLS"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * panel.uiScale
                        font.weight: Font.DemiBold
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: GameModeShortcut.available
                        spacing: 12
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                textFormat: Text.PlainText
                                text: GameModeShortcut.keyLabel + " shortcut"
                                color: Theme.foreground
                                font.family: Theme.fontFamily
                                font.pixelSize: UiMetrics.body * panel.uiScale
                            }
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: GameModeShortcut.statusText !== ""
                                      ? GameModeShortcut.statusText
                                      : GameModeShortcut.bound
                                        ? "Bound in ~/.config/hypr/bindings.lua."
                                        : GameModeShortcut.takenBy !== ""
                                          ? "Already used by " + GameModeShortcut.takenBy + "."
                                          : "Opens Game Mode, or the in-game guide over a running game."
                                color: Theme.mutedText
                                font.family: Theme.fontFamily
                                font.pixelSize: UiMetrics.supporting * panel.uiScale
                            }
                        }
                        GlassButton {
                            objectName: "gamingSetupShortcutButton"
                            compact: true
                            visible: GameModeShortcut.bound || GameModeShortcut.takenBy === ""
                            enabled: !GameModeShortcut.busy
                            primary: !GameModeShortcut.bound
                            text: GameModeShortcut.bound ? "BOUND" : "BIND"
                            onClicked: GameModeShortcut.bound ? GameModeShortcut.remove() : GameModeShortcut.add()
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        visible: GameModeGuideButton.available
                        spacing: 12
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                textFormat: Text.PlainText
                                text: "Controller Home button"
                                color: Theme.foreground
                                font.family: Theme.fontFamily
                                font.pixelSize: UiMetrics.body * panel.uiScale
                            }
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: GameModeGuideButton.statusText !== ""
                                      ? GameModeGuideButton.statusText
                                      : "Short press opens the in-game guide over a game, or Game Mode from the desktop."
                                color: Theme.mutedText
                                font.family: Theme.fontFamily
                                font.pixelSize: UiMetrics.supporting * panel.uiScale
                            }
                        }
                        GlassButton {
                            objectName: "gamingSetupGuideButton"
                            compact: true
                            enabled: !GameModeGuideButton.busy
                            primary: !GameModeGuideButton.enabled
                            text: GameModeGuideButton.enabled ? "ENABLED" : "ENABLE"
                            onClicked: if (GameModeGuideButton.enabled) GameModeGuideButton.disable(); else GameModeGuideButton.enable()
                        }
                    }

                    ThemedCheckBox {
                        objectName: "gamingSetupRecordPlaytime"
                        Layout.fillWidth: true
                        uiScale: panel.uiScale
                        checked: Preferences.trackPlaySessions
                        text: "Record local playtime history for Stats and Year in Review (stored locally only)"
                        onClicked: {
                            Preferences.trackPlaySessions = checked
                            if (checked && !!SessionRecorderStatus && !SessionRecorderStatus.recorderRunning)
                                SessionRecorderStatus.startService()
                        }
                    }

                    ThemedCheckBox {
                        objectName: "gamingSetupHighlights"
                        Layout.fillWidth: true
                        uiScale: panel.uiScale
                        enabled: GamingSetup !== null && GamingSetup.recorderInstalled
                        checked: Preferences.highlights
                        text: GamingSetup !== null && GamingSetup.recorderInstalled
                              ? "Highlights replay buffer (save the last 30 s and Steam achievement clips)"
                              : "Highlights replay buffer (install gpu-screen-recorder to enable)"
                        onClicked: {
                            Preferences.highlights = checked
                            if (checked && !!SessionRecorderStatus && !SessionRecorderStatus.recorderRunning)
                                SessionRecorderStatus.startService()
                        }
                    }

                    ThemedCheckBox {
                        objectName: "gamingSetupFeralGameMode"
                        Layout.fillWidth: true
                        uiScale: panel.uiScale
                        enabled: GamingSetup !== null && GamingSetup.gamemodeInstalled
                        checked: Preferences.gameModeByDefault
                        text: GamingSetup !== null && GamingSetup.gamemodeInstalled
                              ? "Feral GameMode (CPU boost) for Omakade-started games"
                              : "Feral GameMode (CPU boost; install Gaming Tools below)"
                        onClicked: Preferences.gameModeByDefault = checked
                    }

                    ThemedCheckBox {
                        objectName: "gamingSetupHoldLaunchers"
                        Layout.fillWidth: true
                        uiScale: panel.uiScale
                        visible: GameMode.displayManaged
                        checked: GameMode.holdLaunchers
                        text: "Hold launcher splash windows behind Omakade in Game Mode"
                        onClicked: GameMode.holdLaunchers = checked
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        height: 1
                        color: Qt.alpha(Theme.foreground, 0.12)
                        visible: GamingSetup !== null && GamingSetup.onOmarchy && GamingSetup.installers.length > 0
                    }

                    Text {
                        textFormat: Text.PlainText
                        visible: GamingSetup !== null && GamingSetup.onOmarchy && GamingSetup.installers.length > 0
                        text: "OMARCHY GAMING INSTALLERS"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * panel.uiScale
                        font.weight: Font.DemiBold
                    }

                    Text {
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        visible: GamingSetup !== null && GamingSetup.onOmarchy && GamingSetup.installers.length > 0 && panel.couchMode
                        text: "Package installers ask for your sudo password in a terminal. Switch to desktop mode to run them."
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting * panel.uiScale
                    }

                    Repeater {
                        model: GamingSetup !== null ? GamingSetup.installers : []
                        Rectangle {
                            required property var modelData
                            Layout.fillWidth: true
                            implicitHeight: rowContent.implicitHeight + 18
                            radius: 8
                            color: Qt.alpha(Theme.foreground, 0.04)
                            border.color: Qt.alpha(Theme.foreground, 0.14)
                            border.width: 1

                            RowLayout {
                                id: rowContent
                                anchors.left: parent.left
                                anchors.right: parent.right
                                anchors.verticalCenter: parent.verticalCenter
                                anchors.margins: 10
                                spacing: 12

                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: 2
                                    Text {
                                        textFormat: Text.PlainText
                                        text: modelData.label + " · " + modelData.description
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        color: Theme.foreground
                                        font.family: Theme.fontFamily
                                        font.pixelSize: UiMetrics.body * panel.uiScale
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        text: modelData.sideEffect
                                        Layout.fillWidth: true
                                        wrapMode: Text.Wrap
                                        color: Theme.mutedText
                                        font.family: Theme.fontFamily
                                        font.pixelSize: UiMetrics.supporting * panel.uiScale
                                    }
                                }

                                GlassButton {
                                    compact: true
                                    enabled: !modelData.installed && modelData.available
                                             && !(panel.couchMode && modelData.needsSudo)
                                    text: modelData.installed
                                          ? "INSTALLED"
                                          : (panel.couchMode && modelData.needsSudo ? "DESKTOP ONLY" : "INSTALL")
                                    onClicked: {
                                        if (GamingSetup) GamingSetup.launchInstaller(modelData.id)
                                    }
                                }
                            }
                        }
                    }

                    Text {
                        objectName: "gamingSetupStatusMessage"
                        textFormat: Text.PlainText
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        visible: GamingSetup !== null && GamingSetup.statusMessage.length > 0
                        text: GamingSetup !== null ? GamingSetup.statusMessage : ""
                        color: Theme.accent
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting * panel.uiScale
                    }
                }
            }

            RowLayout {
                Layout.fillWidth: true
                spacing: 10
                GlassButton {
                    objectName: "gamingSetupSourcesButton"
                    compact: true
                    text: "SET UP SOURCES"
                    onClicked: {
                        if (GamingSetup) GamingSetup.closePanel()
                        host.openSourceSettings()
                    }
                }
                Item { Layout.fillWidth: true }
                GlassButton {
                    id: doneButton
                    objectName: "gamingSetupDoneButton"
                    compact: true
                    primary: true
                    text: "DONE"
                    onClicked: {
                        if (GamingSetup) {
                            GamingSetup.dismissBanner()
                            GamingSetup.closePanel()
                        }
                        Qt.callLater(host.focusCurrentSurface)
                    }
                }
            }
        }
    }
}
