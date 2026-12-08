import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One game's GameMode, MangoHud overlay and Gamescope, in Launch Setup. Omakade adds them
// only to games it starts itself; Steam and other launchers have their own settings.
ColumnLayout {
    id: root
    objectName: "gamingToolsPanel"
    property var installation: ({})
    property real uiScale: 1
    // The game runs from a Flatpak emulator, where GameMode and the overlay may not reach it.
    property bool flatpak: false
    property int revision: 0
    readonly property var tools: { const update = revision; return Launcher.gamingTools(installation) }
    readonly property var choiceValues: ["", "on", "off"]
    readonly property string scope: tools.scope || "none"
    visible: scope !== "none"
    spacing: 8

    function populate() {
        gameModeChoice.currentIndex = Math.max(0, choiceValues.indexOf(tools.gamemode || ""))
        overlayChoice.currentIndex = Math.max(0, choiceValues.indexOf(tools.mangohud || ""))
        gamescopeChoice.currentIndex = tools.gamescope === "on" ? 1 : 0
    }
    function save() {
        return Launcher.saveGamingTools(installation, choiceValues[gameModeChoice.currentIndex],
                                        choiceValues[overlayChoice.currentIndex],
                                        gamescopeChoice.currentIndex === 1 ? "on" : "")
    }
    onToolsChanged: populate()
    Component.onCompleted: populate()
    Connections { target: Launcher; function onGamingToolsChanged() { root.revision++ } }

    Text {
        Layout.fillWidth: true
        text: "GAMING TOOLS"
        color: Theme.brightForeground
        font.family: Theme.fontFamily
        font.pixelSize: UiMetrics.label * root.uiScale
        font.weight: Font.Bold
    }

    GridLayout {
        Layout.fillWidth: true
        visible: root.scope === "omakade"
        columns: 2
        columnSpacing: 12
        rowSpacing: 8
        Text {
            text: "GameMode"
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.body * root.uiScale
        }
        ThemedComboBox {
            id: gameModeChoice
            objectName: "gamingToolsGameMode"
            Layout.fillWidth: true
            uiScale: root.uiScale
            enabled: root.tools.gamemodeInstalled === true
            model: ["Default (" + (Preferences.gameModeByDefault ? "on" : "off") + ")", "On", "Off"]
            Accessible.name: "GameMode for this game"
        }
        Text {
            text: "MangoHud overlay"
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.body * root.uiScale
        }
        ThemedComboBox {
            id: overlayChoice
            objectName: "gamingToolsOverlay"
            Layout.fillWidth: true
            uiScale: root.uiScale
            enabled: root.tools.mangohudInstalled === true
            model: ["Default (" + (Preferences.mangoHudOverlayByDefault ? "on" : "off") + ")", "On", "Off"]
            Accessible.name: "MangoHud overlay for this game"
        }
        Text {
            text: "Gamescope"
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.body * root.uiScale
        }
        ThemedComboBox {
            id: gamescopeChoice
            objectName: "gamingToolsGamescope"
            Layout.fillWidth: true
            uiScale: root.uiScale
            enabled: root.tools.gamescopeInstalled === true
            model: ["Off", "On"]
            Accessible.name: "Gamescope for this game"
        }
    }
    Text {
        objectName: "gamingToolsFlatpakNote"
        Layout.fillWidth: true
        visible: root.scope === "omakade" && root.flatpak && root.tools.emulator === true
        wrapMode: Text.Wrap
        text: "GameMode and the MangoHud overlay may not work for Flatpak emulators. Gamescope does."
        color: Theme.mutedText
        font.family: Theme.fontFamily
        font.pixelSize: UiMetrics.supporting * root.uiScale
    }
    Text {
        objectName: "gamingToolsInstallHint"
        Layout.fillWidth: true
        visible: (root.scope === "omakade" || root.scope === "steam") && text.length > 0
        wrapMode: Text.Wrap
        text: Preferences.gamingToolsHint
        textFormat: Text.PlainText
        color: Theme.mutedText
        font.family: Theme.fontFamily
        font.pixelSize: UiMetrics.supporting * root.uiScale
    }
    GlassButton {
        objectName: "saveGamingTools"
        visible: root.scope === "omakade"
        compact: true
        text: "SAVE TOOLS"
        onClicked: root.save()
    }

    Text {
        objectName: "gamingToolsSteamText"
        Layout.fillWidth: true
        visible: root.scope === "steam" && (root.tools.steamLaunchOptions || "").length > 0
        wrapMode: Text.Wrap
        text: "Steam starts this game, so Omakade cannot add these tools. Paste this line into the game's Launch Options in Steam:"
        color: Theme.mutedText
        font.family: Theme.fontFamily
        font.pixelSize: UiMetrics.supporting * root.uiScale
    }
    RowLayout {
        Layout.fillWidth: true
        visible: root.scope === "steam" && (root.tools.steamLaunchOptions || "").length > 0
        spacing: 8
        Text {
            objectName: "gamingToolsSteamLine"
            Layout.fillWidth: true
            text: root.tools.steamLaunchOptions || ""
            textFormat: Text.PlainText
            wrapMode: Text.WrapAnywhere
            color: Theme.foreground
            font.family: "monospace"
            font.pixelSize: UiMetrics.body * root.uiScale
        }
        GlassButton {
            objectName: "copySteamLaunchOptions"
            compact: true
            text: "COPY"
            Accessible.name: "Copy Steam launch options"
            onClicked: Launcher.copySteamLaunchOptions()
        }
    }

    Text {
        objectName: "gamingToolsLauncherText"
        Layout.fillWidth: true
        visible: root.scope === "launcher"
        wrapMode: Text.Wrap
        textFormat: Text.PlainText
        text: (root.tools.launcher || "Its launcher") + " starts this game. Turn on GameMode, MangoHud or Gamescope for it in " + (root.tools.launcher || "the launcher") + "'s own game settings."
        color: Theme.mutedText
        font.family: Theme.fontFamily
        font.pixelSize: UiMetrics.supporting * root.uiScale
    }
}
