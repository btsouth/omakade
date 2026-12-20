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
    signal textEntryRequested(var target, string title, bool password, string placeholder)
    readonly property var tools: { const update = revision; return Launcher.gamingTools(installation) }
    readonly property var choiceValues: ["", "on", "off"]
    readonly property var baseResPresets: [
        { label: "Native display", w: 0, h: 0 },
        { label: "720p (1280x720)", w: 1280, h: 720 },
        { label: "900p (1600x900)", w: 1600, h: 900 },
        { label: "1080p (1920x1080)", w: 1920, h: 1080 },
        { label: "1440p (2560x1440)", w: 2560, h: 1440 }
    ]
    property var resPresets: baseResPresets
    readonly property var scalerValues: ["", "auto", "integer", "fit", "fill", "stretch"]
    readonly property var scalerLabels: ["Default", "Auto", "Integer", "Fit", "Fill", "Stretch"]
    readonly property var filterValues: ["", "linear", "nearest", "fsr", "nis", "pixel", "sgsr"]
    readonly property var filterLabels: ["Default", "Linear", "Nearest", "FSR", "NIS", "Pixel", "SGSR"]
    readonly property var baseFpsValues: [0, 30, 40, 45, 60, 90, 120, 144]
    property var fpsValues: baseFpsValues
    property var fpsLabels: ["Off", "30 FPS", "40 FPS", "45 FPS", "60 FPS", "90 FPS", "120 FPS", "144 FPS"]
    property var protonRunnerValues: [""]
    property var protonRunnerLabels: ["Automatic"]
    property var savedCustomArgs: []
    property bool customArgsDirty: false
    property var savedCustomEnv: []
    property bool customEnvDirty: false
    readonly property string scope: tools.scope || "none"
    readonly property bool editable: scope === "omakade" || scope === "steam"
    property bool populating: false
    visible: scope !== "none"
    spacing: 8

    function formatArgs(list) {
        if (!list || !list.length) return ""
        const parts = []
        for (let i = 0; i < list.length; ++i) {
            const arg = String(list[i] || "")
            if (arg.length === 0 || /[\s"\\]/.test(arg)) {
                parts.push("\"" + arg.replace(/\\/g, "\\\\").replace(/"/g, "\\\"") + "\"")
            } else {
                parts.push(arg)
            }
        }
        return parts.join(" ")
    }

    function envEntriesFromText(text) {
        const result = []
        const lines = (text || "").split(/\r?\n/)
        for (let i = 0; i < lines.length; ++i) {
            const raw = lines[i]
            if (raw.trim().length === 0) continue
            const eq = raw.indexOf("=")
            if (eq <= 0) continue
            const key = raw.slice(0, eq).trim()
            // Preserve the value verbatim, including any trailing spaces.
            const val = raw.slice(eq + 1)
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
        const entries = customEnvDirty ? envEntriesFromText(customEnvField.text)
                                       : (savedCustomEnv || []).map(function(e) { return { key: e.key, value: e.value } })
        let found = false
        for (let i = 0; i < entries.length; ++i) {
            if (entries[i].key === key) {
                entries[i].value = value
                found = true
                break
            }
        }
        if (!found) entries.push({ key: key, value: value })
        savedCustomEnv = entries
        customEnvDirty = false
        customEnvField.text = envTextFromList(entries)
        save()
    }

    function populate() {
        populating = true
        gameModeChoice.currentIndex = Math.max(0, choiceValues.indexOf(tools.gamemode || ""))
        overlayChoice.currentIndex = Math.max(0, choiceValues.indexOf(tools.mangohud || ""))
        gamescopeChoice.currentIndex = tools.gamescope === "on" ? 1 : 0

        // Preserve any valid saved resolution missing from the preset list.
        const savedW = tools.gamescopeWidth || 0
        const savedH = tools.gamescopeHeight || 0
        const presets = baseResPresets.slice()
        let resIdx = -1
        for (let i = 0; i < presets.length; ++i) {
            if (presets[i].w === savedW && presets[i].h === savedH) { resIdx = i; break }
        }
        if (resIdx < 0 && savedW > 0 && savedH > 0) {
            presets.push({ label: savedW + "x" + savedH + " (saved)", w: savedW, h: savedH })
            resIdx = presets.length - 1
        }
        resPresets = presets
        gamescopeResChoice.currentIndex = Math.max(0, resIdx)

        gamescopeScalerChoice.currentIndex = Math.max(0, scalerValues.indexOf(tools.gamescopeScaler || ""))
        gamescopeFilterChoice.currentIndex = Math.max(0, filterValues.indexOf(tools.gamescopeFilter || ""))
        gamescopeSharpnessSlider.value = (tools.gamescopeSharpness !== undefined && tools.gamescopeSharpness >= 0) ? tools.gamescopeSharpness : 2

        // Preserve any valid saved FPS limit missing from the preset list.
        const savedFps = tools.gamescopeFpsLimit || 0
        const fpsVals = baseFpsValues.slice()
        let fpsIdx = fpsVals.indexOf(savedFps)
        if (fpsIdx < 0 && savedFps > 0) {
            fpsVals.push(savedFps)
            fpsIdx = fpsVals.length - 1
        }
        fpsValues = fpsVals
        fpsLabels = fpsVals.map(function(v) { return v === 0 ? "Off" : (v + " FPS") })
        gamescopeFpsChoice.currentIndex = Math.max(0, fpsIdx)

        gamescopeVrrCheck.checked = tools.gamescopeVrr === true
        gamescopeHdrCheck.checked = tools.gamescopeHdr === true

        // Preserve any saved Proton runner that is currently missing from discovered folders.
        const runners = tools.protonRunners || []
        const selectedRunner = tools.protonRunner || ""
        const rVals = [""].concat(runners)
        const rLabs = ["Automatic"].concat(runners)
        let rIdx = selectedRunner.length > 0 ? rVals.indexOf(selectedRunner) : 0
        if (rIdx < 0 && selectedRunner.length > 0) {
            rVals.push(selectedRunner)
            rLabs.push(selectedRunner + " (not installed)")
            rIdx = rVals.length - 1
        }
        protonRunnerValues = rVals
        protonRunnerLabels = rLabs
        protonRunnerChoice.currentIndex = Math.max(0, rIdx)

        savedCustomArgs = (tools.customArgs || []).slice()
        savedCustomEnv = (tools.customEnv || []).map(function(e) { return { key: e.key, value: e.value } })
        if (!customArgsField.activeFocus) {
            customArgsField.text = formatArgs(savedCustomArgs)
            customArgsDirty = false
        }
        if (!customEnvField.activeFocus) {
            customEnvField.text = envTextFromList(savedCustomEnv)
            customEnvDirty = false
        }
        populating = false
    }

    function save() {
        if (populating || !editable) return true
        const preset = resPresets[Math.max(0, gamescopeResChoice.currentIndex)] || baseResPresets[0]
        const filter = filterValues[Math.max(0, gamescopeFilterChoice.currentIndex)]
        const runnerName = protonRunnerValues[Math.max(0, protonRunnerChoice.currentIndex)] || ""
        const argsPayload = customArgsDirty ? customArgsField.text : savedCustomArgs
        const envPayload = customEnvDirty ? envEntriesFromText(customEnvField.text) : savedCustomEnv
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
            customArgs: argsPayload,
            customEnv: envPayload,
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
            onClicked: root.save()
        }
        ThemedCheckBox {
            id: gamescopeHdrCheck
            objectName: "gamingToolsGamescopeHdr"
            visible: root.tools.hdrCapable === true
            uiScale: root.uiScale
            text: "HDR (--hdr-enabled)"
            onClicked: root.save()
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
            model: root.protonRunnerLabels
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
            Accessible.name: "Extra launch arguments"
            property bool controllerNavigation: TextEntry.keyboardNeeded
            function acceptInput(event) {
                if (TextEntry.keyboardNeeded) {
                    root.textEntryRequested(customArgsField, "LAUNCH ARGUMENTS", false, placeholderText)
                    event.accepted = true
                }
            }
            function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
            Keys.onReturnPressed: event => acceptInput(event)
            Keys.onEnterPressed: event => acceptInput(event)
            onTextEdited: root.customArgsDirty = true
            onTextChanged: if (!root.populating) root.customArgsDirty = true
            onEditingFinished: root.save()
        }

        ThemedTextArea {
            id: customEnvField
            objectName: "gamingToolsCustomEnv"
            Layout.fillWidth: true
            implicitHeight: Math.round(64 * root.uiScale)
            placeholderText: "Environment variables, one KEY=VALUE per line"
            Accessible.name: "Environment variables"
            property bool controllerNavigation: TextEntry.keyboardNeeded
            function acceptInput(event) {
                if (TextEntry.keyboardNeeded) {
                    root.textEntryRequested(customEnvField, "ENVIRONMENT VARIABLES", false, placeholderText)
                    event.accepted = true
                }
            }
            function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
            Keys.onReturnPressed: event => acceptInput(event)
            Keys.onEnterPressed: event => acceptInput(event)
            font.family: "monospace"
            font.pixelSize: UiMetrics.supporting * root.uiScale
            wrapMode: TextEdit.Wrap
            onTextChanged: if (!root.populating) root.customEnvDirty = true
            onActiveFocusChanged: if (!activeFocus && root.customEnvDirty) root.save()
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
