import QtQuick
import QtQuick.Layouts

// GameMode and the MangoHud overlay for every game Omakade starts itself. A game can turn
// either one on or off, and Gamescope on, in its Launch Setup.
ColumnLayout {
    id: root
    objectName: "gamingToolsSettings"
    property real uiScale: 1
    spacing: 8

    component ToolRow: RowLayout {
        id: row
        property string title
        property string description
        property bool installed
        property bool on
        property string buttonName
        signal toggled()
        Layout.fillWidth: true
        spacing: 8
        ColumnLayout {
            Layout.fillWidth: true
            spacing: 4
            Text {
                Layout.fillWidth: true
                wrapMode: Text.Wrap
                text: row.title
                textFormat: Text.PlainText
                color: row.on && row.installed ? Theme.accent : Theme.mutedText
                font.family: Theme.fontFamily
                font.pixelSize: UiMetrics.label * root.uiScale
                font.weight: Font.Bold
            }
            Text {
                Layout.fillWidth: true
                text: row.description
                textFormat: Text.PlainText
                color: Theme.mutedText
                font.family: Theme.fontFamily
                font.pixelSize: UiMetrics.supporting * root.uiScale
                wrapMode: Text.Wrap
            }
        }
        GlassButton {
            objectName: row.buttonName
            compact: true
            enabled: row.installed
            text: !row.installed ? "NOT INSTALLED" : row.on ? "ON" : "OFF"
            Accessible.name: row.title
            selectable: true
            selected: row.on && row.installed
            onClicked: row.toggled()
        }
    }

    ToolRow {
        title: "RUN GAMES WITH GAMEMODE"
        description: "Feral GameMode tunes the CPU and system while a game Omakade starts is running."
        installed: Preferences.gameModeInstalled
        on: Preferences.gameModeByDefault
        buttonName: "gameModeDefaultToggle"
        onToggled: Preferences.gameModeByDefault = !Preferences.gameModeByDefault
    }
    ToolRow {
        title: "SHOW MANGOHUD"
        description: "Shows MangoHud's frame rate overlay in games Omakade starts."
        installed: Preferences.mangoHudInstalled
        on: Preferences.mangoHudOverlayByDefault
        buttonName: "mangoHudDefaultToggle"
        onToggled: Preferences.mangoHudOverlayByDefault = !Preferences.mangoHudOverlayByDefault
    }
    Text {
        Layout.fillWidth: true
        text: "Each game can turn these on or off, and run in Gamescope, in its Launch Setup. Steam, Heroic and other launchers start their own games, so set these in the launcher."
        color: Theme.mutedText
        font.family: Theme.fontFamily
        font.pixelSize: UiMetrics.supporting * root.uiScale
        wrapMode: Text.Wrap
    }
    Text {
        objectName: "gamingToolsSettingsHint"
        Layout.fillWidth: true
        visible: text.length > 0
        text: Preferences.gamingToolsHint
        textFormat: Text.PlainText
        color: Theme.brightForeground
        font.family: Theme.fontFamily
        font.pixelSize: UiMetrics.label * root.uiScale
        wrapMode: Text.Wrap
    }
}
