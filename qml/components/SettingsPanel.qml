import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "Counts.js" as Counts

    Rectangle {
        id: settingsOverlay
        objectName: "settingsOverlay"
        component WrappingButton: GlassButton {
            id: connectionButton
            Layout.fillWidth: true
            compact: true
            // The category list keeps a left label column. Connection rows center like other buttons.
            labelAlignment: Qt.AlignLeft
            implicitWidth: 100
            implicitHeight: Math.max(34 * displayScale, connectionText.implicitHeight + topPadding + bottomPadding)
            Layout.minimumHeight: implicitHeight
            Layout.preferredHeight: implicitHeight
            contentItem: Text {
                id: connectionText
                text: connectionButton.text
                wrapMode: Text.Wrap
                horizontalAlignment: connectionButton.labelAlignment === Qt.AlignHCenter ? Text.AlignHCenter : Text.AlignLeft
                color: connectionButton.selected ? Theme.brightForeground : Theme.foreground
                font.family: Theme.fontFamily
                font.pixelSize: UiMetrics.supporting * connectionButton.displayScale
                font.weight: connectionButton.selected ? Font.DemiBold : Font.Normal
                verticalAlignment: Text.AlignVCenter
            }
        }
        component ConnectionButton: WrappingButton {
            readonly property bool connectionStatusButton: true
            labelAlignment: Qt.AlignHCenter
        }
        // Left from a page control with nothing beside it goes back to the page's entry in
        // the section list, wherever the page is scrolled.
        function navigateFallback(current, key) {
            if (key !== Qt.Key_Left || !sectionNavigation.visible || !host.isWithin(current, settingsScroll))
                return false
            return settingsOverlay.focusCurrentSection()
        }
        // Up and Down on a page go to the next row, whichever side its control sits on. The
        // window's search prefers a control in line, so Up from a button at the left passed
        // every row whose button sits at the right and landed on a full-width dropdown.
        function navigate(current, key) {
            if ((key !== Qt.Key_Up && key !== Qt.Key_Down) || !host.isWithin(current, settingsScroll))
                return false
            const content = settingsScroll.contentItem
            const from = current.mapToItem(content, 0, 0)
            const fromTop = from.y, fromBottom = from.y + current.height
            const fromLeft = from.x, fromRight = from.x + current.width
            const found = []
            let candidate = current.nextItemInFocusChain(true)
            for (let attempts = 0; candidate && candidate !== current && attempts < 300; ++attempts) {
                if (host.isWithin(candidate, settingsScroll) && candidate.visible && candidate.enabled
                        && candidate.activeFocusOnTab && candidate.width > 0 && candidate.height > 0
                        && !host.isWithin(current, candidate) && !host.isWithin(candidate, current)
                        && (candidate["controllerNavigation"] !== false
                            || candidate["spatialFocusDestination"] === true
                            || candidate["controllerVerticalNavigation"] === true)) {
                    const at = candidate.mapToItem(content, 0, 0)
                    const top = at.y, bottom = at.y + candidate.height
                    const gap = key === Qt.Key_Up ? fromTop - bottom : top - fromBottom
                    if (gap >= -1)
                        found.push({ item: candidate, top: top, bottom: bottom, gap: gap,
                                     left: at.x, right: at.x + candidate.width })
                }
                candidate = candidate.nextItemInFocusChain(true)
            }
            if (found.length === 0) return false
            let nearest = found[0]
            for (const entry of found) if (entry.gap < nearest.gap) nearest = entry
            // In that row, the control most in line with this one.
            let chosen = null
            let chosenScore = Number.MAX_VALUE
            for (const entry of found) {
                if (Math.min(entry.bottom, nearest.bottom) - Math.max(entry.top, nearest.top) <= 0) continue
                const crossGap = Math.max(0, Math.max(fromLeft, entry.left) - Math.min(fromRight, entry.right))
                const cross = Math.abs(entry.left + entry.right - fromLeft - fromRight) / 2
                const score = crossGap * 100000 + cross
                if (score < chosenScore) { chosen = entry.item; chosenScore = score }
            }
            chosen.forceActiveFocus(Qt.TabFocusReason)
            settingsOverlay.reveal(chosen)
            return true
        }
        function reveal(item) {
            if (host.isWithin(item, settingsScroll)) host.revealInScrollView(settingsScroll, item)
            else if (host.isWithin(item, categoryList)) host.revealInScrollView(categoryList, item)
        }
        // Configuration and a successful provider request are different states.
        readonly property var connectionProblems: ["invalid-key", "private", "rate-limited",
                                                   "unsupported", "error"]
        function connectionLabel(name, ready, state) {
            if (!ready) return name + " · NOT CONNECTED"
            if (state && settingsOverlay.connectionProblems.indexOf(state) >= 0)
                return name + " · CHECK SETTINGS"
            return name + " · CONFIGURED"
        }
        // Main.qml owns the GOG folder actions, but the field lives here.
        function focusGogFolderField() {
            settingsOverlay.section = 0
            settingsOverlay.sourceDetail = ""
            gogLibraryPathField.forceActiveFocus()
            settingsOverlay.reveal(gogLibraryPathField)
        }
        // Set Up Sources on a first run, with no source in use yet, opens Available on its
        // first source instead of an empty In Use list. Once a source is in use it opens In Use.
        function startSourceSetup() {
            for (let index = 0; index < sourceRows.count; ++index) {
                const row = sourceRows.itemAt(index)
                if (row && row.inUse) {
                    availableSources = false
                    return
                }
            }
            availableSources = true
            Qt.callLater(focusFirstSource)
        }
        function focusFirstSource() {
            for (let index = 0; index < sourceRows.count; ++index) {
                const row = sourceRows.itemAt(index)
                if (row && row.visible && row.enabled) {
                    row.sourceToggle.forceActiveFocus(Qt.TabFocusReason)
                    reveal(row.sourceToggle)
                    return
                }
            }
        }
        function focusCollections() {
            chooseSection(1)
            Qt.callLater(function() { host.revealInScrollView(settingsScroll, collectionsHeading) })
        }
        // Games that would be left running on a display Game Mode is about to give back.
        readonly property int gameModeLiveGames: GameMode.hasSession && typeof GameStop !== "undefined" && GameStop
            ? GameStop.runningGames.length : 0
        function refreshGameMode() {
            GameMode.refresh()
            GameModeShortcut.refresh()
            ClipShortcut.refresh()
            GameModeGuideButton.refresh()
            if (GameMode.hasSession && typeof GameStop !== "undefined" && GameStop)
                GameStop.refreshLiveGames()
        }
        required property var host
        property int libraryCount: 0
        property int section: 0
        property int connection: -1
        property bool availableSources: false
        property string sourceSearch: ""
        property string sourceDetail: ""
        property bool categoriesOpen: false
        readonly property var sections: [
            {label: "Sources", section: 0}, {label: "Library & launching", section: 1},
            {label: "Appearance", section: 5}, {label: "Controls", section: 3},
            {label: "Highlights", section: 8},
            {label: "Connections", section: 2}, {label: "Streaming", section: 6},
            {label: "Backup & storage", section: 4}, {label: "About & help", section: 7}
        ]
        function sectionLabel() {
            for (const item of sections) if (item.section === section) return item.label
            return "Settings"
        }
        function chooseSection(value) {
            categoriesOpen = false
            section = value
            // onSectionChanged starts a new section; choosing the open one starts it again.
            startSection()
        }
        // A new section starts on its first control. Queuing the same function twice runs it
        // once, and it names its target rather than stepping on from the focused control.
        function startSection() { Qt.callLater(focusSectionStart) }
        function focusSectionStart() { focusPage(firstPageControl()) }
        function firstPageControl() {
            let candidate = settingsScroll.nextItemInFocusChain(true)
            for (let attempts = 0; candidate && attempts < 300; ++attempts) {
                if (host.isWithin(candidate, settingsScroll) && candidate.visible
                        && candidate.enabled && candidate.activeFocusOnTab)
                    return candidate
                candidate = candidate.nextItemInFocusChain(true)
            }
            return null
        }
        function pageChanged() { Qt.callLater(function() { settingsOverlay.focusPage(null) }) }
        function focusPage(preferred) {
            settingsScroll.contentItem.contentY = 0
            host.focusWithin(settingsScroll, true, preferred)
            // A page with nothing to focus (or whose controls are all hidden) leaves focus
            // on its entry in the section list instead of a control from the last page.
            const current = host.activeFocusItem
            if (!current || !current.visible || !host.isWithin(current, settingsOverlay))
                settingsOverlay.focusCurrentSection()
        }
        function focusCurrentSection() {
            for (let index = 0; index < sectionButtons.count; ++index) {
                const button = sectionButtons.itemAt(index)
                if (button && button.visible && button.modelData.section === settingsOverlay.section) {
                    button.forceActiveFocus(Qt.TabFocusReason)
                    return true
                }
            }
            if (compactSections.visible) { compactSections.forceActiveFocus(Qt.TabFocusReason); return true }
            return false
        }
        function back() {
            if (categoriesOpen) { categoriesOpen = false; compactSections.forceActiveFocus(); return }
            if (section === 0 && sourceDetail) { sourceDetail = ""; pageChanged(); return }
            if (section === 2 && connection >= 0) { connection = -1; pageChanged(); return }
            host.diagnosticsOpen = false
        }
        onSectionChanged: startSection()
        property var previousFocus: null
        anchors.fill: parent
        visible: host.diagnosticsOpen
        z: 20
        Keys.onPressed: function(event) { host.handleArrowKey(settingsOverlay, event) }
        color: Qt.alpha(Theme.darkerBackground, 0.72)
        function handleOpened() {
            if (SessionRecorderStatus) SessionRecorderStatus.refreshRecorderStatus()
            settingsOverlay.refreshGameMode()
            previousFocus = host.activeFocusItem
            // Opening on a section chosen just before, as Connect does, already started that
            // section on its first control. Stepping on from there would skip it.
            Qt.callLater(function() {
                if (!host.isWithin(host.activeFocusItem, settingsOverlay))
                    host.focusWithin(settingsOverlay, true)
            })
        }
        onVisibleChanged: {
            if (visible) {
                handleOpened()
            } else if (previousFocus) {
                host.restoreFocus(previousFocus)
                previousFocus = null
            }
        }
        // Opening Settings for the first time creates it already visible, with no change to report.
        Component.onCompleted: if (visible) handleOpened()

        MouseArea {
            anchors.fill: parent
            onClicked: host.diagnosticsOpen = false
        }

        Rectangle {
            id: settingsPanel
            objectName: "settingsPanel"
            anchors.centerIn: parent
            readonly property bool narrow: parent.width < 600
            readonly property real layoutScale: host.couchMode
                                                    ? Math.max(1, Math.min(2,
                                                                          host.height / 1080))
                                                    : 1
            readonly property real uiScale: host.couchMode ? 1.25 * layoutScale : 1
            // Larger text sizes widen the panel, within the window, so the pages keep their room.
            width: Math.min(host.couchMode ? 1280 * layoutScale : 1120 * Math.max(1, UiMetrics.textScale),
                            parent.width - (narrow ? 24 : host.couchMode ? 96 : 48))
            height: Math.min(host.couchMode ? 900 * layoutScale : 760,
                             parent.height - (narrow ? 24 : host.couchMode ? 72 : 48))
            radius: Math.max(host.couchMode ? 14 * layoutScale : 8, Theme.cornerRadius)
            color: Qt.alpha(Theme.background, 0.98)
            border.color: Qt.alpha(Theme.foreground, 0.2)

            MouseArea { anchors.fill: parent }

            RowLayout {
                id: settingsHeader
                anchors.top: parent.top; anchors.left: parent.left; anchors.right: parent.right
                anchors.margins: 24
                Text { Layout.fillWidth: true; text: "SETTINGS"; color: Theme.brightForeground; font.family: Theme.fontFamily; font.pixelSize: UiMetrics.scaled(20) * settingsPanel.uiScale }
                GlassButton { id: closeSettings; objectName: "closeSettings"; compact: true; text: "CLOSE"; onClicked: host.diagnosticsOpen = false }
            }
            ColumnLayout {
                id: sectionNavigation
                objectName: "settingsSectionNavigation"
                // The page keeps at least the room it has beside the list at 100% text. Narrower
                // panels use the compact CHANGE CATEGORY button.
                visible: settingsPanel.width >= 850 + 190 * settingsPanel.layoutScale * (Math.max(1, UiMetrics.textScale) - 1)
                anchors.left: parent.left; anchors.top: settingsHeader.bottom; anchors.margins: 24
                // Grows with the text size, so labels such as LIBRARY & LAUNCHING stay on one line.
                width: 190 * settingsPanel.layoutScale * Math.max(1, UiMetrics.textScale)
                spacing: 8
                Repeater {
                    id: sectionButtons
                    model: settingsOverlay.sections
                    WrappingButton {
                        required property int index
                        required property var modelData
                        objectName: "settingsSection" + modelData.section
                        Layout.fillWidth: true; compact: true
                        text: modelData.label.toUpperCase(); selectable: true; selected: settingsOverlay.section === modelData.section
                        onClicked: settingsOverlay.chooseSection(modelData.section)
                        property Item controllerRightTarget: null

                        function navigateRightInput(event) { host.focusWithin(settingsScroll, true); event.accepted = true }
                        function controllerRight() { const action = { accepted: false }; navigateRightInput(action); return action.accepted }
                        Keys.onRightPressed: event => navigateRightInput(event)
                        property Item controllerUpTarget: index === 0 ? closeSettings : null
                    }
                }
            }
            GlassButton {
                id: compactSections
                objectName: "settingsCategoryButton"
                visible: !sectionNavigation.visible
                anchors.left: parent.left; anchors.right: parent.right; anchors.top: settingsHeader.bottom
                anchors.margins: 20
                text: settingsOverlay.categoriesOpen ? "BACK TO SETTINGS" : settingsOverlay.sectionLabel().toUpperCase() + " · CHANGE CATEGORY"
                compact: true
                onClicked: {
                    settingsOverlay.categoriesOpen = !settingsOverlay.categoriesOpen
                    if (settingsOverlay.categoriesOpen) Qt.callLater(function() { host.focusWithin(categoryList, true) })
                    else settingsOverlay.pageChanged()
                }
            }
            ScrollView {
                id: categoryList
                visible: !sectionNavigation.visible && settingsOverlay.categoriesOpen
                anchors.left: parent.left; anchors.right: parent.right
                anchors.top: compactSections.bottom; anchors.bottom: parent.bottom
                anchors.margins: 20
                contentWidth: availableWidth
                ColumnLayout {
                    width: categoryList.availableWidth
                    spacing: 8
                    Repeater {
                        model: settingsOverlay.sections
                        WrappingButton {
                            required property var modelData
                            objectName: "compactSettingsSection" + modelData.section
                            text: modelData.label.toUpperCase()
                            selectable: true
                            selected: settingsOverlay.section === modelData.section
                            onClicked: settingsOverlay.chooseSection(modelData.section)
                        }
                    }
                }
            }

            ScrollView {
                id: settingsScroll
                visible: sectionNavigation.visible || !settingsOverlay.categoriesOpen
                objectName: "settingsScroll"
                readonly property real navigationContentY: contentItem ? contentItem.contentY : 0
                anchors.left: sectionNavigation.visible ? sectionNavigation.right : parent.left
                anchors.right: parent.right
                anchors.top: sectionNavigation.visible ? settingsHeader.bottom : compactSections.bottom
                anchors.bottom: parent.bottom
                anchors.margins: settingsPanel.narrow ? 16 : host.couchMode ? 42 * settingsPanel.layoutScale : 28
                anchors.topMargin: settingsPanel.narrow ? 20 : 24
                anchors.bottomMargin: host.couchMode ? 70 * settingsPanel.layoutScale : 28
                rightPadding: settingsPanel.narrow ? 8 : 18
                contentWidth: availableWidth

            ColumnLayout {
                objectName: "settingsContent"
                width: settingsScroll.availableWidth
                spacing: 14

                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 14
                    visible: settingsOverlay.section === 0
                RowLayout {
                    objectName: "settingsSourceTabs"
                    Layout.fillWidth: true
                    GlassButton { id: sourceBack; visible: settingsOverlay.sourceDetail !== ""; text: "BACK TO SOURCES"; compact: true; onClicked: { settingsOverlay.sourceDetail = ""; settingsOverlay.pageChanged() } }
                    GlassButton { visible: settingsOverlay.sourceDetail === ""; text: "IN USE"; selectable: true; selected: !settingsOverlay.availableSources; compact: true; onClicked: settingsOverlay.availableSources = false }
                    GlassButton { visible: settingsOverlay.sourceDetail === ""; text: "AVAILABLE"; selectable: true; selected: settingsOverlay.availableSources; compact: true; onClicked: settingsOverlay.availableSources = true }
                }
                GlassButton {
                    objectName: "rescanEnabledSourcesButton"
                    Layout.fillWidth: true; compact: true
                    visible: settingsOverlay.sourceDetail === "" && !DemoMode
                    Layout.minimumHeight: 0
                    Layout.preferredHeight: visible ? implicitHeight : 0
                    text: "RESCAN ENABLED SOURCES"
                    onClicked: host.rescanLibraries()
                }
                TextField {
                    id: sourceSearchField
                    objectName: "settingsSourceSearchField"
                    Layout.fillWidth: true; visible: settingsOverlay.sourceDetail === ""
                    placeholderText: "Search all sources"; Accessible.name: "Search sources"
                    color: Theme.foreground; font.family: Theme.fontFamily
                    onTextChanged: settingsOverlay.sourceSearch = text
                    placeholderTextColor: Theme.mutedText
                    background: Rectangle {
                        radius: Math.max(5, Theme.cornerRadius)
                        color: Qt.rgba(Theme.foreground.r, Theme.foreground.g, Theme.foreground.b, 0.045)
                        border.width: 1
                        border.color: Qt.rgba(Theme.foreground.r, Theme.foreground.g, Theme.foreground.b, 0.12)

                        FocusRing { shown: sourceSearchField.activeFocus }
                    }
                    property bool controllerNavigation: host.couchMode || (Controller !== null && Controller.driving)

                    function acceptInput(event) { host.handleCouchTextEntry(event, sourceSearchField, "SEARCH SOURCES", false, placeholderText) }
                    function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                    Keys.onReturnPressed: event => acceptInput(event)
                    Keys.onEnterPressed: event => host.handleCouchTextEntry(event, sourceSearchField, "SEARCH SOURCES", false, placeholderText)
                
                    rightPadding: sourceSearchFieldClear.visible ? sourceSearchFieldClear.reservedWidth : 12
                    property Item controllerRightTarget: sourceSearchFieldClear.visible ? sourceSearchFieldClear : null
                    FieldClearButton { id: sourceSearchFieldClear; field: sourceSearchField }
                }
                Repeater {
                    id: sourceRows
                    model: [
                        { name: "STEAM", enabled: () => Preferences.steamEnabled, scanner: SteamLibrary },
                        { name: "BATTLE.NET", enabled: () => Preferences.battleNetEnabled, scanner: BattleNetLibrary },
                        { name: "XODUS NEXUS", enabled: () => Preferences.xodusEnabled, scanner: XodusLibrary },
                        { name: "EPIC GAMES", enabled: () => Preferences.epicEnabled, scanner: EpicLibrary },
                        { name: "LUTRIS", enabled: () => Preferences.lutrisEnabled, scanner: LutrisLibrary },
                        { name: "HEROIC", enabled: () => Preferences.heroicEnabled, scanner: HeroicLibrary },
                        { name: "GOG", enabled: () => Preferences.gogEnabled, scanner: HeroicLibrary },
                        { name: "FAUGUS", enabled: () => Preferences.faugusEnabled, scanner: FaugusLibrary },
                        { name: "RETROARCH", enabled: () => Preferences.retroArchEnabled, scanner: RetroArchLibrary },
                        { name: "PCSX2", enabled: () => Preferences.pcsx2Enabled, scanner: Pcsx2Library },
                        { name: "RPCS3", enabled: () => Preferences.rpcs3Enabled, scanner: Rpcs3Library },
                        { name: "PPSSPP", enabled: () => Preferences.ppssppEnabled, scanner: PpssppLibrary },
                        { name: "RYUJINX", enabled: () => Preferences.ryujinxEnabled, scanner: RyujinxLibrary },
                        { name: "SHADPS4", enabled: () => Preferences.shadps4Enabled, scanner: Shadps4Library },
                        { name: "CEMU", enabled: () => Preferences.cemuEnabled, scanner: CemuLibrary },
                        { name: "MELONDS", enabled: () => Preferences.melondsEnabled, scanner: MelondsLibrary },
                        { name: "XENIA", enabled: () => Preferences.xeniaEnabled, scanner: XeniaLibrary },
                        { name: "LICHII", enabled: () => Preferences.lichiiEnabled, scanner: LichiiLibrary },
                        { name: "KYTY", enabled: () => Preferences.kytyEnabled, scanner: KytyLibrary },
                        { name: "NATIVE PORTS", source: "Ports", enabled: () => Preferences.nativePortsEnabled, scanner: NativePortLibrary },
                        { name: "GAME VIBES", source: "Game Vibes", enabled: () => Preferences.gameVibesEnabled, scanner: GameVibesLibrary,
                          note: "Most Game Vibes games are played with a keyboard and mouse; their couch cards say Keyboard." },
                        { name: "MINECRAFT", source: "Minecraft", enabled: () => Preferences.minecraftEnabled, scanner: MinecraftLibrary },
                        { name: "GEFORCE NOW", source: "GeForce NOW", enabled: () => Preferences.geforceNowEnabled, scanner: GeForceNowLibrary },
                        { name: "XBOX CLOUD GAMING", source: "Xbox Cloud Gaming", enabled: () => Preferences.xboxCloudEnabled, scanner: XboxCloudLibrary,
                          note: "Runs in Omarchy's web app window. Pressing the Xbox Home button also opens the Xbox guide inside the stream." },
                        { name: "BOTTLES", source: "Bottles", enabled: () => Preferences.bottlesEnabled, scanner: BottlesLibrary },
                        { name: "ITCH.IO", source: "Itch.io", enabled: () => Preferences.itchEnabled, scanner: ItchLibrary },
                        { name: "SCUMMVM", source: "ScummVM", enabled: () => Preferences.scummvmEnabled, scanner: ScummvmLibrary },
                        { name: "DOLPHIN", enabled: () => Preferences.dolphinEnabled, scanner: DolphinLibrary },
                        { name: "ROMM", enabled: () => Preferences.rommEnabled, scanner: RommLibrary }
                    ]
                    ColumnLayout {
                        id: sourceRow
                        required property var modelData
                        readonly property bool sourceEnabled: modelData.enabled()
                        readonly property var scanner: modelData.scanner
                        readonly property string sourceStatus: scanner ? scanner.statusText : "Unavailable"
                        readonly property string errorText: scanner ? scanner.errorText : ""
                        readonly property var detectedPaths: scanner ? scanner.detectedPaths : []
                        readonly property real lastScan: scanner && modelData.name !== "ROMM" ? scanner.lastScan : 0
                        // Heroic paths alone do not mean GOG was found.
                        readonly property bool detected: modelData.name === "GOG"
                            ? !!scanner && scanner.gogDetected : detectedPaths.length > 0
                        enabled: !DemoMode
                        readonly property bool detail: settingsOverlay.sourceDetail === modelData.name
                        readonly property Item sourceToggle: sourceSwitch
                        // Scanners report "Imported 32 installed game(s)"; this reads 1 game or 32 games.
                        readonly property string displayStatus: sourceRow.sourceEnabled
                            && sourceRow.sourceStatus === "Unavailable" ? "Not detected" : Counts.inStatus(sourceRow.sourceStatus)
                        // In use means switched on and found, by a scan or by games in the library.
                        // A source that is on but was not found is listed under Available. Without a
                        // scanner (demo and test libraries) the status reads Unavailable and only the
                        // switch counts.
                        readonly property bool inUse: sourceRow.sourceEnabled
                            && (sourceRow.sourceStatus === "Unavailable"
                                || detected
                                || host.listedSources.some(source => source.toUpperCase() === (modelData.source || modelData.name).toUpperCase()))
                        visible: settingsOverlay.sourceDetail ? detail
                                 : (settingsOverlay.sourceSearch === "" ? inUse !== settingsOverlay.availableSources : true)
                                   && modelData.name.toLowerCase().includes(settingsOverlay.sourceSearch.toLowerCase())
                        Layout.fillWidth: true
                        spacing: 5
                        RowLayout {
                            Layout.fillWidth: true
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                text: modelData.name
                                Layout.preferredWidth: 130
                                color: sourceRow.sourceEnabled ? Theme.accent : Theme.mutedText
                                font.family: Theme.fontFamily
                                font.pixelSize: UiMetrics.body * settingsPanel.uiScale
                                font.weight: Font.Bold
                            }
                            GlassButton {
                                id: sourceSwitch
                                objectName: "sourceToggle_" + modelData.name
                                compact: true
                                text: sourceRow.sourceEnabled ? "ON" : "OFF"
                                Accessible.name: modelData.name + " source"
                                selectable: true
                                selected: sourceRow.sourceEnabled
                                onClicked: {
                                    let nowEnabled = false
                                    if (modelData.name === "STEAM") {
                                        Preferences.steamEnabled = !Preferences.steamEnabled
                                        nowEnabled = Preferences.steamEnabled
                                        if (Preferences.steamEnabled) SteamLibrary.refresh()
                                    } else if (modelData.name === "BATTLE.NET") {
                                        Preferences.battleNetEnabled = !Preferences.battleNetEnabled
                                        nowEnabled = Preferences.battleNetEnabled
                                        if (Preferences.battleNetEnabled && BattleNetLibrary) BattleNetLibrary.refresh()
                                    } else if (modelData.name === "XODUS NEXUS") {
                                        Preferences.xodusEnabled = !Preferences.xodusEnabled
                                        nowEnabled = Preferences.xodusEnabled
                                        if (Preferences.xodusEnabled && XodusLibrary) XodusLibrary.refresh()
                                    } else if (modelData.name === "EPIC GAMES") {
                                        Preferences.epicEnabled = !Preferences.epicEnabled
                                        nowEnabled = Preferences.epicEnabled
                                        if (Preferences.epicEnabled && EpicLibrary) EpicLibrary.refresh()
                                    } else if (modelData.name === "LUTRIS") {
                                        Preferences.lutrisEnabled = !Preferences.lutrisEnabled
                                        nowEnabled = Preferences.lutrisEnabled
                                        if (Preferences.lutrisEnabled) LutrisLibrary.refresh()
                                    } else if (modelData.name === "HEROIC") {
                                        Preferences.heroicEnabled = !Preferences.heroicEnabled
                                        nowEnabled = Preferences.heroicEnabled
                                        if (Preferences.heroicEnabled) HeroicLibrary.refresh()
                                    } else if (modelData.name === "GOG") {
                                        Preferences.gogEnabled = !Preferences.gogEnabled
                                        nowEnabled = Preferences.gogEnabled
                                        if (Preferences.gogEnabled) HeroicLibrary.refresh()
                                    } else if (modelData.name === "FAUGUS") {
                                        Preferences.faugusEnabled = !Preferences.faugusEnabled
                                        nowEnabled = Preferences.faugusEnabled
                                        if (Preferences.faugusEnabled) FaugusLibrary.refresh()
                                    } else if (modelData.name === "PCSX2") {
                                        Preferences.pcsx2Enabled = !Preferences.pcsx2Enabled
                                        nowEnabled = Preferences.pcsx2Enabled
                                        if (Preferences.pcsx2Enabled) Pcsx2Library.refresh()
                                    } else if (modelData.name === "RPCS3") {
                                        Preferences.rpcs3Enabled = !Preferences.rpcs3Enabled
                                        nowEnabled = Preferences.rpcs3Enabled
                                        if (Preferences.rpcs3Enabled) Rpcs3Library.refresh()
                                    } else if (modelData.name === "PPSSPP") {
                                        Preferences.ppssppEnabled = !Preferences.ppssppEnabled
                                        nowEnabled = Preferences.ppssppEnabled
                                        if (Preferences.ppssppEnabled) PpssppLibrary.refresh()
                                    } else if (modelData.name === "RYUJINX") {
                                        Preferences.ryujinxEnabled = !Preferences.ryujinxEnabled
                                        nowEnabled = Preferences.ryujinxEnabled
                                        if (Preferences.ryujinxEnabled) RyujinxLibrary.refresh()
                                    } else if (modelData.name === "SHADPS4") {
                                        Preferences.shadps4Enabled = !Preferences.shadps4Enabled
                                        nowEnabled = Preferences.shadps4Enabled
                                        if (Preferences.shadps4Enabled) Shadps4Library.refresh()
                                    } else if (modelData.name === "CEMU") {
                                        Preferences.cemuEnabled = !Preferences.cemuEnabled
                                        nowEnabled = Preferences.cemuEnabled
                                        if (Preferences.cemuEnabled) CemuLibrary.refresh()
                                    } else if (modelData.name === "MELONDS") {
                                        Preferences.melondsEnabled = !Preferences.melondsEnabled
                                        nowEnabled = Preferences.melondsEnabled
                                        if (Preferences.melondsEnabled) MelondsLibrary.refresh()
                                    } else if (modelData.name === "ROMM") {
                                        Preferences.rommEnabled = !Preferences.rommEnabled
                                        nowEnabled = Preferences.rommEnabled
                                    } else if (modelData.name === "XENIA") {
                                        Preferences.xeniaEnabled = !Preferences.xeniaEnabled
                                        nowEnabled = Preferences.xeniaEnabled
                                        if (Preferences.xeniaEnabled) XeniaLibrary.refresh()
                                    } else if (modelData.name === "LICHII") {
                                        Preferences.lichiiEnabled = !Preferences.lichiiEnabled
                                        nowEnabled = Preferences.lichiiEnabled
                                        if (Preferences.lichiiEnabled) LichiiLibrary.refresh()
                                    } else if (modelData.name === "KYTY") {
                                        Preferences.kytyEnabled = !Preferences.kytyEnabled
                                        nowEnabled = Preferences.kytyEnabled
                                        if (Preferences.kytyEnabled) KytyLibrary.refresh()
                                    } else if (modelData.name === "NATIVE PORTS") {
                                        Preferences.nativePortsEnabled = !Preferences.nativePortsEnabled
                                        nowEnabled = Preferences.nativePortsEnabled
                                        if (Preferences.nativePortsEnabled) NativePortLibrary.refresh()
                                    } else if (modelData.name === "GAME VIBES") {
                                        Preferences.gameVibesEnabled = !Preferences.gameVibesEnabled
                                        nowEnabled = Preferences.gameVibesEnabled
                                        if (Preferences.gameVibesEnabled) GameVibesLibrary.refresh()
                                    } else if (modelData.name === "MINECRAFT") {
                                        Preferences.minecraftEnabled = !Preferences.minecraftEnabled
                                        nowEnabled = Preferences.minecraftEnabled
                                        if (Preferences.minecraftEnabled) MinecraftLibrary.refresh()
                                    } else if (modelData.name === "GEFORCE NOW") {
                                        Preferences.geforceNowEnabled = !Preferences.geforceNowEnabled
                                        nowEnabled = Preferences.geforceNowEnabled
                                        if (Preferences.geforceNowEnabled) GeForceNowLibrary.refresh()
                                    } else if (modelData.name === "XBOX CLOUD GAMING") {
                                        Preferences.xboxCloudEnabled = !Preferences.xboxCloudEnabled
                                        nowEnabled = Preferences.xboxCloudEnabled
                                        if (Preferences.xboxCloudEnabled) XboxCloudLibrary.refresh()
                                    } else if (modelData.name === "BOTTLES") {
                                        Preferences.bottlesEnabled = !Preferences.bottlesEnabled
                                        nowEnabled = Preferences.bottlesEnabled
                                        if (Preferences.bottlesEnabled) BottlesLibrary.refresh()
                                    } else if (modelData.name === "ITCH.IO") {
                                        Preferences.itchEnabled = !Preferences.itchEnabled
                                        nowEnabled = Preferences.itchEnabled
                                        if (Preferences.itchEnabled) ItchLibrary.refresh()
                                    } else if (modelData.name === "SCUMMVM") {
                                        Preferences.scummvmEnabled = !Preferences.scummvmEnabled
                                        nowEnabled = Preferences.scummvmEnabled
                                        if (Preferences.scummvmEnabled) ScummvmLibrary.refresh()
                                    } else if (modelData.name === "DOLPHIN") {
                                        Preferences.dolphinEnabled = !Preferences.dolphinEnabled
                                        nowEnabled = Preferences.dolphinEnabled
                                        if (Preferences.dolphinEnabled) DolphinLibrary.refresh()
                                    } else {
                                        Preferences.retroArchEnabled = !Preferences.retroArchEnabled
                                        nowEnabled = Preferences.retroArchEnabled
                                        if (Preferences.retroArchEnabled) RetroArchLibrary.refresh()
                                    }
                                    if (!nowEnabled && Library.sourceSelected(modelData.source || modelData.name)) {
                                        Library.toggleSource(modelData.source || modelData.name)
                                    }
                                }
                            }
                        GlassButton {
                            visible: !detail
                            compact: true
                            text: "DETAILS"
                            Accessible.name: modelData.name + " details"
                            onClicked: { settingsOverlay.sourceDetail = modelData.name; settingsOverlay.pageChanged() }
                        }
                            GlassButton {
                                compact: true
                                text: "RESCAN SOURCE"
                                visible: detail
                                enabled: sourceRow.sourceEnabled
                                onClicked: {
                                    if (modelData.name === "STEAM") SteamLibrary.refresh()
                                    else if (modelData.name === "BATTLE.NET" && BattleNetLibrary) BattleNetLibrary.refresh()
                                    else if (modelData.name === "XODUS NEXUS" && XodusLibrary) XodusLibrary.refresh()
                                    else if (modelData.name === "EPIC GAMES" && EpicLibrary) EpicLibrary.refresh()
                                    else if (modelData.name === "LUTRIS") LutrisLibrary.refresh()
                                    else if (modelData.name === "HEROIC") HeroicLibrary.refresh()
                                    else if (modelData.name === "GOG") HeroicLibrary.refresh()
                                    else if (modelData.name === "FAUGUS") FaugusLibrary.refresh()
                                    else if (modelData.name === "PCSX2") Pcsx2Library.refresh()
                                    else if (modelData.name === "RPCS3") Rpcs3Library.refresh()
                                    else if (modelData.name === "PPSSPP") PpssppLibrary.refresh()
                                    else if (modelData.name === "RYUJINX") RyujinxLibrary.refresh()
                                    else if (modelData.name === "SHADPS4") Shadps4Library.refresh()
                                    else if (modelData.name === "CEMU") CemuLibrary.refresh()
                                    else if (modelData.name === "MELONDS") MelondsLibrary.refresh()
                                    else if (modelData.name === "XENIA") XeniaLibrary.refresh()
                                    else if (modelData.name === "LICHII") LichiiLibrary.refresh()
                                    else if (modelData.name === "KYTY") KytyLibrary.refresh()
                                    else if (modelData.name === "NATIVE PORTS") NativePortLibrary.refresh()
                                    else if (modelData.name === "GAME VIBES" && GameVibesLibrary) GameVibesLibrary.refresh()
                                    else if (modelData.name === "MINECRAFT" && MinecraftLibrary) MinecraftLibrary.refresh()
                                    else if (modelData.name === "GEFORCE NOW" && GeForceNowLibrary) GeForceNowLibrary.refresh()
                                    else if (modelData.name === "XBOX CLOUD GAMING" && XboxCloudLibrary) XboxCloudLibrary.refresh()
                                    else if (modelData.name === "BOTTLES" && BottlesLibrary) BottlesLibrary.refresh()
                                    else if (modelData.name === "ITCH.IO" && ItchLibrary) ItchLibrary.refresh()
                                    else if (modelData.name === "SCUMMVM" && ScummvmLibrary) ScummvmLibrary.refresh()
                                    else if (modelData.name === "DOLPHIN") DolphinLibrary.refresh()
                                    else if (modelData.name === "ROMM") RommLibrary.refresh()
                                    else RetroArchLibrary.refresh()
                                }
                            }
                        }
                        Text {
                            Layout.fillWidth: true
                            text: displayStatus + (detail ? " · " + host.scanTime(sourceRow.lastScan) : "")
                            color: Theme.foreground
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                            wrapMode: Text.Wrap
                        }
                        Text {
                            objectName: "sourceNote"
                            Layout.fillWidth: true
                            visible: !!modelData.note
                            text: modelData.note || ""
                            textFormat: Text.PlainText
                            color: Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                            wrapMode: Text.Wrap
                        }
                        Text {
                            Layout.fillWidth: true
                            visible: detail && sourceRow.detectedPaths.length > 0
                            text: sourceRow.detectedPaths.join("\n")
                            color: Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                            wrapMode: Text.WrapAnywhere
                        }
                        Text {
                            Layout.fillWidth: true
                            visible: detail && sourceRow.errorText.length > 0
                            text: sourceRow.errorText
                            color: Theme.yellow
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                            wrapMode: Text.Wrap
                        }
                        Repeater {
                            model: detail && modelData.name === "STEAM" && SteamLibrary
                                   ? SteamLibrary.unavailableLibraries : []
                            RowLayout {
                                required property var modelData
                                required property int index
                                Layout.fillWidth: true
                                spacing: 8
                                Text {
                                    objectName: "steamUnavailableLibrary_" + index
                                    Layout.fillWidth: true
                                    text: modelData.path + "\nUnavailable. " + modelData.games
                                          + (modelData.games === 1 ? " game is" : " games are")
                                          + " kept until the drive is back."
                                    textFormat: Text.PlainText
                                    color: Theme.mutedText
                                    font.family: Theme.fontFamily
                                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                                    wrapMode: Text.WrapAnywhere
                                }
                                GlassButton {
                                    objectName: "steamForgetLibrary_" + index
                                    compact: true
                                    text: "FORGET"
                                    Accessible.name: "Forget Steam library " + modelData.path
                                    onClicked: SteamLibrary.forgetLibrary(modelData.path)
                                }
                            }
                        }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: !DemoMode && settingsOverlay.sourceDetail === ""
                    spacing: 8
                    Text {
                        text: "GAMES YOU ADD YOURSELF"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.section * settingsPanel.uiScale
                        font.weight: Font.DemiBold
                    }
                    Text {
                        Layout.fillWidth: true
                        text: "Add a native game or a desktop entry that no launcher reports. Removing one from Omakade never deletes its files."
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.body * settingsPanel.uiScale
                        wrapMode: Text.Wrap
                    }
                    RowLayout {
                        spacing: 8
                        GlassButton {
                            objectName: "addManualGameButton"
                            compact: true
                            text: "ADD A GAME"
                            onClicked: host.editManualGame("")
                        }
                        GlassButton {
                            compact: true
                            visible: ManualLibrary.count > 0
                            text: "MANUAL GAMES · " + ManualLibrary.count
                            onClicked: {
                                Library.sourceFilters = ["Manual"]
                                host.diagnosticsOpen = false
                                host.focusLibrary()
                            }
                        }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: !DemoMode && settingsOverlay.sourceDetail === ""
                    spacing: 8
                    Text {
                        text: "ROM FOLDERS"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.section * settingsPanel.uiScale
                        font.weight: Font.DemiBold
                    }
                    Text {
                        Layout.fillWidth: true
                        text: "Scan a folder of dumps without a RetroArch playlist. Console folders under Omarchy's ~/Games/roms and EmuDeck's ~/Emulation/roms are detected automatically. Switch, Wii U, PS2, and PS4 stay with their dedicated emulators."
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.body * settingsPanel.uiScale
                        wrapMode: Text.Wrap
                    }
                    Repeater {
                        model: Preferences.romFolders
                        RowLayout {
                            required property int index
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                Layout.fillWidth: true
                                text: {
                                    const split = modelData.lastIndexOf("|")
                                    const path = split >= 0 ? modelData.slice(0, split) : modelData
                                    const system = split >= 0 ? modelData.slice(split + 1) : ""
                                    return (system ? system.toUpperCase() + " · " : "") + path
                                }
                                color: Theme.foreground
                                font.family: Theme.fontFamily
                                font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                                wrapMode: Text.WrapAnywhere
                            }
                            GlassButton {
                                compact: true
                                text: "REMOVE"
                                onClicked: Preferences.removeRomFolderAt(index)
                            }
                        }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        GlassButton {
                            compact: true
                            text: host.romFolderSystems[host.romFolderSystemIndex].name.toUpperCase()
                            onClicked: host.romFolderSystemIndex =
                                       (host.romFolderSystemIndex + 1) % host.romFolderSystems.length
                        }
                        GlassButton {
                            compact: true
                            text: "ADD FOLDER"
                            onClicked: host.chooseRomFolder()
                        }
                    }
                }
                ColumnLayout {
                    objectName: "gogFoldersSection"
                    Layout.fillWidth: true
                    visible: (!DemoMode || GogSettingsFixture) && settingsOverlay.sourceDetail === ""
                    spacing: 8
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: "EXTRA GOG FOLDERS"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                        font.weight: Font.DemiBold
                    }
                    Text {
                        Layout.fillWidth: true
                        text: "Standard folders are discovered automatically. Add a folder containing GOG installations. Removing it here never deletes game files."
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                        wrapMode: Text.Wrap
                    }
                    Repeater {
                        model: Preferences.gogLibraryPaths
                        ColumnLayout {
                            required property var modelData
                            required property int index
                            Layout.fillWidth: true
                            RowLayout {
                                Layout.fillWidth: true
                                Text {
                                    Layout.fillWidth: true
                                    text: modelData
                                    color: Theme.foreground
                                    font.family: Theme.fontFamily
                                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                                    wrapMode: Text.WrapAnywhere
                                }
                                GlassButton {
                                    objectName: "gogRemoveFolder_" + index
                                    compact: true
                                    text: "REMOVE"
                                    Accessible.name: "Remove GOG folder " + modelData
                                    onClicked: host.removeGogLibraryFolder(modelData)
                                }
                            }
                            Text {
                                objectName: "gogFolderStatus_" + index
                                Layout.fillWidth: true
                                readonly property string scanState: HeroicLibrary
                                    ? HeroicLibrary.statusText + HeroicLibrary.errorText : ""
                                text: { scanState; return Preferences.gogLibraryPathStatus(modelData) }
                                color: Theme.mutedText
                                font.family: Theme.fontFamily
                                font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                                wrapMode: Text.Wrap
                            }
                        }
                    }
                    TextField {
                        id: gogLibraryPathField
                        objectName: "gogLibraryPathField"
                        property bool controllerNavigation: host.couchMode || (Controller !== null && Controller.driving)
                        Layout.fillWidth: true
                        placeholderText: "/path/to/GOG games"
                        Accessible.name: "GOG library folder path"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        placeholderTextColor: Theme.mutedText
                        font.pixelSize: UiMetrics.body * settingsPanel.uiScale

                        function acceptInput(event) {
                            host.handleCouchTextEntry(event, gogLibraryPathField, "GOG FOLDER", false,
                                                      gogLibraryPathField.placeholderText)
                        }
                        function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                        Keys.onReturnPressed: event => acceptInput(event)
                        Keys.onEnterPressed: function(event) {
                            host.handleCouchTextEntry(event, gogLibraryPathField, "GOG FOLDER", false,
                                                      gogLibraryPathField.placeholderText)
                        }
                        background: Rectangle {
                            radius: Math.max(5, Theme.cornerRadius)
                            color: Qt.alpha(Theme.foreground, 0.045)
                            border.width: 1
                            border.color: Qt.alpha(Theme.foreground, 0.15)

                            FocusRing { shown: gogLibraryPathField.activeFocus }
                        }
                    
                        rightPadding: gogLibraryPathFieldClear.visible ? gogLibraryPathFieldClear.reservedWidth : 12
                        property Item controllerRightTarget: gogLibraryPathFieldClear.visible ? gogLibraryPathFieldClear : null
                        FieldClearButton { id: gogLibraryPathFieldClear; field: gogLibraryPathField }
                    }
                    RowLayout {
                        spacing: 8
                        GlassButton {
                            objectName: "gogAddFolderButton"
                            compact: true
                            text: "ADD FOLDER"
                            onClicked: {
                                if (Preferences.addGogLibraryPath(gogLibraryPathField.text)) {
                                    gogLibraryPathField.clear()
                                    host.showToast("GOG folder saved")
                                } else {
                                    host.showToast("Enter an absolute folder path. Up to 64 extra folders can be saved.")
                                }
                            }
                        }
                        GlassButton {
                            compact: true
                            visible: !host.couchMode
                            text: "BROWSE"
                            onClicked: host.openGogFolderDialog()
                        }
                    }
                }
                Text {
                    visible: DemoMode
                    text: "Demo library"
                    color: Theme.accent
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 14
                    visible: settingsOverlay.section === 1
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: true
                    spacing: 6
                    Text {
                        Layout.fillWidth: true
                        wrapMode: Text.Wrap
                        text: "CONSOLE LAYOUT"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                        font.weight: Font.DemiBold
                    }
                    Text {
                        Layout.fillWidth: true
                        text: "Every console follows the library view unless you choose an override below. Pinned games can still appear beside their console card."
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                        wrapMode: Text.Wrap
                    }
                    Repeater {
                        model: Preferences.consoleSystems
                        RowLayout {
                            required property var modelData
                            Layout.fillWidth: true
                            spacing: 8
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                text: modelData.name
                                color: Theme.foreground
                                font.family: Theme.fontFamily
                                font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                                elide: Text.ElideRight
                            }
                            GlassButton {
                                compact: true
                                text: modelData.layout === "card" ? "ALWAYS CONSOLE" : modelData.layout === "library" ? "ALWAYS GAMES" : "FOLLOW VIEW"
                                Accessible.name: modelData.name + " layout: " + text
                                selected: modelData.layout === "card"
                                onClicked: Preferences.setConsoleLayout(modelData.id,
                                                                         modelData.layout === "follow" ? "card" : modelData.layout === "card" ? "library" : "follow")
                            }
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: !DemoMode
                    spacing: 8
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 4
                        Text {
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: "STANDALONE EMULATORS"
                            color: Preferences.preferStandaloneEmulators ? Theme.accent : Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                            font.weight: Font.Bold
                        }
                        Text {
                            Layout.fillWidth: true
                            text: "When a ROM has no RetroArch core, prefer Snes9x, Nestopia, and other standalone emulators over a RetroArch fallback."
                            color: Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                            wrapMode: Text.Wrap
                        }
                    }
                    GlassButton {
                        compact: true
                        text: Preferences.preferStandaloneEmulators ? "PREFERRED" : "RETROARCH FIRST"
                        Accessible.name: "Prefer standalone emulators"
                        selectable: true
                        selected: Preferences.preferStandaloneEmulators
                        onClicked: Preferences.preferStandaloneEmulators = !Preferences.preferStandaloneEmulators
                    }
                }
                GamingToolsSettings {
                    Layout.fillWidth: true
                    uiScale: settingsPanel.uiScale
                }
                Text {
                    id: collectionsHeading
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    text: "LIBRARY COLLECTIONS"
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    font.weight: Font.DemiBold
                }
                Text {
                    Layout.fillWidth: true
                    wrapMode: Text.Wrap
                    visible: Library.collectionNames.length === 0
                    text: "Create collections from a game's details."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                }
                Repeater {
                    model: Library.collectionNames
                    RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        Text {
                            Layout.fillWidth: true
                            text: modelData
                            color: Theme.foreground
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                            elide: Text.ElideRight
                        }
                        GlassButton {
                            compact: true
                            text: "DELETE"
                            onClicked: {
                                host.pendingCollectionDelete = modelData
                                host.collectionDeleteOpen = true
                            }
                        }
                    }
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: 8
                    GlassButton {
                        compact: true
                        text: "AUTO-CLOSE: " + (Preferences.closeAfterLaunch ? "ON" : "OFF")
                        selectable: true
                        selected: Preferences.closeAfterLaunch
                        onClicked: Preferences.closeAfterLaunch = !Preferences.closeAfterLaunch
                    }
                    GlassButton {
                        compact: true
                        text: "RECORD PLAYTIME: " + (Preferences.trackPlaySessions ? "ON" : "OFF")
                        selectable: true
                        selected: Preferences.trackPlaySessions
                        onClicked: {
                            Preferences.trackPlaySessions = !Preferences.trackPlaySessions
                            if (Preferences.trackPlaySessions && !!SessionRecorderStatus && !SessionRecorderStatus.recorderRunning)
                                SessionRecorderStatus.startService()
                        }
                    }
                    GlassButton {
                        objectName: "pauseUnfocusedToggle"
                        compact: true
                        visible: Preferences.trackPlaySessions
                        text: "PAUSE WHEN UNFOCUSED: " + (Preferences.pauseUnfocusedSessions ? "ON" : "OFF")
                        selectable: true
                        selected: Preferences.pauseUnfocusedSessions
                        onClicked: Preferences.pauseUnfocusedSessions = !Preferences.pauseUnfocusedSessions
                    }
                    GlassButton {
                        objectName: "discordPresenceToggle"
                        compact: true
                        visible: Preferences.trackPlaySessions
                        text: "DISCORD STATUS: " + (Preferences.discordPresence ? "ON" : "OFF")
                        selectable: true
                        selected: Preferences.discordPresence
                        onClicked: Preferences.discordPresence = !Preferences.discordPresence
                    }
                }
                Text {
                    objectName: "recorderStatusText"
                    Layout.fillWidth: true
                    text: !SessionRecorderStatus ? "Recorder status is unavailable in this preview."
                        : !SessionRecorderStatus.storageAvailable ? "Playtime storage is unavailable."
                        : SessionRecorderStatus.recorderRunning
                            ? "Recorder running. " + (Preferences.trackPlaySessions ? "Session detection is enabled." : "Recording is switched off.")
                            : "Recorder not running. " + (Preferences.trackPlaySessions ? "Recording is enabled, but new sessions will not be recorded." : "Recording is switched off.")
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Text {
                    objectName: "recorderJournalWarning"
                    Layout.fillWidth: true
                    visible: !!SessionRecorderStatus && SessionRecorderStatus.journalWarning
                    text: SessionRecorderStatus && SessionRecorderStatus.journalPending > 0
                        ? "Recovery protection is at capacity. Refused session writes are kept in the recovery file but are not yet saved; they will be written when space allows."
                        : "Recovery protection is degraded. A damaged session recovery file was set aside, so a refused write may not survive a crash until the recorder restarts."
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Text {
                    objectName: "recorderAttributionSummary"
                    Layout.fillWidth: true
                    visible: !!SessionRecorderStatus && SessionRecorderStatus.recorderRunning
                    text: SessionRecorderStatus ? SessionRecorderStatus.attributionSummary : ""
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "Recording covers emulators, installed Steam games, and supported desktop launchers. It runs separately from Omakade and continues when this window closes. Imported and recorded totals are reconciled: recorded time is added when the emulator's own counter cannot already include it, and a session that counter later counts is not counted twice. A Steam game keeps Steam's own total, and its recorded sessions add the dates Stats and Play History use. Switching recording off keeps your history and displays imported time. Pause when unfocused stops billing time while the game window is behind other work; it is off by default, since a game left running on purpose still counts as play. Discord status publishes the game you are playing as Rich Presence; it is off by default and sends only the game name and its source."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: !!SessionRecorderStatus && !SessionRecorderStatus.recorderRunning && Preferences.trackPlaySessions
                    spacing: 12
                    Text {
                        Layout.fillWidth: true
                        text: SessionRecorderStatus && SessionRecorderStatus.serviceError !== ""
                              ? SessionRecorderStatus.serviceError
                              : "Omakade's background service is off."
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                        wrapMode: Text.Wrap
                    }
                    GlassButton {
                        objectName: "startRecorderServiceButton"
                        compact: true
                        primary: true
                        enabled: !!SessionRecorderStatus && !SessionRecorderStatus.serviceBusy
                        text: SessionRecorderStatus && SessionRecorderStatus.serviceBusy ? "STARTING..." : "START SERVICE"
                        onClicked: SessionRecorderStatus.startService()
                    }
                }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 14
                    visible: settingsOverlay.section === 2
                Text {
                    Layout.fillWidth: true; wrapMode: Text.Wrap
                    text: "Optional connections add ratings, portraits, and achievements. Local games work without them."
                    color: Theme.mutedText; font.family: Theme.fontFamily; font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                }
                RommSettings { Layout.fillWidth: true; host: settingsOverlay.host }
                GlassButton {
                    objectName: "protonDbToggle"
                    Layout.fillWidth: true
                    compact: true
                    text: "PROTONDB REPORTS: " + (Preferences.protonDbEnabled ? "ON" : "OFF")
                    selectable: true
                    selected: Preferences.protonDbEnabled
                    onClicked: Preferences.protonDbEnabled = !Preferences.protonDbEnabled
                }
                Text {
                    Layout.fillWidth: true
                    text: "Optional community compatibility reports in Steam game details. Sends opened games' Steam App IDs to ProtonDB and caches results for seven days. No account or key required."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                GlassButton {
                    objectName: "protonDbBadgeToggle"
                    Layout.fillWidth: true
                    compact: true
                    visible: Preferences.protonDbEnabled
                    text: "PROTONDB BADGES ON CARDS: " + (Preferences.protonDbBadges ? "ON" : "OFF")
                    selectable: true
                    selected: Preferences.protonDbBadges
                    onClicked: Preferences.protonDbBadges = !Preferences.protonDbBadges
                }
                Text {
                    Layout.fillWidth: true
                    visible: Preferences.protonDbEnabled
                    text: "Show the ProtonDB tier on library cards. Off by default to keep the grid clean."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                GlassButton {
                    objectName: "metadataAutoIdentifyToggle"
                    Layout.fillWidth: true
                    compact: true
                    text: "IDENTIFY LIBRARY AUTOMATICALLY: " + (Preferences.metadataAutoIdentify ? "ON" : "OFF")
                    selectable: true
                    selected: Preferences.metadataAutoIdentify
                    onClicked: Preferences.metadataAutoIdentify = !Preferences.metadataAutoIdentify
                }
                Text {
                    Layout.fillWidth: true
                    text: "With IGDB or SteamGridDB connected, Omakade looks up every game in the background, sending titles, platform IDs and Steam App IDs. Turn this off to look games up only when you select Update or open a game's details."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                GlassButton {
                    Layout.fillWidth: true; compact: true
                    text: Metadata && Metadata.busy ? "UPDATING · " + Metadata.pending + " REMAINING" : "UPDATE RATINGS & PORTRAITS"
                    enabled: Metadata && !Metadata.busy
                    onClicked: Metadata.refreshLibrary()
                }
                GlassButton { compact: true; text: "STOP UPDATE"; visible: Metadata && Metadata.busy; onClicked: Metadata.cancel() }
                Text { Layout.fillWidth: true; wrapMode: Text.Wrap; text: Metadata ? Metadata.status : ""; color: Theme.mutedText; font.family: Theme.fontFamily; font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale }
                ConnectionButton { text: settingsOverlay.connectionLabel("STEAMGRIDDB PORTRAIT COVERS", Metadata && Metadata.hasGridKey, ""); selected: settingsOverlay.connection === 3; onClicked: { settingsOverlay.connection = settingsOverlay.connection === 3 ? -1 : 3; settingsOverlay.pageChanged() } }
                ColumnLayout {
                    Layout.fillWidth: true; spacing: 10; visible: settingsOverlay.connection === 3
                    Text { Layout.fillWidth: true; wrapMode: Text.Wrap; text: "Add a SteamGridDB API key for portrait covers. You can choose a different portrait in each game's details. Once connected, game titles and IDs are sent to SteamGridDB in the background unless Identify Library Automatically is off."; color: Theme.mutedText; font.family: Theme.fontFamily; font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale }
                    TextField {
                        id: gridKeyField; Layout.fillWidth: true
                        placeholderText: Metadata && Metadata.hasGridKey ? "API key saved securely" : "SteamGridDB API key"
                        echoMode: TextInput.Password; color: Theme.foreground; font.family: Theme.fontFamily
                        Accessible.name: "SteamGridDB API key"
                        placeholderTextColor: Theme.mutedText
                    background: Rectangle {
                        radius: Math.max(5, Theme.cornerRadius)
                        color: Qt.rgba(Theme.foreground.r, Theme.foreground.g, Theme.foreground.b, 0.045)
                        border.width: 1
                        border.color: Qt.rgba(Theme.foreground.r, Theme.foreground.g, Theme.foreground.b, 0.12)

                        FocusRing { shown: gridKeyField.activeFocus }
                    }
                    property bool controllerNavigation: host.couchMode || (Controller !== null && Controller.driving)

                        function acceptInput(event) { host.handleCouchTextEntry(event, gridKeyField, "STEAMGRIDDB KEY", true, placeholderText) }
                        function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                        Keys.onReturnPressed: event => acceptInput(event)
                        Keys.onEnterPressed: event => host.handleCouchTextEntry(event, gridKeyField, "STEAMGRIDDB KEY", true, placeholderText)
                    
                        rightPadding: gridKeyFieldClear.visible ? gridKeyFieldClear.reservedWidth : 12
                        property Item controllerRightTarget: gridKeyFieldClear.visible ? gridKeyFieldClear : null
                        FieldClearButton { id: gridKeyFieldClear; field: gridKeyField }
                    }
                    Flow {
                        Layout.fillWidth: true; spacing: 8
                        GlassButton { compact: true; text: "SAVE KEY"; enabled: Metadata && !Metadata.busy && gridKeyField.text.length > 0; onClicked: { Metadata.storeGridKey(gridKeyField.text); gridKeyField.clear() } }
                        GlassButton { compact: true; text: "DISCONNECT"; enabled: Metadata && Metadata.hasGridKey && !Metadata.busy; onClicked: Metadata.removeGridKey() }
                        GlassButton { compact: true; text: "TEST CONNECTION"; enabled: Metadata && Metadata.hasGridKey && !Metadata.busy; onClicked: Metadata.testGridConnection() }
                        GlassButton { compact: true; text: "GET AN API KEY"; onClicked: Qt.openUrlExternally("https://www.steamgriddb.com/profile/preferences/api") }
                    }
                }
                ConnectionButton { text: settingsOverlay.connectionLabel("STEAM LIBRARY INFORMATION", SteamAccount && SteamAccount.hasApiKey && SteamAccount.steamId.length > 0, SteamAccount ? SteamAccount.state : ""); selected: settingsOverlay.connection === 0; onClicked: { settingsOverlay.connection = settingsOverlay.connection === 0 ? -1 : 0; settingsOverlay.pageChanged() } }
                ColumnLayout { Layout.fillWidth: true; spacing: 12; visible: settingsOverlay.connection === 0
                Text {
                    Layout.fillWidth: true
                    text: SteamAccount
                          ? SteamAccount.statusText
                          : "Local Steam data is used in demo mode."
                    color: SteamAccount && (SteamAccount.state === "invalid-key"
                                            || SteamAccount.state === "private"
                                            || SteamAccount.state === "rate-limited")
                           ? Theme.yellow : Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    enabled: SteamAccount !== null
                    TextField {
                        id: steamIdField
                        property bool controllerNavigation: host.couchMode || (Controller !== null && Controller.driving)
                        Layout.fillWidth: true
                        placeholderText: "Steam ID (17 digits, starts with 7656119)"
                        Accessible.name: "Steam ID"
                        // Copy the saved value in instead of binding so a keyring lookup
                        // finishing mid-edit cannot overwrite what is being typed.
                        readonly property string savedText: SteamAccount ? SteamAccount.steamId : ""
                        onSavedTextChanged: if (!activeFocus) text = savedText
                        Component.onCompleted: text = savedText
                        color: Theme.foreground
                        placeholderTextColor: Theme.mutedText
                        font.family: Theme.fontFamily
                        inputMethodHints: Qt.ImhDigitsOnly

                        function acceptInput(event) {
                            host.handleCouchTextEntry(event, steamIdField, "STEAM ID", false,
                                                      steamIdField.placeholderText)
                        }
                        function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                        Keys.onReturnPressed: event => acceptInput(event)
                        Keys.onEnterPressed: function(event) {
                            host.handleCouchTextEntry(event, steamIdField, "STEAM ID", false,
                                                      steamIdField.placeholderText)
                        }
                        background: Rectangle {
                            radius: Math.max(5, Theme.cornerRadius)
                            color: Qt.alpha(Theme.foreground, 0.045)
                            border.width: 1
                            border.color: Qt.alpha(Theme.foreground, 0.15)

                            FocusRing { shown: steamIdField.activeFocus }
                        }
                    
                        rightPadding: steamIdFieldClear.visible ? steamIdFieldClear.reservedWidth : 12
                        property Item controllerRightTarget: steamIdFieldClear.visible ? steamIdFieldClear : null
                        FieldClearButton { id: steamIdFieldClear; field: steamIdField }
                    }
                    GlassButton {
                        compact: true
                        text: "SAVE ID"
                        onClicked: SteamAccount.setSteamId(steamIdField.text)
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    enabled: SteamAccount !== null && !SteamAccount.busy
                    TextField {
                        id: apiKeyField
                        property bool controllerNavigation: host.couchMode || (Controller !== null && Controller.driving)
                        Layout.fillWidth: true
                        Accessible.name: "Steam Web API key"
                        placeholderText: SteamAccount && SteamAccount.hasApiKey
                                         ? "API key stored securely" : "Steam Web API key"
                        color: Theme.foreground
                        placeholderTextColor: Theme.mutedText
                        echoMode: TextInput.Password
                        font.family: Theme.fontFamily

                        function acceptInput(event) {
                            host.handleCouchTextEntry(event, apiKeyField, "STEAM WEB API KEY", true,
                                                      apiKeyField.placeholderText)
                        }
                        function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                        Keys.onReturnPressed: event => acceptInput(event)
                        Keys.onEnterPressed: function(event) {
                            host.handleCouchTextEntry(event, apiKeyField, "STEAM WEB API KEY", true,
                                                      apiKeyField.placeholderText)
                        }
                        background: Rectangle {
                            radius: Math.max(5, Theme.cornerRadius)
                            color: Qt.alpha(Theme.foreground, 0.045)
                            border.width: 1
                            border.color: Qt.alpha(Theme.foreground, 0.15)

                            FocusRing { shown: apiKeyField.activeFocus }
                        }
                    
                        rightPadding: apiKeyFieldClear.visible ? apiKeyFieldClear.reservedWidth : 12
                        property Item controllerRightTarget: apiKeyFieldClear.visible ? apiKeyFieldClear : null
                        FieldClearButton { id: apiKeyFieldClear; field: apiKeyField }
                    }
                    GlassButton {
                        compact: true
                        text: "SAVE KEY"
                        onClicked: {
                            SteamAccount.storeApiKey(apiKeyField.text)
                            apiKeyField.clear()
                        }
                    }
                    GlassButton {
                        compact: true
                        visible: SteamAccount ? SteamAccount.hasApiKey : false
                        text: "REMOVE"
                        onClicked: SteamAccount.removeApiKey()
                    }
                }
                GlassButton {
                    compact: true
                    text: "GET A KEY FROM STEAM"
                    onClicked: Qt.openUrlExternally("https://steamcommunity.com/dev/apikey")
                }
                RowLayout {
                    Layout.fillWidth: true
                    GlassButton {
                        compact: true
                        enabled: SteamAccount !== null && !SteamAccount.busy
                                 && SteamAccount.hasApiKey
                                 && SteamAccount.steamId.length > 0
                        text: SteamAccount && SteamAccount.busy
                              ? "SYNCING STEAM LIBRARY" : "SYNC OWNED STEAM LIBRARY"
                        onClicked: SteamAccount.refreshOwnedGames()
                    }
                    Text {
                        visible: SteamAccount && SteamAccount.ownedGameCount > 0
                        text: SteamAccount
                              ? Counts.text(SteamAccount.ownedGameCount, "OWNED GAME", "OWNED GAMES") + " CACHED" : ""
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    }
                    Item { Layout.fillWidth: true }
                }
                Text {
                    Layout.fillWidth: true
                    text: "OWNED LIBRARY SYNC REQUIRES PUBLIC STEAM GAME DETAILS"
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                }
                ConnectionButton { text: settingsOverlay.connectionLabel("RETROACHIEVEMENTS", RetroAchievements && RetroAchievements.hasApiKey && RetroAchievements.username.length > 0, RetroAchievements ? RetroAchievements.state : ""); selected: settingsOverlay.connection === 1; onClicked: { settingsOverlay.connection = settingsOverlay.connection === 1 ? -1 : 1; settingsOverlay.pageChanged() } }
                ColumnLayout { Layout.fillWidth: true; spacing: 12; visible: settingsOverlay.connection === 1
                Text {
                    Layout.fillWidth: true
                    text: RetroAchievements
                          ? RetroAchievements.statusText
                          : "RetroAchievements is unavailable in demo mode."
                    color: RetroAchievements && (RetroAchievements.state === "invalid-key"
                                                 || RetroAchievements.state === "unsupported"
                                                 || RetroAchievements.state === "rate-limited")
                           ? Theme.yellow : Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    enabled: RetroAchievements !== null && !RetroAchievements.busy
                    TextField {
                        id: retroAchievementsUsernameField
                        property bool controllerNavigation: host.couchMode || (Controller !== null && Controller.driving)
                        Layout.fillWidth: true
                        placeholderText: "RetroAchievements username"
                        text: RetroAchievements ? RetroAchievements.username : ""
                        color: Theme.foreground
                        placeholderTextColor: Theme.mutedText
                        font.family: Theme.fontFamily

                        function acceptInput(event) {
                            host.handleCouchTextEntry(event, retroAchievementsUsernameField,
                                                      "RETROACHIEVEMENTS USERNAME", false,
                                                      retroAchievementsUsernameField.placeholderText)
                        }
                        function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                        Keys.onReturnPressed: event => acceptInput(event)
                        Keys.onEnterPressed: function(event) {
                            host.handleCouchTextEntry(event, retroAchievementsUsernameField,
                                                      "RETROACHIEVEMENTS USERNAME", false,
                                                      retroAchievementsUsernameField.placeholderText)
                        }
                        background: Rectangle {
                            radius: Math.max(5, Theme.cornerRadius)
                            color: Qt.alpha(Theme.foreground, 0.045)
                            border.width: 1
                            border.color: Qt.alpha(Theme.foreground, 0.15)

                            FocusRing { shown: retroAchievementsUsernameField.activeFocus }
                        }
                    
                        rightPadding: retroAchievementsUsernameFieldClear.visible ? retroAchievementsUsernameFieldClear.reservedWidth : 12
                        property Item controllerRightTarget: retroAchievementsUsernameFieldClear.visible ? retroAchievementsUsernameFieldClear : null
                        FieldClearButton { id: retroAchievementsUsernameFieldClear; field: retroAchievementsUsernameField }
                    }
                    GlassButton {
                        compact: true
                        text: "SAVE USERNAME"
                        onClicked: RetroAchievements.setUsername(retroAchievementsUsernameField.text)
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    enabled: RetroAchievements !== null && !RetroAchievements.busy
                    TextField {
                        id: retroAchievementsKeyField
                        property bool controllerNavigation: host.couchMode || (Controller !== null && Controller.driving)
                        Layout.fillWidth: true
                        placeholderText: RetroAchievements && RetroAchievements.hasApiKey
                                         ? "API key stored securely" : "RetroAchievements Web API key"
                        color: Theme.foreground
                        placeholderTextColor: Theme.mutedText
                        echoMode: TextInput.Password

                        function acceptInput(event) {
                            host.handleCouchTextEntry(event, retroAchievementsKeyField,
                                                      "RETROACHIEVEMENTS API KEY", true,
                                                      retroAchievementsKeyField.placeholderText)
                        }
                        function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                        Keys.onReturnPressed: event => acceptInput(event)
                        Keys.onEnterPressed: function(event) {
                            host.handleCouchTextEntry(event, retroAchievementsKeyField,
                                                      "RETROACHIEVEMENTS API KEY", true,
                                                      retroAchievementsKeyField.placeholderText)
                        }
                        font.family: Theme.fontFamily
                        background: Rectangle {
                            radius: Math.max(5, Theme.cornerRadius)
                            color: Qt.alpha(Theme.foreground, 0.045)
                            border.width: 1
                            border.color: Qt.alpha(Theme.foreground, 0.15)

                            FocusRing { shown: retroAchievementsKeyField.activeFocus }
                        }
                    
                        rightPadding: retroAchievementsKeyFieldClear.visible ? retroAchievementsKeyFieldClear.reservedWidth : 12
                        property Item controllerRightTarget: retroAchievementsKeyFieldClear.visible ? retroAchievementsKeyFieldClear : null
                        FieldClearButton { id: retroAchievementsKeyFieldClear; field: retroAchievementsKeyField }
                    }
                    GlassButton {
                        compact: true
                        text: "SAVE KEY"
                        onClicked: {
                            RetroAchievements.storeApiKey(retroAchievementsKeyField.text)
                            retroAchievementsKeyField.clear()
                        }
                    }
                    GlassButton {
                        compact: true
                        visible: RetroAchievements ? RetroAchievements.hasApiKey : false
                        text: "REMOVE"
                        onClicked: RetroAchievements.removeApiKey()
                    }
                }
                GlassButton {
                    compact: true
                    text: "GET A KEY FROM RETROACHIEVEMENTS"
                    onClicked: Qt.openUrlExternally("https://retroachievements.org/settings")
                }
                Text {
                    Layout.fillWidth: true
                    text: "SUPPORTS NES, SNES, GENESIS, GAME BOY AND OTHER CARTRIDGE SYSTEMS FIRST; DISC-BASED SYSTEMS ARE NOT MATCHED YET"
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                }
                ConnectionButton {
                    objectName: "epicConnectionButton"
                    text: settingsOverlay.connectionLabel("EPIC GAMES ACHIEVEMENTS",
                                                          typeof EpicAchievements !== "undefined" && EpicAchievements !== null
                                                          && EpicAchievements.hasApiKey,
                                                          typeof EpicAchievements !== "undefined" && EpicAchievements !== null
                                                          ? EpicAchievements.state : "")
                    selected: settingsOverlay.connection === 4
                    onClicked: { settingsOverlay.connection = settingsOverlay.connection === 4 ? -1 : 4; settingsOverlay.pageChanged() }
                }
                ColumnLayout { id: epicConnection; Layout.fillWidth: true; spacing: 12; visible: settingsOverlay.connection === 4
                readonly property var epic: typeof EpicAchievements !== "undefined" ? EpicAchievements : null
                Text {
                    Layout.fillWidth: true
                    text: epicConnection.epic ? epicConnection.epic.statusText : "Epic achievements are unavailable in demo mode."
                    color: epicConnection.epic && (epicConnection.epic.state === "invalid-key"
                                           || epicConnection.epic.state === "secret-service"
                                           || epicConnection.epic.state === "rate-limited")
                           ? Theme.yellow : Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "Shows achievements for games from Epic's Linux launcher. Select Open Epic Sign-In and sign in on Epic's website. The page then shows a block of text: select all of it with Ctrl+A, copy it with Ctrl+C, and select Sign In With Copied Page. You don't need to find the code in it. Omakade keeps the sign-in in Secret Service and never reads the Epic launcher's own. This uses the same unofficial Epic endpoints as Legendary and Heroic, so it can stop working if Epic changes them."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: 10
                    visible: epicConnection.epic !== null && !epicConnection.epic.hasApiKey
                    GlassButton {
                        compact: true
                        text: "OPEN EPIC SIGN-IN"
                        onClicked: Qt.openUrlExternally(EpicAchievements.loginUrl)
                    }
                    GlassButton {
                        objectName: "epicClipboardSignIn"
                        compact: true
                        enabled: epicConnection.epic !== null && !epicConnection.epic.busy
                        text: "SIGN IN WITH COPIED PAGE"
                        onClicked: EpicAchievements.signInFromClipboard()
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: epicConnection.epic !== null && !epicConnection.epic.hasApiKey
                    text: "Or paste the whole page here:"
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: epicConnection.epic !== null && !epicConnection.epic.hasApiKey
                    enabled: epicConnection.epic !== null && !epicConnection.epic.busy
                    TextField {
                        id: epicCodeField
                        property bool controllerNavigation: host.couchMode || (Controller !== null && Controller.driving)
                        Layout.fillWidth: true
                        placeholderText: "Page Epic shows after sign-in"
                        Accessible.name: "Page Epic shows after sign-in"
                        color: Theme.foreground
                        placeholderTextColor: Theme.mutedText
                        echoMode: TextInput.Password
                        font.family: Theme.fontFamily

                        function acceptInput(event) {
                            host.handleCouchTextEntry(event, epicCodeField, "PAGE EPIC SHOWS AFTER SIGN-IN", true,
                                                      epicCodeField.placeholderText)
                        }
                        function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                        Keys.onReturnPressed: event => acceptInput(event)
                        Keys.onEnterPressed: event => acceptInput(event)
                        background: Rectangle {
                            radius: Math.max(5, Theme.cornerRadius)
                            color: Qt.alpha(Theme.foreground, 0.045)
                            border.width: 1
                            border.color: Qt.alpha(Theme.foreground, 0.15)

                            FocusRing { shown: epicCodeField.activeFocus }
                        }

                        rightPadding: epicCodeFieldClear.visible ? epicCodeFieldClear.reservedWidth : 12
                        property Item controllerRightTarget: epicCodeFieldClear.visible ? epicCodeFieldClear : null
                        FieldClearButton { id: epicCodeFieldClear; field: epicCodeField }
                    }
                    GlassButton {
                        compact: true
                        text: "SIGN IN"
                        enabled: epicCodeField.text.length > 0
                        onClicked: {
                            EpicAchievements.signIn(epicCodeField.text)
                            epicCodeField.clear()
                        }
                    }
                }
                GlassButton {
                    compact: true
                    visible: epicConnection.epic !== null && epicConnection.epic.hasApiKey
                    enabled: epicConnection.epic !== null && !epicConnection.epic.busy
                    text: "SIGN OUT OF EPIC"
                    onClicked: EpicAchievements.signOut()
                }
                }
                ConnectionButton { text: settingsOverlay.connectionLabel("RATINGS AND GAME INFORMATION · IGDB", Insights && Insights.configured, ""); selected: settingsOverlay.connection === 2; onClicked: { settingsOverlay.connection = settingsOverlay.connection === 2 ? -1 : 2; settingsOverlay.pageChanged() } }
                ColumnLayout { Layout.fillWidth: true; spacing: 12; visible: settingsOverlay.connection === 2
                Text {
                    Layout.fillWidth: true
                    text: Insights ? Insights.statusText : "IGDB is unavailable in demo mode."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "Once connected, game titles, platform IDs and Steam App IDs are sent to IGDB in the background unless Identify Library Automatically is off."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "TWITCH SETUP · Create Application, not Extension · Redirect: http://localhost · Client type: Confidential · Manage → New Secret"
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    enabled: Insights !== null && !Insights.busy
                    TextField {
                        id: igdbClientIdField
                        property bool controllerNavigation: host.couchMode || (Controller !== null && Controller.driving)
                        Layout.fillWidth: true
                        placeholderText: "Twitch developer client ID"
                        Accessible.name: placeholderText
                        readonly property string savedText: Insights ? Insights.clientId : ""
                        onSavedTextChanged: if (!activeFocus) text = savedText
                        Component.onCompleted: text = savedText
                        color: Theme.foreground
                        placeholderTextColor: Theme.mutedText
                        font.family: Theme.fontFamily

                        function acceptInput(event) {
                            host.handleCouchTextEntry(event, igdbClientIdField,
                                                      "TWITCH CLIENT ID", false,
                                                      igdbClientIdField.placeholderText)
                        }
                        function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                        Keys.onReturnPressed: event => acceptInput(event)
                        Keys.onEnterPressed: function(event) {
                            host.handleCouchTextEntry(event, igdbClientIdField,
                                                      "TWITCH CLIENT ID", false,
                                                      igdbClientIdField.placeholderText)
                        }
                        background: Rectangle {
                            radius: Math.max(5, Theme.cornerRadius)
                            color: Qt.alpha(Theme.foreground, 0.045)
                            border.width: 1
                            border.color: Qt.alpha(Theme.foreground, 0.15)

                            FocusRing { shown: igdbClientIdField.activeFocus }
                        }
                    
                        rightPadding: igdbClientIdFieldClear.visible ? igdbClientIdFieldClear.reservedWidth : 12
                        property Item controllerRightTarget: igdbClientIdFieldClear.visible ? igdbClientIdFieldClear : null
                        FieldClearButton { id: igdbClientIdFieldClear; field: igdbClientIdField }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    enabled: Insights !== null && !Insights.busy
                    TextField {
                        id: igdbSecretField
                        property bool controllerNavigation: host.couchMode || (Controller !== null && Controller.driving)
                        Layout.fillWidth: true
                        Accessible.name: "Twitch developer client secret"
                        placeholderText: Insights && Insights.hasClientSecret
                                         ? "Client secret stored securely" : "Twitch developer client secret"
                        color: Theme.foreground
                        placeholderTextColor: Theme.mutedText
                        echoMode: TextInput.Password

                        function acceptInput(event) {
                            host.handleCouchTextEntry(event, igdbSecretField,
                                                      "TWITCH CLIENT SECRET", true,
                                                      igdbSecretField.placeholderText)
                        }
                        function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                        Keys.onReturnPressed: event => acceptInput(event)
                        Keys.onEnterPressed: function(event) {
                            host.handleCouchTextEntry(event, igdbSecretField,
                                                      "TWITCH CLIENT SECRET", true,
                                                      igdbSecretField.placeholderText)
                        }
                        font.family: Theme.fontFamily
                        background: Rectangle {
                            radius: Math.max(5, Theme.cornerRadius)
                            color: Qt.alpha(Theme.foreground, 0.045)
                            border.width: 1
                            border.color: Qt.alpha(Theme.foreground, 0.15)

                            FocusRing { shown: igdbSecretField.activeFocus }
                        }
                    
                        rightPadding: igdbSecretFieldClear.visible ? igdbSecretFieldClear.reservedWidth : 12
                        property Item controllerRightTarget: igdbSecretFieldClear.visible ? igdbSecretFieldClear : null
                        FieldClearButton { id: igdbSecretFieldClear; field: igdbSecretField }
                    }
                    GlassButton {
                        compact: true
                        text: "SAVE CONNECTION"
                        onClicked: {
                            Insights.saveCredentials(igdbClientIdField.text, igdbSecretField.text)
                            igdbSecretField.clear()
                        }
                    }
                    GlassButton {
                        compact: true
                        visible: Insights ? Insights.configured : false
                        text: "REMOVE"
                        onClicked: Insights.removeCredentials()
                    }
                }
                GlassButton {
                    compact: true; text: "TEST CONNECTION"
                    enabled: Insights && Insights.configured && !Insights.busy && Metadata && !Metadata.busy
                    onClicked: Insights.testConnection()
                }
                GlassButton {
                    compact: true
                    text: "OPEN TWITCH APPLICATIONS"
                    onClicked: Qt.openUrlExternally("https://dev.twitch.tv/console/apps")
                }
                }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 14
                    visible: settingsOverlay.section === 3
                Text { textFormat: Text.PlainText; Layout.fillWidth: true; text: Controller.connected ? "CONTROLLER · " + Controller.name : "CONTROLLER · NOT CONNECTED"; color: Theme.foreground; font.family: Theme.fontFamily; font.pixelSize: UiMetrics.label * settingsPanel.uiScale }
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    GlassButton { compact: true; enabled: !GameMode.hasSession; text: host.couchMode ? "SWITCH TO DESKTOP" : "GAME MODE ON THIS DISPLAY"; onClicked: host.setCouchMode(!host.couchMode) }
                    GlassButton {
                        objectName: "openGamingSetupButton"
                        compact: true
                        visible: typeof GamingSetup !== "undefined" && GamingSetup !== null
                        text: "GAMING SETUP"
                        onClicked: {
                            host.diagnosticsOpen = false
                            if (GamingSetup) GamingSetup.openPanel()
                        }
                    }
                }
                Text {
                    Layout.topMargin: 10
                    text: "GAME MODE"
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    font.weight: Font.DemiBold
                }
                Text {
                    Layout.fillWidth: true
                    text: "F11, Start, the GAME MODE button and the controller Home button play fullscreen on the display you are using and leave sound and notifications alone. Start Game Mode, " + (GameModeShortcut.available ? GameModeShortcut.keyLabel : "Super + Ctrl + G") + " and holding the controller Home button use the display and sound chosen here. Leaving puts the display, sound and notifications back the way they were."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Text {
                    text: "DISPLAY"
                    color: Theme.foreground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                }
                ThemedComboBox {
                    objectName: "gameModeDisplayButton"
                    uiScale: settingsPanel.uiScale
                    Layout.fillWidth: true
                    availabilityRole: "available"
                    model: GameMode.displayOptions
                    textRole: "label"
                    currentIndex: GameMode.displayIndex
                    enabled: (!GameMode.hasSession || GameMode.inPlace) && !GameMode.busy
                    onActivated: index => GameMode.selectDisplay(index)
                    Accessible.name: "Game Mode display"
                }
                Text {
                    Layout.fillWidth: true
                    visible: !GameMode.displayManaged
                    text: "Choosing another display needs Hyprland with a Lua configuration."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Text {
                    text: "SOUND"
                    color: Theme.foreground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                }
                ThemedComboBox {
                    objectName: "gameModeSoundButton"
                    uiScale: settingsPanel.uiScale
                    Layout.fillWidth: true
                    availabilityRole: "available"
                    model: GameMode.soundOptions
                    textRole: "label"
                    currentIndex: GameMode.soundIndex
                    enabled: (!GameMode.hasSession || GameMode.inPlace) && !GameMode.busy
                    onActivated: index => GameMode.selectSound(index)
                    Accessible.name: "Game Mode sound output"
                }
                Text {
                    Layout.fillWidth: true
                    text: "Choosing a sound output switches all desktop audio, including music and calls. Your previous output returns when you leave."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: GameMode.notificationsManaged
                    Text {
                        Layout.fillWidth: true
                        text: "NOTIFICATIONS IN GAME MODE"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "gameModeNotificationsButton"
                        compact: true
                        enabled: (!GameMode.hasSession || GameMode.inPlace) && !GameMode.busy
                        text: GameMode.silenceNotifications ? "SILENCED" : "UNCHANGED"
                        selectable: true
                        selected: GameMode.silenceNotifications
                        Accessible.name: "Silence notifications in Game Mode"
                        onClicked: GameMode.silenceNotifications = !GameMode.silenceNotifications
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: GameMode.powerManaged
                    Text {
                        Layout.fillWidth: true
                        text: "PERFORMANCE POWER PROFILE"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "gameModePowerProfileButton"
                        compact: true
                        enabled: (!GameMode.hasSession || GameMode.inPlace) && !GameMode.busy
                        text: GameMode.performanceProfile ? "HOLD ON AC" : "UNCHANGED"
                        selectable: true
                        selected: GameMode.performanceProfile
                        Accessible.name: "Hold performance power profile on AC in Game Mode"
                        onClicked: GameMode.performanceProfile = !GameMode.performanceProfile
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: GameMode.powerManaged && GameMode.performanceProfile
                    Text {
                        Layout.fillWidth: true
                        text: "ALSO HOLD PERFORMANCE ON BATTERY"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "gameModePowerBatteryButton"
                        compact: true
                        enabled: (!GameMode.hasSession || GameMode.inPlace) && !GameMode.busy
                        text: GameMode.performanceProfileOnBattery ? "ON" : "OFF"
                        selectable: true
                        selected: GameMode.performanceProfileOnBattery
                        Accessible.name: "Also hold performance power profile on battery"
                        onClicked: GameMode.performanceProfileOnBattery = !GameMode.performanceProfileOnBattery
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: GameMode.nightLightManaged
                    Text {
                        Layout.fillWidth: true
                        text: "PAUSE NIGHT LIGHT IN GAME MODE"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "gameModeNightLightButton"
                        compact: true
                        enabled: (!GameMode.hasSession || GameMode.inPlace) && !GameMode.busy
                        text: GameMode.pauseNightLight ? "PAUSED" : "UNCHANGED"
                        selectable: true
                        selected: GameMode.pauseNightLight
                        Accessible.name: "Pause night light in Game Mode"
                        onClicked: GameMode.pauseNightLight = !GameMode.pauseNightLight
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: GameMode.effectsManaged
                    Text {
                        Layout.fillWidth: true
                        text: "FULLSCREEN VARIABLE REFRESH RATE (VRR)"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "gameModeVrrButton"
                        compact: true
                        enabled: (!GameMode.hasSession || GameMode.inPlace) && !GameMode.busy
                        text: GameMode.enableVrr ? "ON" : "UNCHANGED"
                        selectable: true
                        selected: GameMode.enableVrr
                        Accessible.name: "Enable fullscreen VRR in Game Mode"
                        onClicked: GameMode.enableVrr = !GameMode.enableVrr
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: GameMode.effectsManaged
                    Text {
                        Layout.fillWidth: true
                        text: "DISABLE BLUR AND ANIMATIONS"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "gameModeEffectsButton"
                        compact: true
                        enabled: (!GameMode.hasSession || GameMode.inPlace) && !GameMode.busy
                        text: GameMode.disableEffects ? "OFF IN GAME MODE" : "UNCHANGED"
                        selectable: true
                        selected: GameMode.disableEffects
                        Accessible.name: "Disable blur and animations in Game Mode"
                        onClicked: GameMode.disableEffects = !GameMode.disableEffects
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: GameMode.steamAvailable
                    Text {
                        Layout.fillWidth: true
                        text: "START STEAM IN THE BACKGROUND"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "gameModeWarmSteamButton"
                        compact: true
                        text: GameMode.warmSteam ? "ON" : "OFF"
                        selectable: true
                        selected: GameMode.warmSteam
                        Accessible.name: "Start Steam in the background"
                        onClicked: GameMode.warmSteam = !GameMode.warmSteam
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: GameMode.steamAvailable
                    text: "Starts Steam minimized when Game Mode starts, so Steam games open without waiting for it. Steam keeps running after you leave."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: GameMode.displayManaged
                    Text {
                        Layout.fillWidth: true
                        text: "HOLD LAUNCHER WINDOWS"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "gameModeHoldLaunchersButton"
                        compact: true
                        text: GameMode.holdLaunchers ? "ON" : "OFF"
                        selectable: true
                        selected: GameMode.holdLaunchers
                        Accessible.name: "Hold launcher windows"
                        onClicked: GameMode.holdLaunchers = !GameMode.holdLaunchers
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: GameMode.displayManaged
                    text: "While a game starts, launcher, update and sign-in windows wait out of sight and Omakade stays in front. Any of them can be opened from the Starting screen."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: GameModeShortcut.available
                    Text {
                        Layout.fillWidth: true
                        text: "KEYBOARD SHORTCUT"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "gameModeShortcutButton"
                        compact: true
                        visible: GameModeShortcut.bound || GameModeShortcut.takenBy === ""
                        enabled: !GameModeShortcut.busy
                        text: (GameModeShortcut.bound ? "REMOVE " : "ADD ")
                              + GameModeShortcut.keyLabel.toUpperCase()
                        onClicked: GameModeShortcut.bound ? GameModeShortcut.remove()
                                                          : GameModeShortcut.add()
                    }
                }
                Text {
                    objectName: "gameModeShortcutStatus"
                    Layout.fillWidth: true
                    visible: GameModeShortcut.available
                    text: GameModeShortcut.statusText !== "" ? GameModeShortcut.statusText
                          : GameModeShortcut.bound
                            ? GameModeShortcut.keyLabel + " starts Game Mode. Press it again to leave."
                          : GameModeShortcut.takenBy !== ""
                            ? GameModeShortcut.keyLabel + " is already used for " + GameModeShortcut.takenBy
                              + ". Bind another key to omakade --game-mode-toggle in ~/.config/hypr/bindings.lua."
                            : "Omarchy leaves " + GameModeShortcut.keyLabel
                              + " free. Adding it writes one line to ~/.config/hypr/bindings.lua."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: GameModeGuideButton.available
                    Text {
                        Layout.fillWidth: true
                        text: "CONTROLLER HOME BUTTON"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "gameModeGuideButton"
                        compact: true
                        enabled: !GameModeGuideButton.busy
                        text: GameModeGuideButton.enabled ? "TURN OFF" : "TURN ON"
                        onClicked: GameModeGuideButton.enabled ? GameModeGuideButton.disable()
                                                               : GameModeGuideButton.enable()
                    }
                }
                Text {
                    objectName: "gameModeGuideButtonStatus"
                    Layout.fillWidth: true
                    visible: GameModeGuideButton.available
                    text: (GameModeGuideButton.statusText !== "" ? GameModeGuideButton.statusText
                            + (/[.!?]$/.test(GameModeGuideButton.statusText) ? "" : ".")
                          : GameModeGuideButton.enabled
                            ? "The Xbox, PlayStation or Home button on any controller starts and leaves Game Mode, even with Omakade closed."
                            : "Use the Xbox, PlayStation or Home button on any controller to start and leave Game Mode, even with Omakade closed. Omakade only reads that button.")
                          + " Steam reacts to Home too and opens its overlay in Steam games. In Steam, open Settings > Controller > Show Advanced Settings and turn off \"Enable Guide Button Chords for controllers\" and \"Guide button focuses Steam\"."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: GameModeGuideButton.available && GameModeGuideButton.enabled
                    Text {
                        Layout.fillWidth: true
                        text: "HOME BUTTON IN GAMES"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "homeButtonOpensGuide"
                        compact: true
                        text: Preferences.homeButtonOpensGuide ? "GUIDE" : "GAME MODE"
                        onClicked: Preferences.homeButtonOpensGuide = !Preferences.homeButtonOpensGuide
                    }
                }
                Text {
                    objectName: "homeButtonOpensGuideStatus"
                    Layout.fillWidth: true
                    visible: GameModeGuideButton.available && GameModeGuideButton.enabled
                    text: Preferences.homeButtonOpensGuide
                          ? "Home opens the guide over a game and does what Start does otherwise. Hold Home, or choose Desktop in the guide, to switch between Game Mode and your desktop."
                          : "Home switches between Game Mode and your desktop, as before the guide."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: Preferences.barWidgetAvailable
                    Text {
                        Layout.fillWidth: true
                        text: "OMARCHY BAR WIDGET"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "barWidgetEnabledButton"
                        compact: true
                        text: Preferences.barWidgetEnabled ? "ON" : "OFF"
                        onClicked: Preferences.barWidgetEnabled = !Preferences.barWidgetEnabled
                    }
                }
                Text {
                    objectName: "barWidgetStatus"
                    Layout.fillWidth: true
                    visible: Preferences.barWidgetAvailable
                    text: Preferences.barWidgetEnabled
                          ? "Enabled on your Omarchy top bar. Click the gamepad icon for recent games, Game Mode, and active-game controls; expands with the game name while playing."
                          : "Add an Omakade menu to your Omarchy top bar for quick-launching recent games, entering Game Mode, and controlling active games."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    Text {
                        Layout.fillWidth: true
                        text: "IN-GAME ASK (\"WHAT NOW?\")"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "askEnabledButton"
                        compact: true
                        text: Preferences.ask ? "ON" : "OFF"
                        onClicked: {
                            Preferences.ask = !Preferences.ask
                            if (Preferences.ask && !!SessionRecorderStatus && !SessionRecorderStatus.recorderRunning)
                                SessionRecorderStatus.startService()
                        }
                    }
                }
                Text {
                    objectName: "askStatus"
                    Layout.fillWidth: true
                    textFormat: Text.PlainText
                    text: (Preferences.askAgentSupported
                           ? "Uses " + Preferences.askAgentName + " under your own account"
                             + (Preferences.askAgentCanLookUp ? ", with optional web lookup." : ".")
                           : Preferences.askAgentName !== ""
                             ? "Default Omarchy agent (" + Preferences.askAgentName + ") is not supported yet. Choose Claude Code or Codex in Omarchy Setup > Defaults > Agent."
                             : "Choose Claude Code or Codex in Omarchy Setup > Defaults > Agent to enable Ask.")
                          + " Sends a screenshot of your verified game window, its title, unlocked achievements, playtime, typed follow-up questions, and recent Ask turns to your agent's provider under your own account when you ask; personal notes and window titles are not sent, local file and shell access stay off, and screenshots are deleted automatically. Up to 20 recent Ask exchanges per game are saved locally so you can pick up where you left off; Clear removes a game's history and turning Ask off deletes all saved Ask history."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    objectName: "askRequirement"
                    Layout.fillWidth: true
                    visible: Preferences.ask && !!SessionRecorderStatus && !SessionRecorderStatus.recorderRunning
                    spacing: 12
                    Text {
                        Layout.fillWidth: true
                        text: SessionRecorderStatus && SessionRecorderStatus.serviceError !== ""
                              ? SessionRecorderStatus.serviceError
                              : "Omakade's background service is off."
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                        wrapMode: Text.Wrap
                    }
                    GlassButton {
                        objectName: "askStartServiceButton"
                        compact: true
                        primary: true
                        enabled: !!SessionRecorderStatus && !SessionRecorderStatus.serviceBusy
                        text: SessionRecorderStatus && SessionRecorderStatus.serviceBusy ? "STARTING..." : "START SERVICE"
                        onClicked: SessionRecorderStatus.startService()
                    }
                }
                Text {
                    objectName: "gameModeStatus"
                    Layout.fillWidth: true
                    visible: text !== ""
                    text: settingsOverlay.gameModeLiveGames > 0
                          ? "A game is still running. Use Game Mode controls to return to your desktop or stop the game."
                          : GameMode.statusText
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    GlassButton {
                        id: gameModeButton
                        objectName: "gameModeButton"
                        compact: true
                        enabled: !GameMode.busy
                        text: GameMode.parked ? "RESUME GAME MODE" : !GameMode.hasSession ? "START GAME MODE"
                              : "GAME MODE CONTROLS"
                        onClicked: {
                            host.diagnosticsOpen = false
                            if (GameMode.active) host.openGameModeControls()
                            else GameMode.enter()
                        }
                    }
                    GlassButton {
                        objectName: "gameModeEndSessionButton"
                        compact: true
                        visible: GameMode.parked
                        enabled: !GameMode.busy
                        text: "GAME MODE CONTROLS"
                        onClicked: host.openGameModeControls()
                    }
                    GlassButton {
                        objectName: "gameModeStopGamesButton"
                        compact: true
                        visible: settingsOverlay.gameModeLiveGames > 0
                        text: "STOP GAMES"
                        onClicked: {
                            host.diagnosticsOpen = false
                            host.openStopAll()
                        }
                    }
                }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 14
                    objectName: "appearanceSettings"
                    visible: settingsOverlay.section === 5
                CoverSizeControl { Layout.fillWidth: true; uiScale: settingsPanel.uiScale }
                CoverSizeControl { Layout.fillWidth: true; couch: true; uiScale: settingsPanel.uiScale }
                RowLayout {
                    Layout.fillWidth: true
                    Text { text: "CONSOLE VIEW"; color: Theme.foreground; font.family: Theme.fontFamily; font.pixelSize: UiMetrics.label * settingsPanel.uiScale; Layout.fillWidth: true }
                    GlassButton { compact: true; text: Preferences.expandConsoles ? "GAMES" : "CONSOLES"; onClicked: Preferences.expandConsoles = !Preferences.expandConsoles }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 8 * settingsPanel.uiScale
                    Text {
                        text: "MOTION"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                        Layout.fillWidth: true
                    }
                    // Wraps, so the choices fit a narrow window at a large text size.
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8 * settingsPanel.uiScale
                        Repeater {
                            model: ["system", "reduced", "full"]
                            GlassButton {
                                required property string modelData
                                objectName: "motion_" + modelData
                                compact: true
                                text: modelData === "system"
                                      ? "SYSTEM (" + (Preferences.systemReducedMotion ? "REDUCED" : "FULL") + ")"
                                      : modelData.toUpperCase()
                                Accessible.name: "Motion: " + text.toLowerCase()
                                selectable: true
                                selected: Preferences.motionPreference === modelData
                                onClicked: Preferences.motionPreference = modelData
                            }
                        }
                    }
                }
                ColumnLayout {
                    objectName: "textSizeSetting"
                    Layout.fillWidth: true
                    spacing: 8 * settingsPanel.uiScale
                    Text {
                        Layout.fillWidth: true
                        text: "TEXT SIZE"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    Text {
                        Layout.fillWidth: true
                        text: "Sizes text and buttons on the desktop. System follows the desktop's text scaling. Game Mode sizes its text to the display instead."
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                        wrapMode: Text.Wrap
                    }
                    Flow {
                        Layout.fillWidth: true
                        spacing: 8 * settingsPanel.uiScale
                        Repeater {
                            // 0 follows the system.
                            model: {
                                const sizes = [0]
                                for (const size of Preferences.textSizes) sizes.push(size)
                                return sizes
                            }
                            GlassButton {
                                required property int modelData
                                objectName: "textSize_" + (modelData === 0 ? "system" : modelData)
                                compact: true
                                text: modelData === 0 ? "SYSTEM (" + Preferences.systemTextSize + "%)"
                                                      : modelData + "%"
                                Accessible.name: modelData === 0
                                                 ? "Text size: system, " + Preferences.systemTextSize + " percent"
                                                 : "Text size: " + modelData + " percent"
                                selectable: true
                                selected: Preferences.textSizePreference === modelData
                                onClicked: Preferences.textSizePreference = modelData
                            }
                        }
                    }
                }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 14
                    visible: settingsOverlay.section === 6
                Text {
                    text: "STREAM WITH SUNSHINE AND MOONLIGHT"
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    font.weight: Font.DemiBold
                }
                Text {
                    Layout.fillWidth: true
                    text: Sunshine ? Sunshine.statusText : "Sunshine export is unavailable in demo mode."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "Moonlight shows Sunshine's app list. Omakade can add itself next to Steam Big Picture and one app per installed game with its cover. Sunshine reads the list when it starts, so restart it after changes."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    enabled: Sunshine !== null && Sunshine.detected
                    Text {
                        Layout.fillWidth: true
                        text: "OMAKADE IN MOONLIGHT"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "sunshineOmakadeButton"
                        compact: true
                        text: Preferences.sunshineOmakadeApp ? "ENABLED" : "DISABLED"
                        onClicked: Preferences.sunshineOmakadeApp = !Preferences.sunshineOmakadeApp
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    enabled: Sunshine !== null && Sunshine.detected
                    Text {
                        Layout.fillWidth: true
                        text: Sunshine && Sunshine.exportedGames > 0
                              ? "ONE APP PER INSTALLED GAME · " + Sunshine.exportedGames + " EXPORTED"
                              : "ONE APP PER INSTALLED GAME"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "sunshineGamesButton"
                        compact: true
                        text: Preferences.sunshineGameApps ? "ENABLED" : "DISABLED"
                        onClicked: Preferences.sunshineGameApps = !Preferences.sunshineGameApps
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: Sunshine !== null && Sunshine.detected
                    GlassButton {
                        objectName: "sunshineUpdateButton"
                        compact: true
                        text: "UPDATE APP LIST"
                        enabled: Sunshine && !Sunshine.busy
                        onClicked: Sunshine.sync()
                    }
                    GlassButton {
                        compact: true
                        visible: Sunshine && Sunshine.restartNeeded && !Sunshine.streaming
                        enabled: Sunshine && !Sunshine.busy
                        text: "RESTART SUNSHINE"
                        onClicked: Sunshine.restartSunshine()
                    }
                }

                }
                ColumnLayout {
                    objectName: "highlightSettings"
                    Layout.fillWidth: true
                    spacing: 14
                    visible: settingsOverlay.section === 8
                Text {
                    text: "HIGHLIGHTS"
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    font.weight: Font.DemiBold
                }
                Text {
                    Layout.fillWidth: true
                    text: "Keep the last moments of a game ready to save. While a game is in view, Omakade keeps a short recording of its display in memory and writes a clip only when you ask for one or unlock an achievement."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Flow {
                    Layout.fillWidth: true
                    spacing: 8
                    GlassButton {
                        objectName: "highlightsToggle"
                        compact: true
                        enabled: Preferences.highlightRecorderInstalled || Preferences.highlights
                        text: "HIGHLIGHTS: " + (Preferences.highlights ? "ON" : "OFF")
                        selectable: true
                        selected: Preferences.highlights
                        onClicked: {
                            Preferences.highlights = !Preferences.highlights
                            if (Preferences.highlights && !!SessionRecorderStatus && !SessionRecorderStatus.recorderRunning)
                                SessionRecorderStatus.startService()
                        }
                    }
                    GlassButton {
                        objectName: "highlightAchievementsToggle"
                        compact: true
                        visible: Preferences.highlights
                        text: "STEAM ACHIEVEMENT CLIPS: " + (Preferences.highlightAchievements ? "ON" : "OFF")
                        selectable: true
                        selected: Preferences.highlightAchievements
                        onClicked: Preferences.highlightAchievements = !Preferences.highlightAchievements
                    }
                    GlassButton {
                        objectName: "openClipsFolder"
                        compact: true
                        text: "OPEN CLIPS FOLDER"
                        onClicked: HighlightClips.openFolder()
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: Preferences.highlights
                    Text {
                        Layout.fillWidth: true
                        text: "CLIP LENGTH"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    Repeater {
                        model: Preferences.highlightLengths
                        GlassButton {
                            required property int modelData
                            objectName: "highlightLength" + modelData
                            compact: true
                            text: modelData + " S"
                            selectable: true
                            selected: Preferences.highlightSeconds === modelData
                            onClicked: Preferences.highlightSeconds = modelData
                        }
                    }
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: ClipShortcut.available
                    Text {
                        Layout.fillWidth: true
                        text: "KEYBOARD SHORTCUT"
                        color: Theme.foreground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "clipShortcutButton"
                        compact: true
                        visible: ClipShortcut.bound || ClipShortcut.takenBy === ""
                        enabled: !ClipShortcut.busy
                        text: (ClipShortcut.bound ? "REMOVE " : "ADD ") + ClipShortcut.keyLabel.toUpperCase()
                        onClicked: ClipShortcut.bound ? ClipShortcut.remove() : ClipShortcut.add()
                    }
                }
                Text {
                    objectName: "clipShortcutStatus"
                    Layout.fillWidth: true
                    visible: ClipShortcut.available
                    text: ClipShortcut.statusText !== "" ? ClipShortcut.statusText
                          : ClipShortcut.bound
                            ? ClipShortcut.keyLabel + " saves a clip of the game in view."
                          : ClipShortcut.takenBy !== ""
                            ? ClipShortcut.keyLabel + " is already used for " + ClipShortcut.takenBy
                              + ". Bind another key to omakade --clip in ~/.config/hypr/bindings.lua."
                            : "Omarchy leaves " + ClipShortcut.keyLabel
                              + " free. Adding it writes one line to ~/.config/hypr/bindings.lua."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Text {
                    objectName: "highlightRequirement"
                    Layout.fillWidth: true
                    visible: !Preferences.highlightRecorderInstalled
                    text: "Highlights need gpu-screen-recorder. Install it with: sudo pacman -S gpu-screen-recorder"
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: Preferences.highlightRecorderInstalled && Preferences.highlights
                             && !!SessionRecorderStatus && !SessionRecorderStatus.recorderRunning
                    spacing: 12
                    Text {
                        Layout.fillWidth: true
                        text: SessionRecorderStatus && SessionRecorderStatus.serviceError !== ""
                              ? SessionRecorderStatus.serviceError
                              : "Omakade's background service is off."
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                        wrapMode: Text.Wrap
                    }
                    GlassButton {
                        objectName: "highlightsStartServiceButton"
                        compact: true
                        primary: true
                        enabled: !!SessionRecorderStatus && !SessionRecorderStatus.serviceBusy
                        text: SessionRecorderStatus && SessionRecorderStatus.serviceBusy ? "STARTING..." : "START SERVICE"
                        onClicked: SessionRecorderStatus.startService()
                    }
                }
                Text {
                    Layout.fillWidth: true
                    text: "Save a clip from the Clip tile in the in-game guide, with the keyboard shortcut, or with the Share button on an Xbox controller or the Capture button on a Nintendo controller while the controller Home button is on in Controls. A clip ends where the game was when you asked, even from the guide. Steam achievement clips end a few seconds after the unlock and are named after it. Clips are saved in " + Preferences.highlightFolder + ", one folder per game, and listed on each game's page."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                Text {
                    Layout.fillWidth: true
                    text: "The recording is of the display the game is on, including anything shown over it, with the sound your computer plays. It stays in memory and on this computer, and nothing is kept until a clip is saved."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                    wrapMode: Text.Wrap
                }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 14
                    visible: settingsOverlay.section === 7
                Repeater {
                    model: [
                        { label: "LIBRARY", value: Counts.text(settingsOverlay.libraryCount, "visible game") },
                        { label: "LOCAL ARTWORK", value: SteamLibrary ? Counts.text(SteamLibrary.artworkCount, "cover") : "Procedural demo art" },
                        { label: "CONTROLLER", value: Controller.connected ? Controller.name : "Not connected" },
                        { label: "DATABASE", value: SteamLibrary ? SteamLibrary.databasePath : "Not used in demo mode" },
                        { label: "ACHIEVEMENT ART", value: (Achievements.cacheBytes / 1048576).toFixed(1) + " MB / " + Preferences.artworkCacheLimitMb + " MB" },
                        { label: "VERSION", value: AppVersion }
                    ]
                    RowLayout {
                        required property var modelData
                        Layout.fillWidth: true
                        Text {
                            Layout.preferredWidth: 130
                            text: modelData.label
                            color: Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                        }
                        Text {
                            Layout.fillWidth: true
                            text: modelData.value
                            color: Theme.foreground
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.label * settingsPanel.uiScale
                            elide: Text.ElideMiddle
                        }
                    }
                }                RowLayout {
                    Layout.topMargin: 8
                    spacing: 8
                    GlassButton {
                        compact: true
                        text: "PROJECT"
                        onClicked: Qt.openUrlExternally("https://github.com/btsouth/omakade")
                    }
                    GlassButton {
                        compact: true
                        text: "REPORT ISSUE"
                        onClicked: Qt.openUrlExternally("https://github.com/btsouth/omakade/issues/new/choose")
                    }
                    Item { Layout.fillWidth: true }
                }
                }
                ColumnLayout {
                    objectName: "backupStorageSettings"
                    Layout.fillWidth: true
                    spacing: 14
                    visible: settingsOverlay.section === 4
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                        text: "SAVE PROTECTION"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.section * settingsPanel.uiScale
                        font.weight: Font.DemiBold
                    }
                    Text {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        text: "Keeps previous in-game saves before emulator launches. Restore from Manage Game > Save Backups. Shared memory-card restores also affect other games on that card. Save states and cloud sync are not included."
                        color: Theme.mutedText; font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.body * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "saveProtectionSettingsButton"
                        compact: true
                        text: "SAVE PROTECTION: " + (Preferences.protectRetroArchSaves ? "ON" : "OFF")
                        selectable: true
                        selected: Preferences.protectRetroArchSaves
                        onClicked: Preferences.protectRetroArchSaves = !Preferences.protectRetroArchSaves
                    }
                    SaveProtectionPanel {
                        Layout.fillWidth: true
                        host: settingsOverlay.host
                        uiScale: settingsPanel.uiScale
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                        text: "CROSS-MACHINE SAVE SYNC"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.section * settingsPanel.uiScale
                        font.weight: Font.DemiBold
                    }
                    Text {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        text: "Syncs emulator saves to a shared folder (Syncthing, NAS, or cloud-mounted directory) using 3-way SHA-256 verification and automatic pre-restore backups. Shared memory cards are refused automatically unless opted in. Conflicts never overwrite silently."
                        color: Theme.mutedText; font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.body * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "saveSyncEnabledButton"
                        compact: true
                        text: "SAVE SYNC: " + (Preferences.saveSyncEnabled ? "ON" : "OFF")
                        selectable: true
                        selected: Preferences.saveSyncEnabled
                        onClicked: Preferences.saveSyncEnabled = !Preferences.saveSyncEnabled
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        TextField {
                            id: saveSyncFolderField
                            objectName: "saveSyncFolderField"
                            property bool controllerNavigation: host.couchMode || (Controller !== null && Controller.driving)
                            Layout.fillWidth: true
                            placeholderText: "/path/to/shared/omakade-saves"
                            Accessible.name: "Save sync folder path"
                            text: Preferences.saveSyncFolder
                            color: Theme.foreground
                            placeholderTextColor: Theme.mutedText
                            font.family: Theme.fontFamily
                            selectByMouse: true
                            background: Rectangle {
                                radius: Math.max(5, Theme.cornerRadius)
                                color: Qt.alpha(Theme.foreground, 0.045)
                                border.color: saveSyncFolderField.activeFocus
                                              ? Theme.accent
                                              : Qt.alpha(Theme.foreground, 0.15)
                            }
                            function acceptInput(event) {
                                if (TextEntry.keyboardNeeded) {
                                    host.handleCouchTextEntry(event, saveSyncFolderField, "SAVE SYNC FOLDER", false, placeholderText)
                                } else {
                                    Preferences.saveSyncFolder = saveSyncFolderField.text
                                }
                            }
                            function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                            Keys.onReturnPressed: event => acceptInput(event)
                            Keys.onEnterPressed: event => acceptInput(event)
                        }
                        GlassButton {
                            objectName: "saveSyncFolderSaveButton"
                            compact: true
                            text: "SAVE"
                            onClicked: Preferences.saveSyncFolder = saveSyncFolderField.text
                        }
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                        text: "BACKUP & RESTORE"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.section * settingsPanel.uiScale
                        font.weight: Font.DemiBold
                    }
                    Text {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        text: "Omakade backup archives contain organization and preferences, not emulator saves. Save protection keeps separate local copies."
                        color: Theme.mutedText; font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.body * settingsPanel.uiScale
                    }
                    GlassButton {
                        objectName: "backupSettingsButton"
                        compact: true
                        text: "BACKUP & RESTORE"
                        enabled: Backups.available
                        onClicked: host.openBackupEditor()
                    }
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 8
                    Text {
                        text: "DOWNLOADED ARTWORK"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.section * settingsPanel.uiScale
                        font.weight: Font.DemiBold
                    }
                    Text {
                        Layout.fillWidth: true; wrapMode: Text.Wrap
                        text: "Clearing downloaded artwork does not remove game files."
                        color: Theme.mutedText; font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.body * settingsPanel.uiScale
                    }
                    Flow { Layout.fillWidth: true; spacing: 8
                        GlassButton { compact: true; text: "CLEAR DOWNLOADED PORTRAITS"; enabled: Metadata && !Metadata.busy; onClicked: Metadata.clearPortraitCache() }
                        GlassButton {
                            Layout.fillWidth: true
                            compact: true
                            text: "CACHE -"
                            onClicked: Preferences.artworkCacheLimitMb -= 128
                        }                    GlassButton {
                            Layout.fillWidth: true
                            compact: true
                            text: "CACHE +"
                            onClicked: Preferences.artworkCacheLimitMb += 128
                        }                    GlassButton {
                            Layout.fillWidth: true
                            compact: true
                            text: "CLEAR ACHIEVEMENT ART"
                            onClicked: Achievements.clearCache()
                        }                }
                }

                }
            }
            }

            Text {
                visible: host.couchMode
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.left: parent.left
                anchors.leftMargin: 24
                anchors.rightMargin: 24
                wrapMode: Text.Wrap
                horizontalAlignment: Text.AlignRight
                anchors.bottomMargin: 24
                text: Controller.primaryGlyph + "  SELECT     "
                      + Controller.backGlyph + (settingsOverlay.sourceDetail || settingsOverlay.connection >= 0 ? "  BACK" : "  CLOSE")
                color: Theme.mutedText
                font.family: Theme.fontFamily
                font.pixelSize: UiMetrics.supporting * settingsPanel.uiScale
                font.weight: Font.DemiBold
            }
        }
    }
