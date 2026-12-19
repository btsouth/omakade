import QtQuick
import QtQuick.Controls
import QtQuick.Layouts

// One game's GameMode, MangoHud overlay, Pro Gamescope, custom launch overrides, and
// Proton runner choices in Launch Setup. For Steam games, choices generate an exact
// installation-specific Launch Options line to copy into Steam.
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
    readonly property var resPresets: [
        { label: "Native display", w: 0, h: 0 },
        { label: "720p (1280x720)", w: 1280, h: 720 },
        { label: "900p (1600x900)", w: 1600, h: 900 },
        { label: "1080p (1920x1080)", w: 1920, h: 1080 },
        { label: "1440p (2560x1440)", w: 2560, h: 1440 }
    ]
    readonly property var scalerValues: ["", "auto", "integer", "fit", "fill", "stretch"]
    readonly property var scalerLabels: ["Default", "Auto", "Integer", "Fit", "Fill", "Stretch"]
    readonly property var filterValues: ["", "linear", "nearest", "fsr", "nis", "pixel", "sgsr"]
    readonly property var filterLabels: ["Default", "Linear", "Nearest", "FSR", "NIS", "Pixel", "SGSR"]
    readonly property var fpsValues: [0, 30, 40, 45, 60, 90, 120, 144]
    readonly property var fpsLabels: ["Off", "30 FPS", "40 FPS", "45 FPS", "60 FPS", "90 FPS", "120 FPS", "144 FPS"]
    readonly property string scope: tools.scope || "none"
    readonly property bool editable: scope === "omakade" || scope === "steam"
    property bool populating: false
    visible: scope !== "none"
    spacing: 8

    function envEntriesFromText(text) {
        const result = []
        const lines = (text || "").split(/\r?\n/)
        for (let i = 0; i < lines.length; ++i) {
            const line = lines[i].trim()
            if (!line) continue
            const eq = line.indexOf("=")
            if (eq <= 0) continue
            const key = line.slice(0, eq).trim()
            const val = line.slice(eq + 1)
            if (key.length > 0) result.push({ key: key, value: val })
        }
        return result
    }

    function envTextFromList(list) {
        if (!list || !list.length) return ""
        const lines = []
        for (let i = 0; i < list.length; ++i) {
            lines.push((list[i].key || "") + "=" + (list[i].value || ""))
        }
        return lines.join("\n")
    }

    function addEnvChip(key, value) {
        const entries = envEntriesFromText(customEnvField.text)
        let found = false
        for (let i = 0; i < entries.length; ++i) {
            if (entries[i].key === key) {
                entries[i].value = value
                found = true
                break
            }
        }
        if (!found) entries.push({ key: key, value: value })
        customEnvField.text = envTextFromList(entries)
        save()
    }

    function populate() {
        populating = true
        gameModeChoice.currentIndex = Math.max(0, choiceValues.indexOf(tools.gamemode || ""))
        overlayChoice.currentIndex = Math.max(0, choiceValues.indexOf(tools.mangohud || ""))
        gamescopeChoice.currentIndex = tools.gamescope === "on" ? 1 : 0
        let resIdx = 0
        for (let i = 0; i < resPresets.length; ++i) {
            if (resPresets[i].w === (tools.gamescopeWidth || 0) && resPresets[i].h === (tools.gamescopeHeight || 0)) {
                resIdx = i
                break
            }
        }
        gamescopeResChoice.currentIndex = resIdx
        gamescopeScalerChoice.currentIndex = Math.max(0, scalerValues.indexOf(tools.gamescopeScaler || ""))
        gamescopeFilterChoice.currentIndex = Math.max(0, filterValues.indexOf(tools.gamescopeFilter || ""))
        gamescopeSharpnessSlider.value = (tools.gamescopeSharpness !== undefined && tools.gamescopeSharpness >= 0) ? tools.gamescopeSharpness : 2
        const fpsIdx = fpsValues.indexOf(tools.gamescopeFpsLimit || 0)
        gamescopeFpsChoice.currentIndex = fpsIdx >= 0 ? fpsIdx : 0
        gamescopeVrrCheck.checked = tools.gamescopeVrr === true
        gamescopeHdrCheck.checked = tools.gamescopeHdr === true
        const runners = tools.protonRunners || []
        const selectedRunner = tools.protonRunner || ""
        const rIdx = selectedRunner.length > 0 ? runners.indexOf(selectedRunner) : -1
        protonRunnerChoice.currentIndex = rIdx >= 0 ? rIdx + 1 : 0
        if (!customArgsField.activeFocus) {
            customArgsField.text = (tools.customArgs || []).join(" ")
        }
        if (!customEnvField.activeFocus) {
            customEnvField.text = envTextFromList(tools.customEnv || [])
        }
        populating = false
    }

    function save() {
        if (populating || !editable) return true
        const preset = resPresets[Math.max(0, gamescopeResChoice.currentIndex)]
        const filter = filterValues[Math.max(0, gamescopeFilterChoice.currentIndex)]
        const runners = tools.protonRunners || []
        const runnerName = protonRunnerChoice.currentIndex > 0 && protonRunnerChoice.currentIndex <= runners.length
                           ? runners[protonRunnerChoice.currentIndex - 1]
                           : ""
        return Launcher.saveGamingToolsAdvanced(installation, {
            gamemode: choiceValues[gameModeChoice.currentIndex],
            mangohud: choiceValues[overlayChoice.currentIndex],
            gamescope: gamescopeChoice.currentIndex === 1 ? "on" : "",
            gamescopeWidth: preset.w,
            gamescopeHeight: preset.h,
            gamescopeScaler: scalerValues[Math.max(0, gamescopeScalerChoice.currentIndex)],
            gamescopeFilter: filter,
            gamescopeSharpness: (filter === "fsr" || filter === "nis") ? Math.round(gamescopeSharpnessSlider.value) : -1,
            gamescopeFpsLimit: fpsValues[Math.max(0, gamescopeFpsChoice.currentIndex)],
            gamescopeVrr: gamescopeVrrCheck.checked,
            gamescopeHdr: gamescopeHdrCheck.checked,
            customArgs: customArgsField.text,
            customEnv: envEntriesFromText(customEnvField.text),
            protonRunner: runnerName
        })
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
        visible: root.editable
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
            onActivated: root.save()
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
            onActivated: root.save()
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
            onActivated: root.save()
            Layout.fillWidth: true
            uiScale: root.uiScale
            enabled: root.tools.gamescopeInstalled === true
            model: ["Off", "On"]
            Accessible.name: "Gamescope for this game"
        }
    }

    // Pro Gamescope controls (shown when Gamescope is On for this game).
    GridLayout {
        Layout.fillWidth: true
        visible: root.editable && gamescopeChoice.currentIndex === 1
        columns: 2
        columnSpacing: 12
        rowSpacing: 8
        Text {
            text: "Render size"
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting * root.uiScale
        }
        ThemedComboBox {
            id: gamescopeResChoice
            objectName: "gamingToolsGamescopeResolution"
            Layout.fillWidth: true
            uiScale: root.uiScale
            model: root.resPresets.map(function(p) { return p.label })
            onActivated: root.save()
            Accessible.name: "Gamescope render resolution"
        }
        Text {
            text: "Scaler"
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting * root.uiScale
        }
        ThemedComboBox {
            id: gamescopeScalerChoice
            objectName: "gamingToolsGamescopeScaler"
            Layout.fillWidth: true
            uiScale: root.uiScale
            model: root.scalerLabels
            onActivated: root.save()
            Accessible.name: "Gamescope scaler"
        }
        Text {
            text: "Upscale filter"
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting * root.uiScale
        }
        ThemedComboBox {
            id: gamescopeFilterChoice
            objectName: "gamingToolsGamescopeFilter"
            Layout.fillWidth: true
            uiScale: root.uiScale
            model: root.filterLabels
            onActivated: root.save()
            Accessible.name: "Gamescope upscale filter"
        }
        Text {
            visible: root.filterValues[gamescopeFilterChoice.currentIndex] === "fsr" || root.filterValues[gamescopeFilterChoice.currentIndex] === "nis"
            text: "Sharpness (" + Math.round(gamescopeSharpnessSlider.value) + ")"
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting * root.uiScale
        }
        Slider {
            id: gamescopeSharpnessSlider
            objectName: "gamingToolsGamescopeSharpness"
            visible: root.filterValues[gamescopeFilterChoice.currentIndex] === "fsr" || root.filterValues[gamescopeFilterChoice.currentIndex] === "nis"
            Layout.fillWidth: true
            from: 0
            to: 20
            stepSize: 1
            onMoved: root.save()
        }
        Text {
            text: "FPS limit"
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting * root.uiScale
        }
        ThemedComboBox {
            id: gamescopeFpsChoice
            objectName: "gamingToolsGamescopeFpsLimit"
            Layout.fillWidth: true
            uiScale: root.uiScale
            model: root.fpsLabels
            onActivated: root.save()
            Accessible.name: "Gamescope framerate limit"
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: root.editable && gamescopeChoice.currentIndex === 1
        spacing: 12
        ThemedCheckBox {
            id: gamescopeVrrCheck
            objectName: "gamingToolsGamescopeVrr"
            uiScale: root.uiScale
            text: "Adaptive Sync (VRR)"
            onToggled: root.save()
        }
        ThemedCheckBox {
            id: gamescopeHdrCheck
            objectName: "gamingToolsGamescopeHdr"
            visible: root.tools.hdrCapable === true
            uiScale: root.uiScale
            text: "HDR (--hdr-enabled)"
            onToggled: root.save()
        }
    }

    // Proton runner picker for GOG and Battle.net umu-run launches.
    GridLayout {
        Layout.fillWidth: true
        visible: root.scope === "omakade" && root.tools.supportsProtonPicker === true
        columns: 2
        columnSpacing: 12
        rowSpacing: 8
        Text {
            text: "Proton runner"
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.body * root.uiScale
        }
        ThemedComboBox {
            id: protonRunnerChoice
            objectName: "gamingToolsProtonRunner"
            Layout.fillWidth: true
            uiScale: root.uiScale
            model: ["Automatic"].concat(root.tools.protonRunners || [])
            onActivated: root.save()
            Accessible.name: "Proton runner for this game"
        }
    }

    // Per-game Launch Overrides (custom args + env vars + quick chips).
    ColumnLayout {
        Layout.fillWidth: true
        visible: root.editable
        spacing: 6

        Text {
            Layout.fillWidth: true
            text: "LAUNCH OVERRIDES"
            color: Theme.brightForeground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.label * root.uiScale
            font.weight: Font.DemiBold
        }

        ThemedTextField {
            id: customArgsField
            objectName: "gamingToolsCustomArgs"
            Layout.fillWidth: true
            placeholderText: "Extra launch arguments (e.g. -skipintro --fullscreen)"
            onEditingFinished: root.save()
        }

        ThemedTextArea {
            id: customEnvField
            objectName: "gamingToolsCustomEnv"
            Layout.fillWidth: true
            implicitHeight: Math.round(64 * root.uiScale)
            placeholderText: "Environment variables, one KEY=VALUE per line"
            font.family: "monospace"
            font.pixelSize: UiMetrics.supporting * root.uiScale
            wrapMode: TextEdit.Wrap
            onActiveFocusChanged: if (!activeFocus) root.save()
        }

        Flow {
            Layout.fillWidth: true
            spacing: 6
            GlassButton {
                compact: true
                text: "+ DRI_PRIME=1"
                onClicked: root.addEnvChip("DRI_PRIME", "1")
            }
            GlassButton {
                compact: true
                text: "+ PROTON_ENABLE_WAYLAND=1"
                onClicked: root.addEnvChip("PROTON_ENABLE_WAYLAND", "1")
            }
            GlassButton {
                compact: true
                text: "+ OBS_VKCAPTURE=1"
                onClicked: root.addEnvChip("OBS_VKCAPTURE", "1")
            }
        }

        Text {
            objectName: "gamingToolsDangerousEnvNote"
            Layout.fillWidth: true
            visible: (root.tools.dangerousEnvKeys || []).length > 0
            wrapMode: Text.Wrap
            textFormat: Text.PlainText
            text: "Caution: " + (root.tools.dangerousEnvKeys || []).join(", ") + " can change which libraries or programs execute. Backups flag these on restore."
            color: Theme.accent
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting * root.uiScale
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
            onClicked: Launcher.copySteamLaunchOptions(root.installation)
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
