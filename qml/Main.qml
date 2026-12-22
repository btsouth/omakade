import QtQuick
import QtQuick.Controls
import QtQuick.Dialogs
import QtQuick.Layouts
import "components"
import "components/Counts.js" as Counts
import "components/UserDates.js" as UserDates
import "screens"

ApplicationWindow {
    id: root

    property var activeActionMenu: null
    // The dropdown whose popup is open; set by ThemedComboBox so pad commands need no tree walk.
    property Item controllerCombo: null
    property bool randomSelection: false
    property bool backupEditorOpen: false
    property bool bulkOrganizationOpen: false
    property bool homeOpen: false
    property bool statsOpen: false
    property var homeLibraryState: null
    property string homeReturnIdentity: ""
    property string homeReturnAction: ""
    property bool savedFiltersOpen: false
    property bool artworkEditorOpen: false
    property bool repairOpen: false
    property bool repairSession: false
    property bool manualEditorOpen: false
    property bool detailOpen: false
    property var selectedGame: ({})
    // The game a launch hold is starting, with the artwork its Starting screen shows.
    property var launchingGame: LaunchingPreview && LaunchingPreview.title ? LaunchingPreview : ({})
    property var selectedInstallation: ({})
    property var selectedInstallations: []
    property var linkResults: []
    property int selectedIndex: -1
    property bool smokeReady: false
    function chooseRomFolder() { romFolderDialog.open() }
    function openGogFolderDialog() { gogFolderDialog.open() }
    property string pendingSaveWarning: ""
    Connections {
        target: SaveBackups
        function onWarning(message) {
            root.pendingSaveWarning = message
            // A save warning keeps Omakade open after the launch, so its log is kept.
            Launcher.setKeepLaunchLogs(true)
        }
    }

    Connections {
        target: Metadata
        function onEntryChanged(key) {
            if (root.detailOpen && root.selectedGame.metadataKey === key)
                root.refreshSelected(root.selectedGame.source, root.selectedGame.runner || "", root.selectedGame.appId)
        }
    }
    Connections {
        target: SessionRecorderStatus
        function onTotalsChanged() {
            if (!root.detailOpen) return
            const chosen = root.launchIdentity(root.selectedInstallation)
            if (root.refreshSelected(root.selectedGame.source, root.selectedGame.runner || "", root.selectedGame.appId)) {
                for (const installation of root.selectedInstallations)
                    if (root.launchIdentity(installation) === chosen) root.selectedInstallation = installation
            }
        }
    }
    property bool diagnosticsOpen: false
    property bool linkDialogOpen: false
    property bool collectionDeleteOpen: false
    // The organize filters open a picker list instead of cycling through every value.
    property bool filterPickerOpen: false
    property bool couchTextEntryOpen: false
    readonly property Item couchTextEntryKeyboard: couchTextEntryLoader.item
    property var couchTextEntryTarget: null
    property string couchTextEntryTitle: "ENTER TEXT"
    property bool couchTextEntryPassword: false
    property string couchTextEntryPlaceholder: "Start typing"
    property string filterPickerKind: ""
    property var filterPickerValues: []
    property string pendingCollectionDelete: ""
    property bool couchMode: CouchModeRequested
    property int romFolderSystemIndex: 0
    readonly property var romFolderSystems: [
        { id: "snes", name: "Super Nintendo" },
        { id: "nes", name: "NES" },
        { id: "genesis", name: "Sega Genesis" },
        { id: "gb", name: "Game Boy" },
        { id: "gbc", name: "Game Boy Color" },
        { id: "gba", name: "Game Boy Advance" },
        { id: "ds", name: "Nintendo DS" },
        { id: "ps3", name: "PlayStation 3" },
        { id: "psp", name: "PlayStation Portable" },
        { id: "n64", name: "Nintendo 64" },
        { id: "psx", name: "PlayStation" }
    ]
    property int desktopVisibility: Window.Windowed
    property int pendingStartupScans: 0
    readonly property bool libraryScanning: root.pendingStartupScans > 0
                                            || (SteamLibrary ? SteamLibrary.scanning : false)
                                            || (LutrisLibrary ? LutrisLibrary.scanning : false)
                                            || (HeroicLibrary ? HeroicLibrary.scanning : false)
                                            || (FaugusLibrary ? FaugusLibrary.scanning : false)
                                            || (RetroArchLibrary ? RetroArchLibrary.scanning : false)
                                            || (Pcsx2Library ? Pcsx2Library.scanning : false)
                                            || (Rpcs3Library ? Rpcs3Library.scanning : false)
                                            || (PpssppLibrary ? PpssppLibrary.scanning : false)
                                            || (RyujinxLibrary ? RyujinxLibrary.scanning : false)
                                            || (Shadps4Library ? Shadps4Library.scanning : false)
                                            || (CemuLibrary ? CemuLibrary.scanning : false)
                                            || (MelondsLibrary ? MelondsLibrary.scanning : false)
                                            || (DolphinLibrary ? DolphinLibrary.scanning : false)
                                            || (XeniaLibrary ? XeniaLibrary.scanning : false)
                                            || (LichiiLibrary ? LichiiLibrary.scanning : false)
                                            || (KytyLibrary ? KytyLibrary.scanning : false)
                                            || (NativePortLibrary ? NativePortLibrary.scanning : false)
                                            || (GameVibesLibrary ? GameVibesLibrary.scanning : false)
                                            || (MinecraftLibrary ? MinecraftLibrary.scanning : false)
                                            || (GeForceNowLibrary ? GeForceNowLibrary.scanning : false)
                                            || (XboxCloudLibrary ? XboxCloudLibrary.scanning : false)
                                            || (BottlesLibrary ? BottlesLibrary.scanning : false)
                                            || (ItchLibrary ? ItchLibrary.scanning : false)
                                            || (ScummvmLibrary ? ScummvmLibrary.scanning : false)
                                            || (BattleNetLibrary ? BattleNetLibrary.scanning : false)
                                            || (XodusLibrary ? XodusLibrary.scanning : false)
                                            || (EpicLibrary ? EpicLibrary.scanning : false)
    readonly property int ownedGameCount: SteamAccount
                                          ? SteamAccount.ownedGameCount
                                          : OwnedGameCountOverride
    readonly property var activeLibraryFilters: {
        const result = []
        for (const field of [
            {key: "completionFilter", label: "Status"}, {key: "collectionFilter", label: "Collection"},
            {key: "tagFilter", label: "Tag"}, {key: "genreFilter", label: "Genre"},
            {key: "decadeFilter", label: "Decade"}, {key: "platformFilter", label: "Platform"}]) {
            const value = Library[field.key]
            if (value) result.push({key: field.key, label: field.label + ": " + value, empty: ""})
        }
        if (Library.reviewFilter) result.push({key: "reviewFilter", label: reviewFilterLabel(Library.reviewFilter), empty: ""})
        if (Library.mode === 3) result.push({key: "mode", label: "Hidden games", empty: 0})
        if (Library.availability !== 0) result.push({key: "availability", label: Library.availability === 1 ? "All owned games" : "Ready to install", empty: 0})
        return result
    }
    readonly property var visibleLibraryFilters: {
        const result = []
        if (Library.searchText) result.push({key: "searchText", label: "Search: " + Library.searchText})
        // The whole emulator group reads as one Emulated chip instead of one chip per emulator.
        const emulators = Library.emulatorSources
        const emulated = emulators.every(source => Library.sourceFilters.indexOf(source) >= 0)
        if (emulated) result.push({key: "sourceFilters", label: "Source: Emulated", sources: emulators})
        for (const source of Library.sourceFilters) {
            if (!emulated || emulators.indexOf(source) < 0)
                result.push({key: "sourceFilters", label: "Source: " + source, sources: [source]})
        }
        return result.concat(root.activeLibraryFilters)
    }
    // Sources with games in the library. The picker lists only these, and Settings > Sources
    // still shows every source. Demo and test libraries have no scanner objects, so there
    // the picker keeps every enabled source.
    readonly property var listedSources: Library.librarySources
    readonly property var sourceRegistry: ({
        "": { label: "ALL SOURCES", value: "" },
        "Emulated": { label: "EMULATED", value: "Emulated", enabled: () => true, scanner: SteamLibrary },
        "Steam": { label: "STEAM", value: "Steam", enabled: () => Preferences.steamEnabled, scanner: SteamLibrary },
        "Battle.net": { label: "BATTLE.NET", value: "Battle.net", enabled: () => Preferences.battleNetEnabled, scanner: BattleNetLibrary },
        "Xodus Nexus": { label: "XODUS NEXUS", value: "Xodus Nexus",
          enabled: () => Preferences.xodusEnabled && XodusLibrary && XodusLibrary.xodusDetected,
          scanEnabled: () => Preferences.xodusEnabled, scanner: XodusLibrary },
        "Epic Games": { label: "EPIC GAMES", value: "Epic Games", enabled: () => Preferences.epicEnabled, scanner: EpicLibrary },
        "Lutris": { label: "LUTRIS", value: "Lutris", enabled: () => Preferences.lutrisEnabled, scanner: LutrisLibrary },
        "Heroic": { label: "HEROIC", value: "Heroic", enabled: () => Preferences.heroicEnabled,
          scanEnabled: () => Preferences.heroicEnabled || Preferences.gogEnabled, scanner: HeroicLibrary },
        "GOG": { label: "GOG", value: "GOG", enabled: () => Preferences.gogEnabled, scanner: HeroicLibrary },
        "Faugus": { label: "FAUGUS", value: "Faugus", enabled: () => Preferences.faugusEnabled, scanner: FaugusLibrary },
        "RomM": { label: "ROMM", value: "RomM", enabled: () => Preferences.rommEnabled, scanner: RommLibrary },
        "RetroArch": { label: "RETROARCH", value: "RetroArch", enabled: () => Preferences.retroArchEnabled, scanner: RetroArchLibrary },
        "PCSX2": { label: "PCSX2", value: "PCSX2", enabled: () => Preferences.pcsx2Enabled, scanner: Pcsx2Library },
        "RPCS3": { label: "RPCS3", value: "RPCS3", enabled: () => Preferences.rpcs3Enabled, scanner: Rpcs3Library },
        "PPSSPP": { label: "PPSSPP", value: "PPSSPP", enabled: () => Preferences.ppssppEnabled, scanner: PpssppLibrary },
        "Ryujinx": { label: "RYUJINX", value: "Ryujinx", enabled: () => Preferences.ryujinxEnabled, scanner: RyujinxLibrary },
        "shadPS4": { label: "SHADPS4", value: "shadPS4", enabled: () => Preferences.shadps4Enabled, scanner: Shadps4Library },
        "Cemu": { label: "CEMU", value: "Cemu", enabled: () => Preferences.cemuEnabled, scanner: CemuLibrary },
        "melonDS": { label: "MELONDS", value: "melonDS", enabled: () => Preferences.melondsEnabled, scanner: MelondsLibrary },
        "Xenia": { label: "XENIA", value: "Xenia", enabled: () => Preferences.xeniaEnabled, scanner: XeniaLibrary },
        "Lichii": { label: "LICHII", value: "Lichii", enabled: () => Preferences.lichiiEnabled, scanner: LichiiLibrary },
        "Kyty": { label: "KYTY", value: "Kyty", enabled: () => Preferences.kytyEnabled, scanner: KytyLibrary },
        "Ports": { label: "PORTS", value: "Ports", enabled: () => Preferences.nativePortsEnabled, scanner: NativePortLibrary },
        "Game Vibes": { label: "GAME VIBES", value: "Game Vibes", enabled: () => Preferences.gameVibesEnabled, scanner: GameVibesLibrary },
        "Minecraft": { label: "MINECRAFT", value: "Minecraft", enabled: () => Preferences.minecraftEnabled, scanner: MinecraftLibrary },
        "GeForce NOW": { label: "GEFORCE NOW", value: "GeForce NOW", enabled: () => Preferences.geforceNowEnabled, scanner: GeForceNowLibrary },
        "Xbox Cloud Gaming": { label: "XBOX CLOUD", value: "Xbox Cloud Gaming", enabled: () => Preferences.xboxCloudEnabled, scanner: XboxCloudLibrary },
        "Bottles": { label: "BOTTLES", value: "Bottles", enabled: () => Preferences.bottlesEnabled, scanner: BottlesLibrary },
        "Itch.io": { label: "ITCH.IO", value: "Itch.io", enabled: () => Preferences.itchEnabled, scanner: ItchLibrary },
        "ScummVM": { label: "SCUMMVM", value: "ScummVM", enabled: () => Preferences.scummvmEnabled, scanner: ScummvmLibrary },
        "Dolphin": { label: "DOLPHIN", value: "Dolphin", enabled: () => Preferences.dolphinEnabled, scanner: DolphinLibrary },
        // Manual games always have a model, so this matches the desktop button directly.
        "Manual": { label: "MANUAL", value: "Manual", enabled: () => !!ManualLibrary && ManualLibrary.count > 0 }
    })

    function sourceListed(source) {
        const entry = root.sourceRegistry[source]
        return entry.enabled() && (!entry.scanner || root.listedSources.indexOf(source) >= 0)
    }
    function clearContextFilters() {
        if (Library.mode === 3) Library.mode = 0
        Library.completionFilter = ""; Library.collectionFilter = ""; Library.tagFilter = ""
        Library.genreFilter = ""; Library.decadeFilter = ""; Library.platformFilter = ""; Library.reviewFilter = ""
        Library.availability = 0
    }

    function isWithin(item, container) {
        while (item) {
            if (item === container) {
                return true
            }
            item = item.parent
        }
        return false
    }

    property bool returnToFilters: false
    function openFilterPicker(kind, values) {
        returnToFilters = libraryFilters.opened
        if (libraryFilters.opened) libraryFilters.close()
        filterPickerKind = kind
        filterPickerValues = values
        filterPickerOpen = true
    }

    function reviewFilterLabel(value) {
        return value === "identification" ? "Needs identification"
             : value === "artwork" ? "Missing artwork"
             : value === "either" ? "Needs identification or artwork"
             : value === "unavailable" ? "Unavailable"
             : value === "missing-file" ? "Game file moved or missing"
             : value === "missing-storage" ? "Drive or folder disconnected"
             : value === "runtime" ? "Emulator or core unavailable"
             : value === "source-error" ? "Source scan failed"
             : value === "duplicates" ? "Duplicate suggestions" : "Any review status"
    }

    function filterPickerCurrent() {
        return filterPickerKind === "status" ? Library.completionFilter
             : filterPickerKind === "collection" ? Library.collectionFilter
             : filterPickerKind === "genre" ? Library.genreFilter
             : filterPickerKind === "decade" ? Library.decadeFilter
             : filterPickerKind === "platform" ? Library.platformFilter
             : filterPickerKind === "review" ? Library.reviewFilter
             : Library.tagFilter
    }

    function applyFilterPick(value) {
        if (filterPickerKind === "status") {
            Library.completionFilter = value
        } else if (filterPickerKind === "collection") {
            Library.collectionFilter = value
        } else if (filterPickerKind === "genre") {
            Library.genreFilter = value
        } else if (filterPickerKind === "decade") {
            Library.decadeFilter = value
        } else if (filterPickerKind === "review") {
            Library.reviewFilter = value
        } else if (filterPickerKind === "platform") {
            Library.platformFilter = value
        } else {
            Library.tagFilter = value
        }
        libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
        filterPickerOpen = false
    }

    function navigationContainer() {
        if (activeActionMenu && activeActionMenu.opened) return activeActionMenu.contentItem
        if (coverSizePopup.opened) return coverSizePopup.contentItem
        if (couchTextEntryOpen) {
            return null
        }
        if (backupEditorOpen) return backupEditor
        if (bulkOrganizationOpen) return bulkOrganizationEditor
        if (savedFiltersOpen) return savedFiltersEditor
        if (artworkEditorOpen) return artworkEditor
        if (repairOpen) return repairPanel.relocationOpen ? repairPanel.relocationNavigationItem : repairPanel
        if (manualEditorOpen) return manualEditor
        if (GamingSetup && GamingSetup.panelOpen) return gamingSetupPanel
        if (filterPickerOpen) {
            return filterPickerOverlay
        }
        if (collectionDeleteOpen) {
            return collectionDeleteOverlay
        }
        if (linkDialogOpen) {
            return linkDialogOverlay
        }
        if (diagnosticsOpen) {
            return settingsOverlay
        }
        if (detailOpen && detailsLoader.item) {
            return detailsLoader.item
        }
        if (homeOpen) return homeScreen
        if (statsOpen) {
            const stats = statsLoader.item
            // While the card preview is open it owns the focus: without this, Tab walks out of it
            // onto the controls behind its scrim, which then take the keypress.
            if (stats && stats.cardPreviewOpen) return stats.cardPreviewItem
            return stats
        }
        return null
    }

    // Pad commands choose one surface and one control. They never enter Qt's key path.
    function controllerCommand(action) {
        if (!Controller.inputEnabled || (!root.active && !gameModeOverlay.active)) return
        const overlay = gameModeOverlay.visible
        const focused = overlay ? gameModeOverlay.activeFocusItem : root.activeFocusItem
        if (!overlay && launchingScreen.visible) {
            // While a game starts, the pad only moves through the held windows.
            if (action === "back") LaunchHold.cancel()
            else if (action === "accept") {
                if (!focused || !root.isWithin(focused, launchingScreen)) launchingScreen.focusFirst()
                else if (typeof focused.clicked === "function") focused.clicked()
            } else if (typeof action === "number") launchingScreen.navigate(action)
            return
        }
        if (action === "back") {
            if (overlay) {
                if (overlayHost.activeActionMenu) overlayHost.activeActionMenu.close()
                else root.hideGameModeOverlay()
            } else {
                const combo = root.openControllerCombo()
                if (combo) combo.popup.close()
                else root.goBack()
            }
            return
        }
        if (action === "accept") {
            const combo = !overlay ? root.openControllerCombo() : null
            if (combo) { combo.controllerAccept(); return }
            for (let control = focused; control; control = control.parent) {
                if (!control.visible || !control.enabled) return
                if (typeof control.controllerAccept === "function") { control.controllerAccept(); return }
                if (typeof control.clicked === "function") {
                    if (control.checkable) control.toggle()
                    control.clicked()
                    return
                }
            }
            return
        }
        if (action === "start") {
            if (overlay) return
            if (root.couchTextEntryOpen) root.closeCouchTextEntry(true)
            else if (root.couchMode && couchLibraryView.searchOpen) couchLibraryView.closeSearch(true)
            else root.toggleCouchMode()
            return
        }
        if (action === "toolbar") {
            if (overlay) return
            const keyboard = root.couchTextEntryOpen ? couchTextEntryKeyboard
                           : couchLibraryView.searchOpen ? couchLibraryView.searchKeyboard : null
            if (keyboard) { keyboard.appendText(" "); return }
            root.toggleLibraryControls()
            return
        }
        if (action === "favorite") {
            if (overlay) return
            const keyboard = root.couchTextEntryOpen ? couchTextEntryKeyboard
                           : couchLibraryView.searchOpen ? couchLibraryView.searchKeyboard : null
            if (keyboard) { keyboard.activateKey(40); return }
            const focused = root.activeFocusItem
            if (focused && typeof focused.secondaryAction === "function" && focused.visible) {
                focused.secondaryAction()
                return
            }
            if (focused && focused.sourceName !== undefined && focused.visible) {
                // On a source chip the favorite button means "add or remove this source".
                focused.secondaryClicked()
                return
            }
            if (root.activeActionMenu && root.activeActionMenu.opened) return
            // An editor or dialog over the details owns the screen, so X must not
            // change the game hidden behind it.
            if (root.detailOpen && detailsLoader.item
                    && root.navigationContainer() === detailsLoader.item) {
                Library.toggleFavorite(root.selectedIndex)
                root.refreshAfterOrganization()
            } else if (root.couchMode && !root.detailOpen
                       && root.navigationContainer() === null
                       && !couchLibraryView.searchOpen
                       && !couchLibraryView.browseOpen
                       && couchLibraryView.currentIndex >= 0) {
                Library.toggleFavorite(couchLibraryView.currentIndex)
                couchLibraryView.refreshCurrentGame()
            } else if (!root.detailOpen && root.navigationContainer() === null
                       && libraryView.gridFocused && libraryView.currentIndex >= 0) {
                Library.toggleFavorite(libraryView.currentIndex)
            }

            return
        }
        const key = action
        if (overlay) {
            const menu = overlayHost.activeActionMenu
            overlayHost.handleArrowKey(menu ? menu.contentItem : overlayHost, { key: key, accepted: false })
            return
        }
        // Dropdown delegates take focus away from the ComboBox while its popup is open.
        const combo = root.openControllerCombo()
        if (combo) { combo.controllerNavigate(key); return }
        const container = root.navigationContainer()
        if (container) {
            // A field's driving binding can update after the first pad command. Keep
            // that command in its editor; only value controls consume horizontal input.
            const valueControl = focused && focused.controllerVerticalNavigation === true
                              && (key === Qt.Key_Left || key === Qt.Key_Right)
            if (valueControl && typeof focused.controllerNavigate === "function")
                focused.controllerNavigate(key)
            else root.focusSpatial(container, key)
            return
        }
        const method = key === Qt.Key_Up ? "controllerUp" : key === Qt.Key_Down ? "controllerDown"
                     : key === Qt.Key_Left ? "controllerLeft" : "controllerRight"
        let view = null
        for (let control = focused; control; control = control.parent) {
            if (typeof control[method] === "function" && control[method]()) return
            if (typeof control.controllerNavigate === "function" && control.controllerNavigate(key)) return
            if (control.count !== undefined && control.currentIndex !== undefined) { view = control; break }
        }
        if (!root.couchMode && !libraryView.gridFocused) {
            if (!root.focusSpatial(librarySurface, key) && key === Qt.Key_Down) libraryView.focusGrid()
        } else if (view) {
            // GridView/ListView's built-in keyboard movement becomes an explicit pad command.
            if (view.orientation !== undefined) {
                const vertical = key === Qt.Key_Up || key === Qt.Key_Down
                if (vertical !== (view.orientation === ListView.Vertical)) return
            }
            const columns = view.columnCount !== undefined ? view.columnCount
                          : view.columns !== undefined ? view.columns : 1
            const step = key === Qt.Key_Up ? -columns : key === Qt.Key_Down ? columns
                       : key === Qt.Key_Left ? -1 : 1
            const next = view.currentIndex + step
            if (next >= 0 && next < view.count) {
                view.currentIndex = next
                if (typeof view.positionViewAtIndex === "function") view.positionViewAtIndex(next, GridView.Contain)
            }
        } else if (root.couchMode && focused) {
            couchLibraryView.navigateControls(focused, { key: key, accepted: false })
        }
    }

    function openControllerCombo() {
        const combo = root.controllerCombo
        return combo && combo.visible && combo.enabled && combo.popup.visible ? combo : null
    }

    function goBack() {
        const focusedPopup = root.activeFocusItem ? root.activeFocusItem.popup : null
        if (LaunchHold.active) {
            LaunchHold.cancel()
        } else if (focusedPopup && focusedPopup.visible !== undefined && focusedPopup.visible) {
            // An open dropdown closes first; the panel it sits in stays.
            focusedPopup.close()
        } else if (activeActionMenu && activeActionMenu.opened) {
            activeActionMenu.close()
        } else if (coverSizePopup.opened) {
            coverSizePopup.close()
        } else if (root.couchTextEntryOpen) {
            root.closeCouchTextEntry(false)
        } else if (root.backupEditorOpen) {
            backupEditor.dismiss()
        } else if (root.bulkOrganizationOpen) {
            root.dismissLibraryEditor("bulk")
        } else if (root.savedFiltersOpen) {
            root.dismissLibraryEditor("saved")
        } else if (root.repairOpen && !root.artworkEditorOpen) {
            LibraryRepair.pause()
            root.repairOpen = false
            Qt.callLater(root.focusCurrentSurface)
        } else if (root.artworkEditorOpen) {
            root.dismissEditor("artwork")
        } else if (root.manualEditorOpen) {
            root.dismissEditor("manual")
        } else if (GamingSetup && GamingSetup.panelOpen) {
            GamingSetup.closePanel()
            Qt.callLater(root.focusCurrentSurface)
        } else if (root.filterPickerOpen) {
            root.filterPickerOpen = false
        } else if (root.couchMode && couchLibraryView.searchOpen) {
            couchLibraryView.closeSearch(false)
        } else if (root.couchMode && couchLibraryView.browseOpen) {
            couchLibraryView.closeBrowse()
        } else if (root.linkDialogOpen) {
            root.linkDialogOpen = false
        } else if (root.collectionDeleteOpen) {
            root.collectionDeleteOpen = false
            root.pendingCollectionDelete = ""
        } else if (root.diagnosticsOpen) {
            settingsOverlay.back()
        } else if (root.detailOpen && detailsLoader.item
                   && detailsLoader.item.collectionEditorOpen) {
            // The window shortcut sees Escape before the details page does.
            detailsLoader.item.closeCollectionEditor()
        } else if (root.detailOpen) {
            root.closeDetails()
        } else if (root.statsOpen && statsLoader.item && statsLoader.item.cardPreviewOpen) {
            // The preview owns the screen while it is open, so Escape closes it rather than the
            // whole destination: the window shortcut sees Escape before the focused item does.
            statsLoader.item.closeCardPreview()
        } else if (root.statsOpen) {
            root.statsOpen = false
            Qt.callLater(root.focusLibrary)
        } else if (root.homeOpen) {
            root.homeOpen = false
            Qt.callLater(root.focusLibrary)
        } else if (root.stepBackFilter()) {
            if (!root.couchMode) {
                libraryView.focusGrid()
            }
        } else if (root.couchMode || !libraryView.gridFocused) {
            root.focusLibrary()
        }
    }

    // Sliders use Left and Right for their value and Up and Down to leave the control.
    function arrowNavigationEnabled(key) {
        const current = root.activeFocusItem
        if (root.navigationContainer() === null) return false
        if (!current || current.controllerNavigation !== false) return true
        return current.controllerVerticalNavigation === true
                && (key === Qt.Key_Up || key === Qt.Key_Down)
    }

    function focusWithin(container, forward, preferred) {
        if (!container) {
            return
        }
        if (preferred && root.isWithin(preferred, container)
                && preferred.visible && preferred.enabled) {
            preferred.forceActiveFocus(forward ? Qt.TabFocusReason
                                               : Qt.BacktabFocusReason)
            revealNavigationItem(container, preferred)
            return
        }
        const current = root.activeFocusItem
        const origin = root.isWithin(current, container) ? current : container
        let candidate = origin.nextItemInFocusChain(forward)
        for (let attempts = 0; candidate && attempts < 300; ++attempts) {
            if (root.isWithin(candidate, container) && candidate.visible
                    && candidate.enabled && candidate.activeFocusOnTab) {
                candidate.forceActiveFocus(forward ? Qt.TabFocusReason
                                                   : Qt.BacktabFocusReason)
                revealNavigationItem(container, candidate)
                return
            }
            candidate = candidate.nextItemInFocusChain(forward)
        }
    }

    // Fallback for arrow keys that reach an overlay loader directly.
    function handleArrowKey(container, event) {
        if (event.key !== Qt.Key_Up && event.key !== Qt.Key_Down
                && event.key !== Qt.Key_Left && event.key !== Qt.Key_Right) {
            return
        }
        if (root.activeFocusItem
                && root.activeFocusItem.controllerNavigation === false) {
            return
        }
        root.focusSpatial(container, event.key)
        event.accepted = true
    }

    function focusSpatial(container, key) {
        if (!container) {
            return false
        }
        const current = root.activeFocusItem
        if (container === backupEditor && backupEditor.navigate(current, key)) return true
        if (container === bulkOrganizationEditor && bulkOrganizationEditor.navigate(current, key)) return true
        if (container === homeScreen && homeScreen.navigate(current, key)) return true
        if (statsLoader.item && container === statsLoader.item && statsLoader.item.navigate(current, key)) return true
        if (container === savedFiltersEditor && savedFiltersEditor.navigate(current, key)) return true
        if (settingsOverlay && container === settingsOverlay && settingsOverlay.navigate(current, key)) return true
        if (!root.isWithin(current, container)) {
            root.focusWithin(container, true)
            return true
        }
        const targetProperty = key === Qt.Key_Up ? "controllerUpTarget"
                             : key === Qt.Key_Down ? "controllerDownTarget"
                             : key === Qt.Key_Left ? "controllerLeftTarget"
                             : "controllerRightTarget"
        // Follow the explicit chain through hidden or disabled items, so a row
        // with some sources turned off still hands focus to the next visible one.
        let explicitTarget = current[targetProperty]
        for (let hops = 0; explicitTarget && !(explicitTarget.visible && explicitTarget.enabled)
             && hops < 24; ++hops) {
            explicitTarget = explicitTarget[targetProperty]
        }
        if (explicitTarget && root.isWithin(explicitTarget, container)
                && explicitTarget.visible && explicitTarget.enabled) {
            root.leaveScrollAreas(current, explicitTarget, key)
            explicitTarget.forceActiveFocus(Qt.TabFocusReason)
            root.revealNavigationItem(container, explicitTarget)
            return true
        }
        const currentCenter = current.mapToItem(container, current.width / 2,
                                                current.height / 2)
        const currentLeft = currentCenter.x - current.width / 2
        const currentRight = currentCenter.x + current.width / 2
        const currentTop = currentCenter.y - current.height / 2
        const currentBottom = currentCenter.y + current.height / 2
        // Use rectangle edges to decide direction. Comparing centers alone treats a wider button
        // on the next row as being to the right of the current button when the two actually
        // overlap horizontally.
        // Two tiers. A candidate that overlaps the current item across the direction of travel
        // is a real neighbour and always wins; one that sits off to the side is only taken when
        // nothing overlaps and it is still roughly in line. Without the second rule a button at
        // the left edge of a column handed focus to the sidebar four hundred pixels higher up,
        // because any candidate in the half plane beat having no candidate at all.
        let best = null
        let bestScore = Number.MAX_VALUE
        let aside = null
        let asideScore = Number.MAX_VALUE
        // Anything further out of line, but on the same scrolling page. Taken only when the
        // page has nothing nearer that way, so a control in a corner of a narrow page is never
        // left out of reach.
        let far = null
        let farScore = Number.MAX_VALUE
        // How far out of line a candidate may sit when nothing overlaps. Scaled by the current
        // item so a tall card tolerates more than a compact button, and floored so small
        // controls in a row can still reach each other.
        const vertical = key === Qt.Key_Up || key === Qt.Key_Down
        const sideways = Math.max(64, current.width * 0.75)
        // While the page has more in this direction, Up and Down stay on it and scroll it.
        // A toolbar that does not scroll can sit nearer than a part of the page scrolled out
        // of view, and taking it skipped that part of the page.
        let page = null
        for (let item = current.parent; vertical && item && item !== container; item = item.parent) {
            if (item.contentY !== undefined && item.contentHeight > item.height + 1) { page = item; break }
        }
        const offPage = page ? 1000000 : 0
        let candidate = current.nextItemInFocusChain(true)
        for (let attempts = 0; candidate && candidate !== current
             && attempts < 300; ++attempts) {
            // An ancestor is not a neighbour. The details page keeps its content in a Flickable
            // that takes focus itself, and it sat directly below and to the right of everything
            // inside it, so down and right kept landing on the scroll view.
            if (root.isWithin(candidate, container) && candidate.visible
                    && candidate.enabled && candidate.activeFocusOnTab
                    && !root.isWithin(current, candidate)
                    && (candidate["controllerNavigation"] !== false
                        || candidate["spatialFocusDestination"] === true
                        || candidate["controllerVerticalNavigation"] === true)) {
                const center = candidate.mapToItem(container, candidate.width / 2,
                                                   candidate.height / 2)
                const dx = center.x - currentCenter.x
                const dy = center.y - currentCenter.y
                const candidateLeft = center.x - candidate.width / 2
                const candidateRight = center.x + candidate.width / 2
                const candidateTop = center.y - candidate.height / 2
                const candidateBottom = center.y + candidate.height / 2
                let primary = 0
                let cross = 0
                let crossGap = 0
                if (key === Qt.Key_Up) {
                    primary = currentTop - candidateBottom
                    cross = Math.abs(dx)
                    crossGap = Math.max(0, Math.max(currentLeft, candidateLeft)
                                           - Math.min(currentRight, candidateRight))
                } else if (key === Qt.Key_Down) {
                    primary = candidateTop - currentBottom
                    cross = Math.abs(dx)
                    crossGap = Math.max(0, Math.max(currentLeft, candidateLeft)
                                           - Math.min(currentRight, candidateRight))
                } else if (key === Qt.Key_Left) {
                    primary = currentLeft - candidateRight
                    cross = Math.abs(dy)
                    crossGap = Math.max(0, Math.max(currentTop, candidateTop)
                                           - Math.min(currentBottom, candidateBottom))
                } else if (key === Qt.Key_Right) {
                    primary = candidateLeft - currentRight
                    cross = Math.abs(dy)
                    crossGap = Math.max(0, Math.max(currentTop, candidateTop)
                                           - Math.min(currentBottom, candidateBottom))
                }
                if (primary >= -1) {
                    const score = Math.max(0, primary) + crossGap * 2.5 + cross * 0.01
                                + (page && !root.isWithin(candidate, page) ? offPage : 0)
                    if (crossGap <= 0) {
                        if (score < bestScore) {
                            best = candidate
                            bestScore = score
                        }
                    } else if (vertical && crossGap <= sideways && score < asideScore) {
                        // Only up and down settle for a candidate that is out of line, because
                        // columns rarely line up exactly. Left and right crossing into another
                        // row is never what is meant by pressing left or right.
                        aside = candidate
                        asideScore = score
                    } else if (vertical && page && root.isWithin(candidate, page) && score < farScore) {
                        far = candidate
                        farScore = score
                    }
                }
            }
            candidate = candidate.nextItemInFocusChain(true)
        }
        // Staying put is the right answer when nothing is really in that direction. Moving
        // somewhere far away because it was the only thing in the half plane is what made this
        // feel random.
        const onPage = score => !page || score < offPage
        const chosen = best !== null && onPage(bestScore) ? best
                     : aside !== null && onPage(asideScore) ? aside
                     : far !== null ? far
                     : best !== null ? best : aside
        if (chosen) {
            root.leaveScrollAreas(current, chosen, key)
            chosen.forceActiveFocus(Qt.TabFocusReason)
            root.revealNavigationItem(container, chosen)
            return true
        }
        if (settingsOverlay && container === settingsOverlay && settingsOverlay.navigateFallback(current, key)) return true
        return false
    }

    function rescanLibraries() {
        const sources = ["Steam", "Lutris", "Heroic", "Faugus", "RomM", "RetroArch", "PCSX2",
                         "RPCS3", "PPSSPP", "Ryujinx", "shadPS4", "Cemu", "melonDS", "Lichii",
                         "Kyty", "Ports", "Game Vibes", "Minecraft", "GeForce NOW",
                         "Xbox Cloud Gaming", "Bottles", "Itch.io", "ScummVM", "Dolphin",
                         "Battle.net", "Xodus Nexus", "Epic Games"]
        for (const source of sources) {
            const entry = root.sourceRegistry[source]
            if (entry.scanner && (entry.scanEnabled || entry.enabled)())
                entry.scanner.refresh()
        }
    }

    function focusAboveGrid() {
        if (!root.focusSpatial(librarySurface, Qt.Key_Up)) {
            sortButton.forceActiveFocus(Qt.TabFocusReason)
        }
    }

    function openLibrarySearch() {
        if (root.activeActionMenu && root.activeActionMenu.opened) root.activeActionMenu.close()
        root.homeOpen = false
        root.statsOpen = false
        if (root.couchMode) couchLibraryView.openSearch()
        else Qt.callLater(searchField.forceActiveFocus)
    }

    // The headless card export: open the stats view, then write the card where it was told to.
    // The screen loads on first open, so the path is recorded first and either the loader picks it
    // up when it finishes or it is used here if the screen is already loaded. The one-shot path
    // exists so the exported image can be produced and checked without a window, and so the card
    // can be generated from a script.
    function exportYearInReviewCard(path) {
        root.pendingCardExport = path
        root.statsLoaded = true
        root.statsOpen = true
        if (statsLoader.item) {
            const target = root.pendingCardExport
            root.pendingCardExport = ""
            statsLoader.item.exportCard(target)
        }
    }

    function toggleLibraryControls() {
        if (root.couchTextEntryOpen || couchLibraryView.searchOpen) return
        if (root.navigationContainer() !== null) {
            return
        }
        if (root.couchMode) {
            couchLibraryView.toggleControls()
            return
        }
        if (libraryView.gridFocused) {
            sortButton.forceActiveFocus(Qt.TabFocusReason)
        } else {
            libraryView.focusGrid()
        }
    }

    function revealInScrollView(scrollView, item) {
        const flickable = scrollView ? scrollView.contentItem : null
        if (!flickable || !item) {
            return
        }
        const position = item.mapToItem(flickable, 0, 0)
        const margin = 16
        if (position.y < margin) {
            flickable.contentY = Math.max(flickable.originY,
                                          flickable.contentY + position.y - margin)
        } else if (position.y + item.height > flickable.height - margin) {
            flickable.contentY = Math.min(
                        flickable.originY + Math.max(0, flickable.contentHeight - flickable.height),
                        flickable.contentY + position.y + item.height - flickable.height + margin)
        }
    }

    // Moving up out of a scrolled page onto something above it (a toolbar, a header) shows
    // the page from its top again, and down out of it shows its end, so the page reads as
    // it does when you arrive.
    function leaveScrollAreas(from, to, key) {
        if (key !== Qt.Key_Up && key !== Qt.Key_Down) return
        for (let item = from ? from.parent : null; item; item = item.parent) {
            if (item.contentY === undefined || item.originY === undefined
                    || item.contentHeight <= item.height + 1 || root.isWithin(to, item)) continue
            if (typeof item.stopWheelScroll === "function") item.stopWheelScroll("navigation")
            item.contentY = key === Qt.Key_Up ? item.originY
                                              : item.originY + item.contentHeight - item.height
        }
    }

    function revealNavigationItem(container, item) {
        if (root.gameModeNavigationRestoring) return
        if (root.activeActionMenu && container === root.activeActionMenu.contentItem) {
            const scroll = container.navigationScrollView || container
            if (root.isWithin(item, scroll)) root.revealInScrollView(scroll, item)
        } else if (container === repairPanel) {
            repairPanel.reveal(item)
        } else if (container === bulkOrganizationEditor) {
            bulkOrganizationEditor.reveal(item)
        } else if (container === homeScreen) {
            homeScreen.reveal(item)
        } else if (container === savedFiltersEditor) {
            savedFiltersEditor.reveal(item)
        } else if (settingsOverlay && container === settingsOverlay) {
            settingsOverlay.reveal(item)
        } else if (container === gamingSetupPanel) {
            gamingSetupPanel.reveal(item)
        } else if (container === linkDialogOverlay && root.isWithin(item, candidateList)) {
            candidateList.positionViewAtIndex(candidateList.currentIndex, ListView.Contain)
        } else if (container === detailsLoader.item) {
            container.revealFocusedItem(item)
        }
    }

    // Checked once the closing panel's change has settled: the screen under it (Home under
    // Settings) is still hidden at the moment the panel closes.
    function restoreFocus(item) {
        Qt.callLater(function() {
            if (item && item.visible && item.enabled) item.forceActiveFocus()
            else if (detailOpen && detailsLoader.item) root.focusWithin(detailsLoader.item, true)
            else root.focusLibrary()
        })
    }

    // Whether typing needs help from the app rather than a keyboard on the desk. Couch mode
    // always does; on a desktop it depends on whether the controller is the thing being used,
    // so a pad plugged in for gaming never makes this appear on a mouse click.
    readonly property bool textEntryNeedsKeyboard: TextEntry.keyboardNeeded
    // The singleton is what every field reads; the window is what knows the mode.
    Binding { target: TextEntry; property: "couchMode"; value: root.couchMode }
    // Game Mode sizes its text from the display, so the desktop text size stays out of it.
    Binding {
        target: UiMetrics
        property: "textScale"
        value: root.couchMode ? 1 : Preferences.textSize / 100
    }
    // Controls left on the default font, such as most text fields, follow the text size too.
    Binding {
        target: root
        property: "font.pointSize"
        when: Qt.application.font.pointSize > 0
        value: Qt.application.font.pointSize * UiMetrics.textScale
    }

    function openCouchTextEntry(target, title, password, placeholder) {
        if (!root.textEntryNeedsKeyboard || !target) {
            return
        }
        couchTextEntryTarget = target
        couchTextEntryTitle = title || "ENTER TEXT"
        couchTextEntryPassword = password || false
        couchTextEntryPlaceholder = placeholder || "Start typing"
        couchTextEntryLoader.retained = true
        couchTextEntryKeyboard.maximumLength = target.maximumLength !== undefined ? target.maximumLength : 128
        couchTextEntryKeyboard.value = target.text || ""
        couchTextEntryKeyboard.keyboardMode = "upper"
        couchTextEntryOpen = true
        Qt.callLater(couchTextEntryKeyboard.focusKeyboard)
    }

    function closeCouchTextEntry(accepted) {
        const target = couchTextEntryTarget
        if (accepted && target) {
            target.text = couchTextEntryKeyboard.value
        }
        couchTextEntryOpen = false
        couchTextEntryTarget = null
        if (target) {
            Qt.callLater(function() { root.restoreFocus(target) })
        }
    }

    function handleCouchTextEntry(event, target, title, password, placeholder) {
        if (!root.textEntryNeedsKeyboard) {
            return
        }
        root.openCouchTextEntry(target, title, password, placeholder)
        event.accepted = true
    }


    function scanTime(seconds) {
        if (!seconds) {
            return "Not scanned yet"
        }
        return UserDates.format(new Date(seconds * 1000), "datetime")
    }

    function preferredInstallation(installations, fallback) {
        const preferred = Library.preferredInstallation(root.selectedIndex)
        return preferred && preferred.appId ? preferred : fallback
    }

    function pickRandomGame() {
        const index = Library.pickRandomGame()
        if (index < 0) {
            root.showToast("No available games match these filters")
            return
        }
        root.openGame(index)
        root.randomSelection = true
    }

    function leaveConsole() {
        if (Library.consoleFilter.length > 0) {
            Library.consoleFilter = ""
            root.resetLibrarySelection()
            return true
        }
        return false
    }

    // Both views watch the same library, so a filter change has to settle the selection in
    // whichever one is on screen.
    function resetLibrarySelection() {
        const first = Library.rowCount() > 0 ? 0 : -1
        libraryView.currentIndex = first
        couchLibraryView.currentIndex = first
        couchLibraryView.refreshCurrentGame()
    }

    // Back walks out of the library the way you walked in: out of a console, then out of a
    // search, then out of a source, and finally out of anything else still narrowing the view.
    // Levels that are not active are skipped, so from RetroArch inside Nintendo 64 one press
    // reaches RetroArch and the next reaches all sources. Returns true when a level was left.
    function stepBackFilter() {
        if (root.leaveConsole()) {
            return true
        }
        if (Library.searchText.length > 0) {
            searchField.text = ""
            Library.searchText = ""
            root.resetLibrarySelection()
            return true
        }
        if (Library.sourceFilters.length > 0) {
            Library.sourceFilters = []
            root.resetLibrarySelection()
            return true
        }
        // Whatever is left narrowing the view goes together, so back always reaches the whole
        // library rather than asking for a press per filter.
        if (Library.completionFilter !== "" || Library.collectionFilter !== ""
                || Library.tagFilter !== "" || Library.genreFilter !== ""
                || Library.decadeFilter !== "" || Library.platformFilter !== ""
                || Library.reviewFilter !== "" || Library.mode !== 0 || Library.availability !== 0) {
            Library.completionFilter = ""
            Library.collectionFilter = ""
            Library.tagFilter = ""
            Library.genreFilter = ""
            Library.decadeFilter = ""
            Library.platformFilter = ""
            Library.reviewFilter = ""
            Library.mode = 0
            Library.availability = 0
            root.resetLibrarySelection()
            return true
        }
        return false
    }

    function openGame(index) {
        // Refuse a row that is not in the library rather than opening an empty page. Every way
        // in is guarded, so a stale index cannot reach here, and this is the backstop.
        if (index < 0 || index >= Library.rowCount()) {
            return
        }
        root.randomSelection = false
        selectedIndex = index
        selectedGame = Library.get(index)
        if (selectedGame.isPortal) {
            Library.consoleFilter = selectedGame.system || ""
            libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
            Qt.callLater(root.focusLibrary)
            return
        }
        selectedInstallations = Library.installations(index)
        selectedInstallation = preferredInstallation(selectedInstallations, selectedGame)
        if (!DemoMode) Library.requestDiskUsage(index)
        if (!DemoMode && selectedInstallation.source === "Steam") {
            Achievements.load(selectedInstallation.appId)
            if (SteamAccount) {
                SteamAccount.refreshAchievementsIfStale(selectedInstallation.appId)
            }
            if (Insights) {
                Insights.loadSteam(selectedInstallation.appId)
            }
        } else if (!DemoMode && selectedInstallation.source === "RetroArch") {
            Achievements.load(selectedInstallation.appId)
            if (RetroAchievements) {
                RetroAchievements.refreshAchievementsIfStale(selectedInstallation.appId)
            }
            if (Insights) {
                Insights.loadSteam("")
            }
        } else if (!DemoMode && selectedInstallation.source === "Xodus Nexus") {
            Achievements.load("xodus:" + selectedInstallation.appId)
            if (XboxAchievements) {
                XboxAchievements.refreshAchievementsIfStale(selectedInstallation.appId)
            }
            if (Insights) {
                Insights.loadSteam("")
            }
        } else if (!DemoMode && selectedInstallation.source === "Epic Games") {
            Achievements.load("epic:" + selectedInstallation.appId)
            if (EpicAchievements) {
                EpicAchievements.refreshAchievementsIfStale(selectedInstallation.appId)
            }
            if (Insights) {
                Insights.loadSteam("")
            }
        } else {
            Achievements.load("")
            if (Insights) {
                Insights.loadSteam("")
            }
        }
        detailOpen = true
    }

    function closeDetails() {
        if (root.repairSession) {
            root.repairSession = false
            LibraryRepair.refresh()
            root.repairOpen = true
            Qt.callLater(repairPanel.focusEditor)
        }
        detailOpen = false
        if (homeLibraryState !== null) { Library.applyFilterState(homeLibraryState); homeLibraryState = null }
        if (!root.repairOpen) Qt.callLater(root.focusLibrary)
    }

    function focusLibrary() {
        if (root.homeOpen) { homeScreen.restoreIdentity(root.homeReturnIdentity, root.homeReturnAction); return }
        if (root.couchMode) {
            couchLibraryView.focusGrid()
        } else {
            libraryView.focusGrid()
        }
    }

    function focusCurrentSurface() {
        if (root.gameModeNavigationRestoring) return
        if (launchingScreen.visible) {
            if (!root.isWithin(root.activeFocusItem, launchingScreen)) launchingScreen.focusFirst()
            return
        }
        const container = root.navigationContainer()
        const current = root.activeFocusItem
        if (container && root.isWithin(current, container)
                && current.visible && current.enabled) {
            // Regaining window focus after resume must not scroll the retained
            // page merely because its focused control is above the current view.
            if (GameMode.active && root.gameModeNavigation
                    && root.gameModeNavigation.focus === current) return
            root.revealNavigationItem(container, current)
        } else if (container) {
            // Focus lost inside a page, such as on the Starting screen that hid when a
            // game closed, goes to the page's main action rather than its first control.
            root.focusWithin(container, true, container.primaryFocusItem || null)
        } else if (current && current.visible && current.enabled
                   && ((root.couchMode && current !== couchLibraryView
                        && root.isWithin(current, couchLibraryView))
                       || (root.couchTextEntryOpen && root.isWithin(current, couchTextEntryKeyboard)))) {
            // A bare focus scope cannot handle input. Startup must focus its games
            // or empty-state button instead. Preserve actual navigation destinations.
            // Controller discovery and switching must not undo the input that just
            // moved focus, or pull focus out of the on-screen keyboard.
            return
        } else {
            root.focusLibrary()
        }
    }

    function updateCouchMode(enabled, remember) {
        root.updateCouchModeInternal(enabled, remember, true)
    }

    function clearCouchNavigation() {
        root.returnToViewMenu = false
        if (coverSizePopup.opened) coverSizePopup.close()
        if (activeActionMenu && activeActionMenu.opened) activeActionMenu.close()
        if (root.couchTextEntryOpen) root.closeCouchTextEntry(false)
        if (couchLibraryView.searchOpen) couchLibraryView.closeSearch(false)
        if (couchLibraryView.browseOpen) couchLibraryView.closeBrowse()
    }

    function updateCouchModeInternal(enabled, remember, changeVisibility, retainNavigation, deferFocus) {
        if (root.couchMode === enabled) {
            return
        }
        if (!retainNavigation) root.returnToViewMenu = false
        if (!retainNavigation && coverSizePopup.opened) coverSizePopup.close()
        if (!retainNavigation && activeActionMenu && activeActionMenu.opened) activeActionMenu.close()
        if (!enabled && !retainNavigation) {
            if (root.couchTextEntryOpen) {
                root.closeCouchTextEntry(false)
            }
            if (couchLibraryView.searchOpen) {
                couchLibraryView.closeSearch(false)
            }
            if (couchLibraryView.browseOpen) {
                couchLibraryView.closeBrowse()
            }
        }
        if (enabled) {
            // The couch library takes the whole window; the stats screen has a couch treatment of
            // its own and paints above it, so nothing has to close here.
            if (!retainNavigation) couchLibraryView.currentIndex = libraryView.currentIndex
            root.desktopVisibility = root.visibility
        } else if (!retainNavigation) {
            libraryView.currentIndex = couchLibraryView.currentIndex
        }
        root.couchMode = enabled
        if (remember) {
            Preferences.couchModeEnabled = enabled
        }
        if (changeVisibility !== false)
            root.visibility = enabled ? Window.FullScreen : root.desktopVisibility
        if (!retainNavigation && !deferFocus) Qt.callLater(root.focusCurrentSurface)
    }

    // Fullscreen is Game Mode. F11, Start, the header button, a stream and a remembered
    // fullscreen start all begin a session here, with every way of leaving going through
    // leaveGameModeOrOpenControls while it runs.
    function setCouchMode(enabled) {
        // A start or an end is already on its way.
        if (GameMode.busy && !GameMode.hasSession) return
        if (GameMode.hasSession) {
            root.leaveGameModeOrOpenControls()
            return
        }
        if (enabled) root.startGameModeHere(true)
        else root.updateCouchMode(false, true)
    }

    // A Sunshine activation is session-scoped. It must not change the preferred startup
    // mode just because an already-running desktop window receives the request.
    function activateCouchMode() {
        if (!GameMode.hasSession) root.startGameModeHere(false)
    }

    function toggleCouchMode() {
        setCouchMode(!root.couchMode)
    }

    // Starts Game Mode on this display with sound and notifications left alone. Test runs
    // other than the Game Mode fixture have no session to start and keep the plain
    // fullscreen layout, which is also where a start that fails ends up.
    function startGameModeHere(remember) {
        if (GameMode.hasSession || GameMode.busy) return
        root.gameModeRemember = remember
        if (typeof FullscreenStartsGameMode === "undefined" || !FullscreenStartsGameMode) {
            root.updateCouchMode(true, remember)
            return
        }
        GameMode.enterInPlace()
    }

    function fallBackToFullscreen() {
        const desktopMode = root.desktopBeforeGameModeVisibility
        root.updateCouchModeInternal(true, root.gameModeRemember, true)
        root.desktopVisibility = desktopMode
    }

    // With no game running, leaving just ends Game Mode. With one, the controls open, so a
    // stray press cannot strand the game. A game Omakade did not launch is found by
    // asking the compositor what else is on the Game Mode workspace.
    property bool gameModeLeaveChecking: false
    function gameModeGameRunning() {
        return Launcher.gameRunning
            || (typeof GameStop !== "undefined" && GameStop !== null && GameStop.runningGames.length > 0)
    }
    // Choosing to leave an in-place session is remembered for the next launch, as leaving
    // fullscreen with F11 always was. A display unplugged or a crash is not a choice.
    function endGameModeByChoice() {
        if (GameMode.inPlace) Preferences.couchModeEnabled = false
        GameMode.exit()
    }
    function leaveGameModeOrOpenControls() {
        // A game only GameStop knows about, with this window focused, can still sit under a
        // floating window, so that case checks the workspace too and never ends Game Mode.
        if (!GameMode.active || GameMode.busy || Launcher.gameRunning
                || (root.gameModeGameRunning() && !root.active)) {
            root.openGameModeControls()
            return
        }
        root.gameModeLeaveChecking = true
        GameMode.checkWorkspace()
    }
    Connections {
        target: GameMode
        // An open Steam window is no game, so it alone does not stop leaving, but it can
        // still be drawn over this window when the controls do open.
        function onWorkspaceChecked(otherWindows, possibleGames) {
            if (root.steamSignInChecking) {
                root.steamSignInChecking = false
                if (!GameMode.active || GameMode.busy) root.steamSignInPending = true
                else if (possibleGames === 0 && SteamSignIn.open && !root.gameModeGameRunning())
                    root.openSteamSignInControls()
            }
            if (!root.gameModeLeaveChecking) return
            root.gameModeLeaveChecking = false
            if (!GameMode.active || GameMode.busy) return
            // Steam's Refresh Sign In window keeps the controls' Restart Steam on offer.
            const steamSignIn = typeof SteamSignIn !== "undefined" && SteamSignIn !== null && SteamSignIn.open
            if (possibleGames > 0 || root.gameModeGameRunning()) root.openGameModeControlsOver(otherWindows > 0)
            else if (steamSignIn) root.openSteamSignInControls()
            else root.endGameModeByChoice()
        }
        function onFullscreenFallback() { root.fallBackToFullscreen() }
    }

    readonly property bool gameModeActive: GameMode.active
    // Whether the session began in place, and whether its start should be remembered for
    // the next launch. Both hold for the whole session, through Return to Desktop.
    property bool gameModeInPlace: false
    property bool gameModeRemember: false
    // Game Mode lands on Home. The desktop goes back to the page it showed before.
    property bool homeBeforeGameMode: false
    property bool statsBeforeGameMode: false
    // While the session is parked the desktop shows its own page, and Game Mode's page
    // waits here for the resume.
    property bool gameModeParkedPage: false
    property bool gameModeHomeOpen: false
    property bool gameModeStatsOpen: false
    property bool couchBeforeGameMode: false
    property int desktopBeforeGameModeVisibility: Window.Windowed
    property var gameModeNavigation: null
    property bool gameModeNavigationRestoring: false
    property var gameModeLastFocus: null
    property int gameModeDesktopVisibilityBeforePreparation: Window.Windowed

    onActiveFocusItemChanged: {
        // Nothing behind the Starting screen may take focus: a key would reach it there.
        if (launchingScreen.visible && root.activeFocusItem
                && !root.isWithin(root.activeFocusItem, launchingScreen)) {
            Qt.callLater(function() {
                if (launchingScreen.visible && !root.isWithin(root.activeFocusItem, launchingScreen))
                    launchingScreen.focusFirst()
            })
            return
        }
        // Only the dismissed Game Mode controls need their underlying return focus.
        if (GameMode.active && !GameMode.busy && !root.gameModeControlsMenuOpen()
                && !root.gameModeNavigationRestoring && root.activeFocusItem)
            root.gameModeLastFocus = root.activeFocusItem
    }

    function gameModeControlsMenuOpen() {
        return root.activeActionMenu && gameModeControlsLoader.item
                && gameModeControlsLoader.item.ownsMenu(root.activeActionMenu)
    }

    function captureGameModeNavigation() {
        const scrolls = []
        function collect(item) {
            if (!item) return
            if (typeof item.contentY === "number" && typeof item.contentHeight === "number")
                scrolls.push({item: item, x: item.contentX, y: item.contentY})
            for (const child of item.children) collect(child)
        }
        collect(root.contentItem)
        root.gameModeNavigation = {focus: root.gameModeControlsMenuOpen()
            ? root.gameModeLastFocus : root.activeFocusItem, scrolls: scrolls}
    }

    function parkGameModeNavigation() {
        root.gameModeNavigationRestoring = false
    }

    function restoreGameModeNavigation() {
        const saved = root.gameModeNavigation
        if (saved && saved.focus && saved.focus.visible && saved.focus.enabled)
            saved.focus.forceActiveFocus(Qt.OtherFocusReason)
        // Let layouts and focus callbacks settle before restoring scroll offsets.
        Qt.callLater(function() {
            if (saved) {
                for (const scroll of saved.scrolls) {
                    if (!scroll.item) continue
                    scroll.item.contentX = scroll.x
                    scroll.item.contentY = scroll.y
                }
            }
            root.gameModeNavigationRestoring = false
            if (!saved || !saved.focus || !saved.focus.visible || !saved.focus.enabled)
                root.focusCurrentSurface()
            GameMode.focusGame()
        })
    }

    function restoreGameModeDesktopPage() {
        root.homeOpen = root.homeBeforeGameMode
        root.statsOpen = root.statsBeforeGameMode
    }
    function parkGameModePage() {
        if (root.gameModeParkedPage) return
        root.gameModeHomeOpen = root.homeOpen
        root.gameModeStatsOpen = root.statsOpen
        root.gameModeParkedPage = true
        root.restoreGameModeDesktopPage()
    }
    function resumeGameModePage() {
        if (!root.gameModeParkedPage) return
        root.gameModeParkedPage = false
        root.homeOpen = root.gameModeHomeOpen
        root.statsOpen = root.gameModeStatsOpen
    }

    function endGameMode() {
        root.gameModeNavigation = null
        root.gameModeLastFocus = null
        root.gameModeNavigationRestoring = false
        root.gameModeLeaveChecking = false
        // End also runs from a parked session whose desktop mode is already set.
        // Cleanup must not depend on updateCouchModeInternal changing that mode.
        root.clearCouchNavigation()
        // Ended while parked, the desktop already shows its own page, perhaps one chosen since.
        if (!root.gameModeParkedPage) root.restoreGameModeDesktopPage()
        root.gameModeParkedPage = false
        root.updateCouchModeInternal(root.couchBeforeGameMode, false, !GameMode.displayManaged)
        if (root.gameModeInPlace) {
            // A window that was already fullscreen when the session began, as at a
            // remembered fullscreen start, gets that mode back from the compositor. An
            // in-place session always ends on the desktop window.
            if (root.desktopVisibility !== Window.FullScreen) {
                gameModeDesktopWindowGuard.restart()
                root.keepDesktopWindow()
            }
        }
        root.gameModeInPlace = false
        Qt.callLater(root.focusCurrentSurface)
    }

    function keepDesktopWindow() {
        if (!gameModeDesktopWindowGuard.running || root.couchMode || GameMode.hasSession
                || root.visibility !== Window.FullScreen)
            return
        // Once is enough: a later fullscreen is the user's own.
        gameModeDesktopWindowGuard.stop()
        root.visibility = root.desktopVisibility
    }
    // The compositor's mode change reaches the window a moment after the session ends.
    Timer { id: gameModeDesktopWindowGuard; interval: 3000 }
    onVisibilityChanged: root.keepDesktopWindow()

    function captureGameModeDesktopMode() {
        root.gameModeInPlace = GameMode.inPlace
        // An in-place session always returns to the desktop window, even when the window
        // started fullscreen.
        root.couchBeforeGameMode = root.couchMode && !root.gameModeInPlace
        root.desktopBeforeGameModeVisibility = root.couchMode ? root.desktopVisibility : root.visibility
        root.homeBeforeGameMode = root.homeOpen
        root.statsBeforeGameMode = root.statsOpen
    }

    function prepareGameModeLayout(retainNavigation) {
        // Prepare the content before mapping or moving the window. Do not change
        // its native mode or focus: the worker still has to snapshot the desktop.
        const desktopMode = root.desktopVisibility
        root.gameModeDesktopVisibilityBeforePreparation = desktopMode
        gameModeDesktopWindowGuard.stop()
        root.gameModeNavigationRestoring = true
        root.updateCouchModeInternal(true, false, false, retainNavigation, true)
        root.desktopVisibility = retainNavigation ? desktopMode : root.desktopBeforeGameModeVisibility
        if (!retainNavigation) {
            root.gameModeParkedPage = false
            root.statsOpen = false
            root.homeOpen = true
        } else {
            root.resumeGameModePage()
        }
    }

    function cancelGameModeLayout() {
        root.updateCouchModeInternal(root.couchBeforeGameMode, false, false, true, true)
        root.desktopVisibility = root.gameModeDesktopVisibilityBeforePreparation
        // A resume that failed stays parked, on the desktop's page.
        if (!GameMode.hasSession) root.restoreGameModeDesktopPage()
        else if (GameMode.parked && !GameMode.temporaryWindow()) root.parkGameModePage()
        root.gameModeNavigationRestoring = false
    }

    // Called once the display, sound and window are in place.
    function enterGameMode() {
        root.gameModeNavigationRestoring = false
        root.updateCouchMode(true, false)
        root.desktopVisibility = root.desktopBeforeGameModeVisibility
        // Placement clears fullscreen to trade a tiled window.
        root.visibility = Window.FullScreen
        if (root.gameModeInPlace && root.gameModeRemember) Preferences.couchModeEnabled = true
        Qt.callLater(function() {
            if (root.homeOpen && !root.detailOpen && root.navigationContainer() === homeScreen)
                homeScreen.focusHome()
            else root.focusCurrentSurface()
        })
    }

    function resumeGameMode() {
        // The desktop mode belongs to the retained session, not a transient
        // compositor mode while the library is being moved and remapped.
        const desktopMode = root.desktopVisibility
        root.gameModeNavigationRestoring = true
        root.resumeGameModePage()
        root.updateCouchModeInternal(true, false, true, true)
        root.desktopVisibility = desktopMode
        root.visibility = Window.FullScreen
        Qt.callLater(root.restoreGameModeNavigation)
    }

    // Called before the desktop is put back, so the window returns in the mode it left.
    function leaveGameMode(retainNavigation) {
        root.gameModeNavigationRestoring = retainNavigation === true
        root.hideGameModeOverlay()
        if (gameModeControlsLoader.item) gameModeControlsLoader.item.closeAll()
        // A Game Mode-only window parks hidden. Switching it to the desktop layout would
        // only flash that layout on its way out, and redo the library on resume.
        if (retainNavigation === true && GameMode.temporaryWindow()) return
        if (!retainNavigation) {
            root.clearCouchNavigation()
            root.restoreGameModeDesktopPage()
        } else {
            root.parkGameModePage()
        }
        root.updateCouchModeInternal(root.couchBeforeGameMode, false,
                                     !GameMode.displayManaged, retainNavigation === true)
    }

    function openGameModeControls() {
        root.openGameModeControlsOver(false)
    }
    // windowsOnWorkspace: other windows share the Game Mode workspace and may be drawn over
    // this one, so the controls go on the overlay surface.
    function openGameModeControlsOver(windowsOnWorkspace) {
        root.gameModeLeaveChecking = false
        root.diagnosticsOpen = false
        if (root.showGameModeOverlay(windowsOnWorkspace === true))
            return
        if (gameModeControlsLoader.item) gameModeControlsLoader.item.openControls()
    }

    // The Game Mode controls can only live in the Omakade window when it is the active
    // window: a fullscreen game keeps focus with the compositor and the popup would open
    // behind it. A game running, or the main window simply not focused, means the layer
    // surface has to take over. So do other windows on the Game Mode workspace: a floating
    // one, such as a Steam window left after a launch, stays drawn over this window even
    // once it has focus. It returns false when the surface is unavailable, which leaves the
    // in-window popup as the fallback.
    readonly property string gameModeOutputName: GameMode.sessionOutputName || ""
    function showGameModeOverlay(windowsOnWorkspace) {
        if (!root.gameModeActive)
            return false
        if (root.active && !Launcher.gameRunning && windowsOnWorkspace !== true)
            return false
        if (!GameModeOverlay.prepare(gameModeOverlay, root.gameModeOutputName))
            return false
        root.gameModeOverlayFromLibrary = root.active && !Launcher.gameRunning
        gameModeOverlay.visible = true
        gameModeOverlay.requestActivate()
        Qt.callLater(function() {
            if (gameModeOverlay.visible) overlayGameModePanel.openControls()
        })
        return true
    }
    // Every menu in the overlay sets overlayHost.activeActionMenu while it is open. When the
    // last one closes, the surface has served its purpose and hands focus back to the game.
    function hideGameModeOverlayIfNoMenu() {
        if (gameModeOverlay.visible && !overlayHost.activeActionMenu)
            root.hideGameModeOverlay()
    }
    // True while the overlay is open over the library only because of another window on the
    // workspace. Omakade had focus then, so closing the overlay gives it back.
    property bool gameModeOverlayFromLibrary: false
    function hideGameModeOverlay() {
        if (!gameModeOverlay.visible)
            return
        const fromLibrary = root.gameModeOverlayFromLibrary
        root.gameModeOverlayFromLibrary = false
        overlayGameModePanel.closeAll()
        gameModeOverlay.visible = false
        if (fromLibrary && GameMode.active && !GameMode.busy) {
            root.requestActivate()
            GameMode.focusWindow()
        }
    }

    // Steam signed out and opened its Refresh Sign In window, which a controller cannot
    // get through. With no game running, the Game Mode controls open in front of it with
    // Restart Steam, which usually signs Steam back in from its saved login.
    // Found while Game Mode was still starting, they open once it has. A Steam game is not
    // Omakade's own process, so the workspace is checked for one first.
    property bool steamSignInPending: false
    property bool steamSignInChecking: false
    function checkSteamSignInControls() {
        root.steamSignInChecking = true
        GameMode.checkWorkspace()
    }
    Connections {
        target: typeof SteamSignIn !== "undefined" ? SteamSignIn : null
        function onFound() {
            root.steamSignInPending = false
            if (root.gameModeGameRunning()) return
            if (!GameMode.active || GameMode.busy) root.steamSignInPending = true
            else root.checkSteamSignInControls()
        }
        function onRestarted(signedIn) {
            root.showToast(signedIn ? "Steam is signed in again."
                                    : "Steam did not sign in again. Sign in on Steam's window.")
        }
    }
    // In front of Steam's window, over the library even when that window took focus from it.
    // Only these controls, opened once no game was found, put Restart Steam first.
    property bool steamSignInNoGame: false
    function openSteamSignInControls() {
        root.steamSignInNoGame = true
        root.openGameModeControlsOver(true)
        if (gameModeOverlay.visible) root.gameModeOverlayFromLibrary = true
    }
    // A restart ends a launch waiting on Steam: start the game again once Steam is back.
    function restartSteamToSignIn() {
        if (LaunchHold.active) LaunchHold.cancel()
        SteamSignIn.restartSteam()
        root.showToast("Restarting Steam…")
    }

    // The shortcut always returns to the desktop or resumes the same session.
    // The controller validates game identity and audio before any park effects.
    function toggleGameMode() {
        GameMode.toggle()
    }
    Connections {
        target: GameMode
        function onStateChanged() {
            if (!GameMode.active) root.hideGameModeOverlay()
            if (!root.steamSignInPending || !GameMode.active || GameMode.busy) return
            root.steamSignInPending = false
            if (SteamSignIn.open && !root.gameModeGameRunning()) root.checkSteamSignInControls()
        }
    }

    // Holds Omakade's place in the desktop layout while its window is in Game Mode, so the
    // other windows stay put and Omakade returns to the same spot. Closing or clicking Leave
    // exits Game Mode cleanly so the user is never stranded on the placeholder.
    property bool gameModePlaceholderVisible: false
    Window {
        id: gameModePlaceholder
        title: "Omakade Game Mode Placeholder"
        transientParent: null
        visible: root.gameModePlaceholderVisible
        width: 640
        height: 480
        color: Theme.background
        onClosing: function(close) {
            if (GameMode.active || GameMode.hasSession || GameMode.busy) {
                close.accepted = false
                if (GameMode.busy) GameMode.exit()
                else root.leaveGameModeOrOpenControls()
            }
        }
        Item {
            anchors.fill: parent
            focus: true
            Keys.onEscapePressed: {
                if (GameMode.busy) GameMode.exit()
                else if (GameMode.active || GameMode.hasSession) root.leaveGameModeOrOpenControls()
            }
            Column {
                anchors.centerIn: parent
                spacing: 12
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: "OMAKADE"
                    color: Theme.foreground
                    font.family: Theme.fontFamily
                    font.pixelSize: 18
                    font.weight: Font.DemiBold
                    font.letterSpacing: 2
                }
                Text {
                    anchors.horizontalCenter: parent.horizontalCenter
                    text: "In Game Mode"
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: 12
                }
                GlassButton {
                    anchors.horizontalCenter: parent.horizontalCenter
                    compact: true
                    text: "RETURN TO DESKTOP"
                    Accessible.name: "Leave Game Mode and return to desktop"
                    onClicked: {
                        if (GameMode.busy) GameMode.exit()
                        else root.leaveGameModeOrOpenControls()
                    }
                }
            }
        }
    }

    // The Game Mode controls over a focused game. A transparent window that a layer-shell
    // overlay surface is made from on first show; on any other platform it stays hidden and
    // the controls fall back to the popup inside this window.
    Window {
        id: gameModeOverlay
        objectName: "gameModeOverlay"
        title: "Omakade Game Mode Controls"
        // A transient child of the main window so the controller focus guard keeps routing
        // input here while this surface holds focus.
        transientParent: root
        flags: Qt.Window | Qt.FramelessWindowHint
        color: "transparent"
        visible: false
        width: root.width
        height: root.height

        Item {
            id: overlayHost
            anchors.fill: parent
            property bool couchMode: true
            property var activeActionMenu: null

            // The overlay's own menus register here; once the last one closes the surface
            // has nothing left to show and hides, handing focus back to the game.
            onActiveActionMenuChanged: Qt.callLater(root.hideGameModeOverlayIfNoMenu)

            function itemWithin(item, container) {
                while (item) {
                    if (item === container) return true
                    item = item.parent
                }
                return false
            }
            function focusWithin(container, forward, preferred) {
                if (!container) return
                if (preferred && itemWithin(preferred, container) && preferred.visible
                        && preferred.enabled) {
                    preferred.forceActiveFocus(forward ? Qt.TabFocusReason
                                                       : Qt.BacktabFocusReason)
                    return
                }
                const current = gameModeOverlay.activeFocusItem
                const origin = itemWithin(current, container) ? current : container
                let candidate = origin.nextItemInFocusChain(forward)
                for (let attempts = 0; candidate && attempts < 300; ++attempts) {
                    if (itemWithin(candidate, container) && candidate.visible && candidate.enabled
                            && candidate.activeFocusOnTab) {
                        candidate.forceActiveFocus(forward ? Qt.TabFocusReason
                                                           : Qt.BacktabFocusReason)
                        return
                    }
                    candidate = candidate.nextItemInFocusChain(forward)
                }
            }
            function collectFocusable(item, out) {
                if (!item || !item.visible || !item.enabled) return
                if (item.activeFocusOnTab) out.push(item)
                for (let index = 0; index < item.children.length; ++index)
                    collectFocusable(item.children[index], out)
            }
            // The overlay menus are vertical, so up and down step through their actions in
            // order rather than the main window's geometry-based search.
            function handleArrowKey(container, event) {
                // Escape and the controller's back button close the top menu. Neither the
                // popup's own Escape handling nor a window shortcut reaches a layer surface,
                // so it is handled here, where every menu passes its keys.
                if (event.key === Qt.Key_Escape) {
                    if (overlayHost.activeActionMenu) overlayHost.activeActionMenu.close()
                    else root.hideGameModeOverlay()
                    event.accepted = true
                    return
                }
                if (event.key !== Qt.Key_Up && event.key !== Qt.Key_Down) return
                const items = []
                collectFocusable(container, items)
                if (items.length === 0) return
                const current = gameModeOverlay.activeFocusItem
                let index = items.indexOf(current)
                if (index < 0) index = event.key === Qt.Key_Down ? -1 : items.length
                index = Math.max(0, Math.min(items.length - 1,
                                             index + (event.key === Qt.Key_Down ? 1 : -1)))
                items[index].forceActiveFocus(Qt.TabFocusReason)
                event.accepted = true
            }
            // Focus belongs to the game whenever the overlay is not open, so there is no
            // surface here to restore it to when a menu closes.
            function focusCurrentSurface() {}
        }

        Rectangle {
            anchors.fill: parent
            color: Qt.alpha(Theme.darkerBackground, 0.72)
        }

        GameModePanel {
            id: overlayGameModePanel
            namePrefix: "overlay"
            host: overlayHost
            anchorItem: overlayHost
            overlayMode: true
            fromLibrary: root.gameModeOverlayFromLibrary
            steamSignInNoGame: root.steamSignInNoGame
            onRestartSteamRequested: root.restartSteamToSignIn()
            onClosed: root.steamSignInNoGame = false
        }
    }

    Connections {
        target: Preferences
        function onSaveFailed(message) { root.showToast(message) }
    }

    function showToast(message) {
        toast.message = message
        toastTimer.restart()
    }

    function filterLabel(prefix, value, available) {
        if (!value || value.length === 0) {
            return available && available.length > 0 ? prefix + " (" + available.length + ")" : prefix
        }
        const shortened = value.length > 16 ? value.substring(0, 15) + "…" : value
        return prefix + ": " + shortened.toUpperCase()
    }

    readonly property bool organizationFiltersActive: Library.completionFilter !== ""
                                                      || Library.collectionFilter !== ""
                                                      || Library.tagFilter !== ""
                                                      || Library.genreFilter !== ""
                                                      || Library.decadeFilter !== ""
                                                      || Library.platformFilter !== "" || Library.reviewFilter !== ""

    // Names the search or filter that produced an empty library, or returns "" when the
    // library itself is empty.
    readonly property string emptySourceFilter: Library.sourceFilters.length === 1 ? Library.sourceFilters[0] : ""

    // The default view with nothing filtered out. When it is empty, as on a first run, the
    // empty state offers to set up sources instead of only a rescan.
    // Owned games that are not installed still count: then installing is the fix, not sources.
    readonly property bool librarySetupAvailable: Library.mode === 0 && root.visibleLibraryFilters.length === 0
                                                  && Library.consoleTitle.length === 0 && root.libraryGameCount === 0
    property int libraryGameCount: Library.sourceModel ? Library.sourceModel.rowCount() : 0
    function updateLibraryGameCount() { root.libraryGameCount = Library.sourceModel ? Library.sourceModel.rowCount() : 0 }
    Connections {
        target: Library.sourceModel
        function onRowsInserted() { root.updateLibraryGameCount() }
        function onRowsRemoved() { root.updateLibraryGameCount() }
        function onModelReset() { root.updateLibraryGameCount() }
    }
    readonly property string guideUrl: "https://github.com/btsouth/omakade/blob/main/docs/GUIDE.md#sources"
    function openSourceSettings() {
        const panel = root.loadSettingsPanel()
        panel.sourceDetail = ""
        panel.section = 0
        root.diagnosticsOpen = true
        panel.startSourceSetup()
    }
    // The search, the sources and each other filter. Sources widen each other, so all of
    // them together count as one filter.
    readonly property var emptyFilterGroups: {
        const result = []
        if (Library.searchText) result.push("Search: " + Library.searchText)
        const sources = Library.sourceFilters
        const emulators = Library.emulatorSources
        if (sources.length === emulators.length && emulators.every(source => sources.indexOf(source) >= 0))
            result.push("Source: Emulated")
        else if (sources.length > 0)
            result.push("Source: " + (sources.length === 1 ? sources[0]
                                      : sources.slice(0, -1).join(", ") + " or " + sources[sources.length - 1]))
        return result.concat(root.activeLibraryFilters.map(filter => filter.label))
    }
    function sourceReportsProblem(source) {
        const sources = {
            "Steam": [SteamLibrary, "steamDetected"], "Lutris": [LutrisLibrary, "lutrisDetected"],
            "GOG": [HeroicLibrary, "gogDetected"], "Heroic": [HeroicLibrary, "heroicDetected"],
            "Faugus": [FaugusLibrary, "faugusDetected"], "RetroArch": [RetroArchLibrary, "retroArchDetected"],
            "PCSX2": [Pcsx2Library, "pcsx2Detected"], "RPCS3": [Rpcs3Library, "rpcs3Detected"],
            "PPSSPP": [PpssppLibrary, "ppssppDetected"], "Ryujinx": [RyujinxLibrary, "ryujinxDetected"],
            "shadPS4": [Shadps4Library, "shadps4Detected"], "Cemu": [CemuLibrary, "cemuDetected"],
            "melonDS": [MelondsLibrary, "melondsDetected"], "Dolphin": [DolphinLibrary, "dolphinDetected"],
            "Xenia": [XeniaLibrary, "xeniaDetected"], "Lichii": [LichiiLibrary, "lichiiDetected"],
            "Kyty": [KytyLibrary, "detected"],
            "Ports": [NativePortLibrary, "detected"], "Battle.net": [BattleNetLibrary, "battleNetDetected"],
            "Game Vibes": [GameVibesLibrary, "detected"],
            "Minecraft": [MinecraftLibrary, "detected"],
            "GeForce NOW": [GeForceNowLibrary, "detected"],
            "Xbox Cloud Gaming": [XboxCloudLibrary, "detected"],
            "Bottles": [BottlesLibrary, "detected"],
            "Itch.io": [ItchLibrary, "detected"],
            "ScummVM": [ScummvmLibrary, "detected"],
            "Xodus Nexus": [XodusLibrary, "xodusDetected"], "Epic Games": [EpicLibrary, "detected"]
        }
        const entry = sources[source]
        const library = entry ? entry[0] : null
        return !!library && (!library[entry[1]] || library.errorText.length > 0)
    }
    // Two or more different filters left nothing to show. A single source that is missing or
    // failed keeps its own explanation instead.
    readonly property bool combinedFiltersEmpty: root.emptyFilterGroups.length > 1
                                                 && !(root.emptySourceFilter !== "" && root.sourceReportsProblem(root.emptySourceFilter))
    // Names every active filter, so an empty result says which combination left nothing to
    // show instead of blaming only the search.
    function combinedFiltersMessage() {
        const labels = root.emptyFilterGroups
        return "Nothing matches " + labels.slice(0, -1).join(", ") + " and " + labels[labels.length - 1]
               + " together. Change one of them, or clear all filters."
    }

    function emptyTitleForFilters() {
        if (root.combinedFiltersEmpty) {
            return "No games match these filters"
        }
        if (Library.searchText !== "") {
            // Favorites and Recent have no chip, so the title names them.
            return (Library.mode === 1 ? "No favorites match \""
                    : Library.mode === 2 ? "No recently played games match \""
                    : "No games match \"") + Library.searchText + "\""
        }
        const active = [Library.completionFilter, Library.collectionFilter, Library.tagFilter, Library.genreFilter, Library.decadeFilter, Library.platformFilter, Library.reviewFilter]
                       .filter(value => value !== "").length
        if (active > 1) {
            return "No games match these filters"
        }
        if (Library.reviewFilter === "identification") return "No games need identification in this view"
        if (Library.reviewFilter === "artwork") return "No games are missing artwork in this view"
        if (Library.reviewFilter === "either") return "No games need review in this view"
        if (["unavailable", "missing-file", "missing-storage", "runtime", "source-error"]
                .includes(Library.reviewFilter)) return "No unavailable games in this view"
        if (Library.genreFilter || Library.decadeFilter || Library.platformFilter) {
            return "No games match these filters"
        }
        if (Library.completionFilter !== "") {
            return "No games marked " + Library.completionFilter.toUpperCase()
        }
        if (Library.collectionFilter !== "") {
            return "Nothing in " + Library.collectionFilter + " yet"
        }
        if (Library.tagFilter !== "") {
            return "No games tagged " + Library.tagFilter
        }
        return ""
    }

    function clearLibraryFilters() {
        Library.sourceFilters = []
        Library.consoleFilter = ""
        Library.mode = 0
        Library.availability = 0
        Library.completionFilter = ""
        Library.collectionFilter = ""
        Library.tagFilter = ""
        Library.genreFilter = ""
        Library.decadeFilter = ""
        Library.platformFilter = ""
        Library.reviewFilter = ""
        Library.searchText = ""
        searchField.clear()
        libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
        libraryView.focusGrid()
    }

    function confirmCollectionDelete() {
        const name = pendingCollectionDelete
        const source = selectedGame.source || ""
        const runner = selectedGame.runner || ""
        const appId = selectedGame.appId || ""
        if (Library.deleteCollection(name)) {
            if (detailOpen) {
                refreshSelected(source, runner, appId)
            }
            showToast("Deleted " + name)
        }
        collectionDeleteOpen = false
        pendingCollectionDelete = ""
    }

    function refreshAfterOrganization() {
        const source = selectedGame.source
        const runner = selectedGame.runner || ""
        const appId = selectedGame.appId
        if (!refreshSelected(source, runner, appId)) {
            closeDetails()
        }
    }

    readonly property bool launchMatchesSelection: launchFeedback.request.gameKey === launchIdentity(selectedGame)
        && launchIdentity(launchFeedback.request.installation || {}) === launchIdentity(selectedInstallation)

    function launchIdentity(game) {
        return JSON.stringify([game.source || "", game.runner || "", game.appId || ""])
    }

    LaunchFeedback {
        id: launchFeedback
        objectName: "launchFeedback"
        reducedMotion: Preferences.reducedMotion
        onDispatchRequested: request => root.dispatchLaunch(request)
    }

    Connections {
        target: LaunchHold
        function onGameClosed() {
            root.showToast(LaunchHold.title + " closed before it opened a window.")
        }
    }

    // Titles of games launched from here, by source and id, for messages about them later.
    property var launchTitles: ({})
    function launchTitleKey(source, appId) {
        return String(source || "") + "\n" + String(appId || "")
    }

    Connections {
        target: Launcher
        function onGameClosedEarly(game) {
            // That launch is over, so Play and the toast stop saying it is opening.
            const launched = launchFeedback.request.installation || {}
            if (launchFeedback.pending && launched.source === game.source && launched.appId === game.appId) {
                if (toastTimer.running && toast.message === launchFeedback.message) toastTimer.stop()
                launchFeedback.cancel()
            }
            root.showLaunchClosed(root.launchTitles[root.launchTitleKey(game.source, game.appId)] || "",
                                  game.logPath || "", game.reason === "notOpened" ? (game.message || "") : "")
        }
    }

    // Says a game closed right after it started, with its log. A Starting screen still
    // waiting for that game would wait for nothing, so it ends.
    function showLaunchClosed(title, logPath, notOpened) {
        if (LaunchHold.active && LaunchHold.title === title) LaunchHold.cancel()
        if (LaunchWatch.active && LaunchWatch.title === title) LaunchWatch.cancel()
        const current = root.activeFocusItem
        launchClosedNotice.anchorItem = current && !root.isWithin(current, launchClosedNotice.contentItem)
            ? current : libraryMoreButton
        launchClosedNotice.gameTitle = title
        launchClosedNotice.logPath = logPath
        launchClosedNotice.notOpened = notOpened || ""
        if (launchClosedNotice.opened) launchClosedNotice.close()
        launchClosedNotice.open()
    }

    Connections {
        target: LaunchWatch
        function onChanged() { if (!LaunchWatch.active) launchFeedback.done() }
        function onTimedOut() {
            root.showToast(LaunchWatch.title + " has not opened a window yet. It may still be starting.")
        }
    }

    // A launch still going out blocks another. One already out and waiting for its game
    // to open only blocks the same game: playing another stops waiting for the first.
    function launchBlocked(gameKey) {
        if (!launchFeedback.pending) return false
        if (!launchFeedback.waiting || launchFeedback.request.gameKey === gameKey) return true
        LaunchWatch.cancel()
        launchFeedback.done()
        return false
    }

    function playSelected() {
        if (launchBlocked(launchIdentity(selectedGame))) { showToast(launchFeedback.message); return }
        launchFeedback.begin({gameKey: launchIdentity(selectedGame),
            title: selectedGame.title, installation: selectedInstallation, art: launchArt(selectedGame)})
    }

    // A --play request, such as Sunshine's, while Game Mode holds launcher windows. It goes
    // out the way Play does, with the launch hold and the Starting screen. False leaves it
    // to the direct launch.
    function playFromRequest(installation) {
        const gameKey = launchIdentity(installation)
        if (!GameMode.active || GameMode.parked || GameMode.busy || !GameMode.holdLaunchers
                || launchBlocked(gameKey)) return false
        return launchFeedback.begin({gameKey: gameKey, title: installation.title || "",
            installation: installation, art: {
                coverPath: String(installation.coverPath || ""),
                heroPath: String(installation.heroPath || ""),
                accentStart: installation.accentStart ? String(installation.accentStart) : "",
                accentEnd: installation.accentEnd ? String(installation.accentEnd) : "",
                coverMark: installation.coverMark || ""
            }})
    }

    // What the Starting screen shows of a game: the details page's cover, backdrop and
    // colours, kept with the launch request as selection can change before dispatch.
    function launchArt(game) {
        const entry = Metadata !== null && Metadata.current ? Metadata.current : ({})
        const screenshot = entry.heroKind === "screenshot" && !entry.identityAmbiguous && !entry.rejected
        return {
            coverPath: String(game.coverPath || ""),
            heroPath: String(game.heroPath || (screenshot ? entry.heroUrl || "" : "")),
            accentStart: game.accentStart ? String(game.accentStart) : "",
            accentEnd: game.accentEnd ? String(game.accentEnd) : "",
            coverMark: game.coverMark || ""
        }
    }

    function dispatchLaunch(request) {
        pendingSaveWarning = ""
        const choice = request.installation
        const installing = choice.installed === false && choice.source === "Steam"
        const openingHeroic = choice.installed === false && choice.source === "Heroic"
        let okay = false
        // In Game Mode a launcher's own windows can wait out of sight until the game opens.
        const holding = !DemoMode && !installing && !openingHeroic && GameMode.active && !GameMode.parked
            && !GameMode.busy && GameMode.holdLaunchers && LaunchHold.begin({title: request.title, source: choice.source,
                                                           appId: choice.appId, installPath: choice.installPath || "",
                                                           launchTarget: choice.launchTarget || ""})
        // A launch hold lists what Steam opened as it started; anything else shows it now,
        // and Steam's next window, such as an install dialog, opens as usual.
        if (holding) launchingGame = Object.assign({title: request.title}, request.art || {})
        GameMode.endSteamHold(!holding)
        if (!DemoMode) {
            root.launchTitles[root.launchTitleKey(choice.source, choice.appId)] = request.title
            // Omakade closes right after this launch, and nothing would keep a log small then.
            Launcher.setKeepLaunchLogs(!(Preferences.closeAfterLaunch && !GameMode.hasSession))
            okay = installing ? Launcher.install(choice.source, choice.appId)
                : openingHeroic ? Launcher.manage(choice.source, choice.appId, choice.flatpak || false, choice.runner || "", "")
                : Launcher.launch(choice.source, choice.appId, choice.flatpak || false,
                                  choice.runner || "", choice.installPath || "", choice.launchTarget || "", choice.system || "")
            // Only this launch went without a log; later ones, such as a --play request, keep it.
            Launcher.setKeepLaunchLogs(true)
        }
        if (holding && okay) LaunchHold.launched(Launcher.lastLaunchedPid())
        else if (holding) LaunchHold.cancel()
        const message = okay
            ? (installing ? "Opening Steam to install " : "Opening ") + request.title
                + (installing ? "" : " in " + choice.source)
            : (DemoMode ? "Demo games cannot be launched" : Launcher.lastError || "Could not open this game. Try again.")
        launchFeedback.finish(okay, pendingSaveWarning ? message + ". " + pendingSaveWarning : message)
        // Xodus Nexus shows nothing while its game starts, which can take a minute: say the
        // game is starting until its window opens. A launch hold says so already.
        if (okay && !holding && !installing && !openingHeroic && choice.source === "Xodus Nexus"
                && LaunchWatch.begin({title: request.title, source: choice.source, appId: choice.appId,
                                      installPath: choice.installPath || "", launchTarget: choice.launchTarget || ""}))
            launchFeedback.wait("Starting " + request.title + ". Xodus Nexus games can take a minute to open.")
        showToast(pendingSaveWarning || message)
        if (okay && !installing && !openingHeroic) {
            // Filters or selection may have changed during the feedback frame.
            Library.recordLaunchByIdentity(choice.source, choice.runner || "", choice.appId)
            // Game Mode keeps the library open so the game returns to it.
            if (Preferences.closeAfterLaunch && !pendingSaveWarning && !GameMode.hasSession) Qt.callLater(Qt.quit)
        }
    }

    function manageSelected() {
        if (Launcher.manage(selectedInstallation.source, selectedInstallation.appId,
                            selectedInstallation.flatpak || false,
                            selectedInstallation.runner || "",
                            selectedInstallation.launchTarget || "")) {
            showToast("Opening " + selectedInstallation.source)
        } else {
            showToast(Launcher.lastError)
        }
    }

    function selectInstallation(installation) {
        selectedInstallation = installation
        if (!DemoMode && installation.source === "Steam") {
            Achievements.load(installation.appId)
            if (SteamAccount) {
                SteamAccount.refreshAchievementsIfStale(installation.appId)
            }
            if (Insights) {
                Insights.loadSteam(installation.appId)
            }
        } else if (!DemoMode && installation.source === "RetroArch") {
            Achievements.load(installation.appId)
            if (RetroAchievements) {
                RetroAchievements.refreshAchievementsIfStale(installation.appId)
            }
            if (Insights) {
                Insights.loadSteam("")
            }
        } else if (!DemoMode && installation.source === "Xodus Nexus") {
            Achievements.load("xodus:" + installation.appId)
            if (XboxAchievements) {
                XboxAchievements.refreshAchievementsIfStale(installation.appId)
            }
            if (Insights) {
                Insights.loadSteam("")
            }
        } else if (!DemoMode && installation.source === "Epic Games") {
            Achievements.load("epic:" + installation.appId)
            if (EpicAchievements) {
                EpicAchievements.refreshAchievementsIfStale(installation.appId)
            }
            if (Insights) {
                Insights.loadSteam("")
            }
        } else {
            Achievements.load("")
            if (Insights) {
                Insights.loadSteam("")
            }
        }
    }

    function refreshSelected(source, runner, appId) {
        const index = Library.indexOf(source, runner || "", appId)
        if (index < 0) {
            return false
        }
        selectedIndex = index
        selectedGame = Library.get(index)
        selectedInstallations = Library.installations(index)
        selectedInstallation = preferredInstallation(selectedInstallations, selectedGame)
        if (!DemoMode) Library.requestDiskUsage(index)
        return true
    }

    function linkCandidate(candidate) {
        const source = selectedGame.source
        const runner = selectedGame.runner || ""
        const appId = selectedGame.appId
        if (Library.linkGames(selectedIndex, candidate.source,
                              candidate.runner || "", candidate.appId)) {
            refreshSelected(source, runner, appId)
            showToast("Installations linked")
            linkDialogOpen = false
        }
    }

    FolderDialog {
        id: romFolderDialog
        title: "Choose a ROM folder"
        onAccepted: Preferences.addRomFolder(selectedFolder, root.romFolderSystems[root.romFolderSystemIndex].id)
    }

    property var libraryEditorInvoker: null
    function dismissLibraryEditor(kind) {
        if (kind === "bulk") {
            Library.clearSelection()
            root.bulkOrganizationOpen = false
        } else root.savedFiltersOpen = false
        const invoker = root.libraryEditorInvoker
        root.libraryEditorInvoker = null
        if (invoker && invoker.visible && invoker.enabled) root.restoreFocus(invoker)
        else Qt.callLater(root.focusCurrentSurface)
    }

    function openBulkOrganization() {
        root.libraryEditorInvoker = root.activeFocusItem
        Library.clearSelection()
        root.bulkOrganizationOpen = true
        Qt.callLater(bulkOrganizationEditor.focusEditor)
    }
    BulkOrganizationEditor {
        id: bulkOrganizationEditor
        objectName: "bulkOrganizationEditor"
        anchors.fill: parent
        z: 87
        visible: root.bulkOrganizationOpen
        couchMode: root.couchMode
        onDismissed: root.dismissLibraryEditor("bulk")
        onTextEntryRequested: (target, title) => root.openCouchTextEntry(target, title, false, "")
    }

    function openStopAll() {
        stopAllPanel.beginAll()
    }

    function openSavedFilters() {
        root.libraryEditorInvoker = root.activeFocusItem
        root.savedFiltersOpen = true
        Qt.callLater(savedFiltersEditor.focusEditor)
    }
    function applySavedFilter(id) {
        const current = Library.get(root.couchMode ? couchLibraryView.currentIndex : libraryView.currentIndex)
        if (!Library.applySavedFilter(id)) return
        searchField.text = Library.searchText
        const found = Library.indexOf(current.source || "", current.runner || "", current.appId || "")
        const index = found >= 0 ? found : Library.rowCount() > 0 ? 0 : -1
        libraryView.currentIndex = index
        couchLibraryView.currentIndex = index
        couchLibraryView.refreshCurrentGame()
        root.savedFiltersOpen = false
        root.libraryEditorInvoker = null
        if (Library.savedFilterMessage) root.showToast(Library.savedFilterMessage)
        Qt.callLater(root.focusCurrentSurface)
    }
    SavedFiltersEditor {
        id: savedFiltersEditor
        objectName: "savedFiltersEditor"
        anchors.fill: parent
        z: 86
        visible: root.savedFiltersOpen
        couchMode: root.couchMode
        onApplyRequested: id => root.applySavedFilter(id)
        onDismissed: root.dismissLibraryEditor("saved")
        onTextEntryRequested: (target, title) => root.openCouchTextEntry(target, title, false, "")
    }

    property var editorInvokers: ({})
    function rememberEditor(kind) { editorInvokers[kind] = root.activeFocusItem }
    function dismissEditor(kind) {
        root[kind + "EditorOpen"] = false
        const invoker = editorInvokers[kind]
        delete editorInvokers[kind]
        if (invoker && invoker.visible && invoker.enabled) root.restoreFocus(invoker)
        else Qt.callLater(root.focusCurrentSurface)
    }
    function openBackupEditor() {
        rememberEditor("backup")
        backupEditorOpen = true
        Qt.callLater(backupEditor.focusEditor)
    }
    function focusGogLibraryPath() { loadSettingsPanel().focusGogFolderField() }
    function removeGogLibraryFolder(path) {
        if (!Preferences.removeGogLibraryPath(path)) root.showToast("Could not remove that folder")
        Qt.callLater(root.focusGogLibraryPath)
    }
    BackupEditor {
        id: backupEditor
        objectName: "backupEditor"
        anchors.fill: parent
        z: 89
        visible: root.backupEditorOpen
        couchMode: root.couchMode
        onDismissed: root.dismissEditor("backup")
        onTextEntryRequested: (target, title) => root.openCouchTextEntry(target, title, false, "")
    }

    function openRepairRelocation(key, suggestedPath) {
        if (!key) return
        root.repairOpen = true
        Qt.callLater(function() { repairPanel.openRelocation(key, suggestedPath || "") })
    }
    function openRepairGame(editKind) {
        const game = LibraryRepair.current
        if (!game || !game.appId) return
        if (editKind && !LibraryRepair.checkpoint(editKind)) return
        if (editKind === "identity" && !LibraryRepair.checkpoint("artwork")) return
        const row = Library.revealGame(game.source, game.runner || "", game.appId)
        if (row < 0) { root.showToast("This installation is no longer available"); return }
        root.repairOpen = false
        root.repairSession = true
        root.openGame(row)
        if (editKind === "identity") Qt.callLater(function() {
            if (detailsLoader.item) detailsLoader.item.openIdentification()
        })
        else if (editKind === "artwork") root.editArtwork()
        else Qt.callLater(function() { if (detailsLoader.item) detailsLoader.item.showLaunchSetup() })
    }
    LibraryRepairPanel {
        id: repairPanel
        anchors.fill: parent
        z: 84
        visible: root.repairOpen
        onDismissed: { root.repairOpen = false; LibraryRepair.pause(); Qt.callLater(root.focusCurrentSurface) }
        onOpenGame: kind => root.openRepairGame(kind)
        onEditManualRequested: appId => {
            root.repairOpen = false
            LibraryRepair.pause()
            Qt.callLater(function() { root.editManualGame(appId) })
        }
        onTextEntryRequested: (target, title, password, placeholder) =>
            root.openCouchTextEntry(target, title, password, placeholder)
    }
    function editArtwork() {
        rememberEditor("artwork")
        artworkEditor.message = ""
        root.artworkEditorOpen = true
        Qt.callLater(artworkEditor.focusEditor)
    }
    ArtworkEditor {
        id: artworkEditor
        objectName: "artworkEditor"
        anchors.fill: parent
        z: 85
        visible: root.artworkEditorOpen
        game: root.selectedGame
        gameRow: root.selectedIndex
        couchMode: root.couchMode
        onDismissed: root.dismissEditor("artwork")
        onArtworkChanged: root.refreshAfterOrganization()
        onTextEntryRequested: (target, title) => root.openCouchTextEntry(target, title, false, "")
    }

    function editManualGame(id) {
        rememberEditor("manual")
        manualEditorOpen = true
        manualEditor.loadDraft(id ? ManualLibrary.get(id) : {})
    }

    ManualGameEditor {
        id: manualEditor
        objectName: "manualGameEditor"
        anchors.fill: parent
        z: 80
        visible: root.manualEditorOpen
        couchMode: root.couchMode
        onTextEntryRequested: (target, title) => root.openCouchTextEntry(target, title, false, "")
        onDismissed: root.dismissEditor("manual")
        onSaved: function(id) {
            root.manualEditorOpen = false
            root.diagnosticsOpen = false
            if (manualEditor.entryId === "") root.clearLibraryFilters()
            const row = Library.indexOf("Manual", "", id)
            if (row >= 0) root.openGame(row)
            else root.closeDetails()
            root.showToast("Manual game saved")
        }
        onRemoved: {
            root.manualEditorOpen = false
            root.closeDetails()
            root.showToast("Removed from Omakade. Game files were kept.")
        }
    }

    FolderDialog {
        id: gogFolderDialog
        title: "Choose a GOG library folder"
        onAccepted: {
            if (!Preferences.addGogLibraryPath(selectedFolder.toString()))
                root.showToast("Could not save that folder")
            Qt.callLater(root.focusCurrentSurface)
        }
        onRejected: Qt.callLater(root.focusCurrentSurface)
    }

    FileDialog {
        id: coverDialog
        title: "Choose cover artwork"
        fileMode: FileDialog.OpenFile
        nameFilters: ["Images (*.jpg *.jpeg *.png *.webp)"]
        onAccepted: {
            if (Library.setCustomCover(root.selectedIndex, selectedFile)) {
                root.refreshAfterOrganization()
                root.showToast("Cover updated")
            } else {
                root.showToast("That image could not be used")
            }
        }
    }

    visible: typeof ColdGameModeRequested === "undefined" || !ColdGameModeRequested
    width: 1380
    height: 880
    minimumWidth: 820
    minimumHeight: 590
    title: "Omakade"
    color: "transparent"

    font.family: Theme.fontFamily

    // Qt offers a window's shortcuts before the focused control sees the key. While the
    // Starting screen covers the library, the library's keys must not act behind it;
    // Escape still goes back, which lets the held windows go.
    readonly property bool windowShortcutsEnabled: !gameModeOverlay.visible && !launchingScreen.visible

    Shortcut {
        sequence: "Ctrl+F"
        enabled: root.windowShortcutsEnabled && (!root.couchTextEntryOpen && !root.detailOpen
                 && (root.navigationContainer() === null || root.navigationContainer() === homeScreen
                     || (root.activeActionMenu && root.activeActionMenu.opened)))
        onActivated: root.openLibrarySearch()
    }
    Shortcut {
        sequence: "F11"
        enabled: root.windowShortcutsEnabled
        onActivated: root.toggleCouchMode()
    }

    Shortcut {
        sequence: "Ctrl+M"
        enabled: root.windowShortcutsEnabled
        onActivated: {
            Preferences.reducedMotion = !Preferences.reducedMotion
            root.showToast(Preferences.reducedMotion ? "Reduced motion enabled" : "Reduced motion disabled")
        }
    }
    Shortcut {
        sequence: "Ctrl+D"
        enabled: root.windowShortcutsEnabled && (!root.couchTextEntryOpen && !couchLibraryView.searchOpen && !root.linkDialogOpen && !root.collectionDeleteOpen
                 && !root.backupEditorOpen && !root.manualEditorOpen && !root.artworkEditorOpen && !root.bulkOrganizationOpen && !root.savedFiltersOpen)
        onActivated: {
            if (root.activeActionMenu && root.activeActionMenu.opened) root.activeActionMenu.close()
            root.diagnosticsOpen = !root.diagnosticsOpen
        }
    }
    Shortcut {
        sequence: "F6"
        enabled: root.windowShortcutsEnabled && (root.navigationContainer() === null)
        onActivated: root.toggleLibraryControls()
    }
    Shortcut {
        objectName: "navigationTabForward"
        sequence: "Tab"
        enabled: root.windowShortcutsEnabled && (root.navigationContainer() !== null)
        onActivated: root.focusWithin(root.navigationContainer(), true)
    }
    Shortcut {
        objectName: "navigationTabBackward"
        sequence: "Shift+Tab"
        enabled: root.windowShortcutsEnabled && (root.navigationContainer() !== null)
        onActivated: root.focusWithin(root.navigationContainer(), false)
    }
    Shortcut {
        sequence: "Up"
        enabled: root.windowShortcutsEnabled && (root.arrowNavigationEnabled(Qt.Key_Up))
        onActivated: root.focusSpatial(root.navigationContainer(), Qt.Key_Up)
    }
    Shortcut {
        sequence: "Down"
        enabled: root.windowShortcutsEnabled && (root.arrowNavigationEnabled(Qt.Key_Down))
        onActivated: root.focusSpatial(root.navigationContainer(), Qt.Key_Down)
    }
    Shortcut {
        sequence: "Left"
        enabled: root.windowShortcutsEnabled && (root.arrowNavigationEnabled(Qt.Key_Left))
        onActivated: root.focusSpatial(root.navigationContainer(), Qt.Key_Left)
    }
    Shortcut {
        sequence: "Right"
        enabled: root.windowShortcutsEnabled && (root.arrowNavigationEnabled(Qt.Key_Right))
        onActivated: root.focusSpatial(root.navigationContainer(), Qt.Key_Right)
    }
    Shortcut {
        sequence: "Escape"
        // Qt also offers this window's shortcuts to the Game Mode overlay, its transient
        // child. Every shortcut here stands aside while it is up; it handles its own keys.
        enabled: !gameModeOverlay.visible
        onActivated: root.goBack()
    }

    Binding {
        target: Controller
        property: "focusNavigation"
        // Describes whether focus is navigating between controls rather than within one.
        value: !gameModeOverlay.visible && !root.couchTextEntryOpen
               && (!root.activeFocusItem || root.activeFocusItem.controllerNavigation !== false)
               && (root.repairOpen || root.backupEditorOpen || root.bulkOrganizationOpen || root.savedFiltersOpen || root.artworkEditorOpen || root.manualEditorOpen || root.detailOpen || root.diagnosticsOpen || root.linkDialogOpen
               || root.collectionDeleteOpen
               || (!root.couchMode && !libraryView.gridFocused))
    }
    Shortcut {
        sequence: "Return"
        enabled: root.windowShortcutsEnabled && (!root.couchMode && root.navigationContainer() === null
                 && libraryView.gridFocused
                 && libraryView.currentIndex >= 0)
        onActivated: root.openGame(libraryView.currentIndex)
    }
    Shortcut {
        sequence: "Enter"
        enabled: root.windowShortcutsEnabled && (!root.couchMode && root.navigationContainer() === null
                 && libraryView.gridFocused
                 && libraryView.currentIndex >= 0)
        onActivated: root.openGame(libraryView.currentIndex)
    }
    Shortcut {
        sequence: "Space"
        enabled: root.windowShortcutsEnabled && (!root.couchMode && root.navigationContainer() === null
                 && libraryView.gridFocused
                 && libraryView.currentIndex >= 0)
        onActivated: root.openGame(libraryView.currentIndex)
    }

    onActiveChanged: {
        if (active) {
            // A window shown from the Launching screen was answered or closed: the
            // library goes back to fullscreen in front of it.
            if (LaunchHold.presented) LaunchHold.returnToLibrary()
            // A game can replace the workspace's fullscreen window. Reassert it
            // when the library regains focus, without raising it over the game.
            // Not while Game Mode is leaving: the window is on its way back to the desktop.
            if (root.gameModeActive && !GameMode.busy && root.visibility !== Window.FullScreen) {
                root.showFullScreen()
            }
            Qt.callLater(root.focusCurrentSurface)
        }
    }
    onClosing: function(close) {
        close.accepted = true
        // Quitting closes this window, and a session cannot put back a window that is gone,
        // so Game Mode ends first.
        if (GameMode.hasSession || GameMode.busy) GameMode.shutdown()
        Qt.quit()
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0.0; color: Qt.alpha(Theme.darkerBackground, Theme.surfaceAlpha) }
            GradientStop { position: 0.48; color: Qt.alpha(Theme.darkerBackground, Theme.surfaceAlpha * 0.88) }
            GradientStop { position: 1.0; color: Qt.alpha(Theme.darkerBackground, Theme.surfaceAlpha) }
        }
    }

    Rectangle {
        width: root.width * 0.52
        height: width
        radius: width / 2
        x: root.width * 0.62
        y: -height * 0.62
        color: Qt.alpha(Theme.accent, 0.10)
    }

    Rectangle {
        width: root.width * 0.42
        height: width
        radius: width / 2
        x: -width * 0.48
        y: root.height * 0.48
        color: Qt.alpha(Theme.green, 0.055)
    }

    Item {
        id: librarySurface
        anchors.fill: parent
        opacity: root.detailOpen ? 0 : 1
        scale: root.detailOpen ? 0.985 : 1
        visible: !root.homeOpen && !root.statsOpen && !root.couchMode && opacity > 0
        enabled: !root.couchMode && !root.detailOpen

        // Arrow keys move between the filters and toolbar controls, and Down with nothing
        // below drops back into the game grid. Controller directions take the same path.
        Keys.onPressed: function(event) {
            if (root.navigationContainer() !== null || libraryView.gridFocused) {
                return
            }
            if (event.key !== Qt.Key_Up && event.key !== Qt.Key_Down
                    && event.key !== Qt.Key_Left && event.key !== Qt.Key_Right) {
                return
            }
            if (!root.focusSpatial(librarySurface, event.key) && event.key === Qt.Key_Down) {
                libraryView.focusGrid()
            }
            event.accepted = true
        }

        Behavior on opacity {
            enabled: !Preferences.reducedMotion
            NumberAnimation { duration: 150 }
        }
        Behavior on scale {
            enabled: !Preferences.reducedMotion
            NumberAnimation { duration: 180; easing.type: Easing.OutCubic }
        }

        AppHeader {
            id: libraryAppHeader
            objectName: "libraryAppHeader"
            current: "library"
            contentFocusTarget: searchField
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.topMargin: 24
            anchors.leftMargin: Math.max(22, root.width * 0.032)
            anchors.rightMargin: Math.max(22, root.width * 0.032)
            height: implicitHeight
            onHomeRequested: {
                    root.statsOpen = false
                    root.homeOpen = true
                    Qt.callLater(homeScreen.focusHome)
                }
                onLibraryRequested: {
                    root.homeOpen = false
                    root.statsOpen = false
                    Qt.callLater(root.focusLibrary)
                }
                onStatsRequested: {
                    root.homeOpen = false
                    root.statsOpen = true
                    Qt.callLater(function() {
                        if (statsLoader.item) statsLoader.item.focusStats()
                    })
                }
                onSettingsRequested: root.diagnosticsOpen = true
                onCouchRequested: root.setCouchMode(true)
        }

        ColumnLayout {
            anchors.left: parent.left
            anchors.right: parent.right
            anchors.bottom: parent.bottom
            anchors.top: libraryAppHeader.bottom
            anchors.leftMargin: Math.max(22, root.width * 0.032)
            anchors.rightMargin: Math.max(22, root.width * 0.032)
            anchors.topMargin: 20
            anchors.bottomMargin: 16
            spacing: 20

            GridLayout {
                objectName: "libraryQueryBar"
                Layout.fillWidth: true
                columns: root.width < 720 ? 1 : 2
                columnSpacing: 12
                rowSpacing: 8
                Row {
                    spacing: 5
                    visible: root.width >= 1040

                    GlassButton {
                        id: allModeButton
                        objectName: "allModeButton"
                        property Item controllerDownTarget: sourcesMenuButton
                        text: "ALL"
                        compact: true
                        selectable: true
                        selected: Library.mode === 0
                        onClicked: {
                            Library.mode = 0
                        }
                    }
                    GlassButton {
                        id: favoritesModeButton
                        objectName: "favoritesModeButton"
                        property Item controllerDownTarget: filtersMenuButton
                        text: "FAVORITES"
                        compact: true
                        selectable: true
                        selected: Library.mode === 1
                        onClicked: {
                            Library.mode = 1
                        }
                    }
                    GlassButton {
                        id: recentModeButton
                        objectName: "recentModeButton"
                        property Item controllerDownTarget: sortButton
                        property Item controllerRightTarget: searchField
                        text: "RECENT"
                        compact: true
                        selectable: true
                        selected: Library.mode === 2
                        onClicked: {
                            Library.mode = 2
                        }
                    }

                }
                RowLayout {
                    Layout.fillWidth: true
                    visible: root.width < 1040
                    spacing: 6
                    GlassButton {
                        id: narrowAllModeButton
                        objectName: "narrowAllModeButton"
                        property Item controllerDownTarget: root.width < 720 ? searchField : sourcesMenuButton
                        text: "ALL"
                        compact: true
                        selectable: true
                        selected: Library.mode === 0
                        onClicked: {
                            Library.mode = 0
                        }
                    }
                    GlassButton {
                        id: narrowFavoritesModeButton
                        objectName: "narrowFavoritesModeButton"
                        property Item controllerDownTarget: root.width < 720 ? searchField : filtersMenuButton
                        text: "FAVORITES"
                        compact: true
                        selectable: true
                        selected: Library.mode === 1
                        onClicked: {
                            Library.mode = 1
                        }
                    }
                    GlassButton {
                        id: narrowRecentModeButton
                        objectName: "narrowRecentModeButton"
                        property Item controllerRightTarget: root.width >= 720 ? searchField : null
                        property Item controllerDownTarget: root.width < 720 ? searchField : sortButton
                        text: "RECENT"
                        compact: true
                        selectable: true
                        selected: Library.mode === 2
                        onClicked: {
                            Library.mode = 2
                        }
                    }


                }
                TextField {
                    id: searchField
                    objectName: "searchField"
                    property bool controllerNavigation: TextEntry.keyboardNeeded
                    // Allow arrows from surrounding controls to enter Search while
                    // keeping Left and Right available for editing its text.
                    property bool spatialFocusDestination: true
                    Layout.fillWidth: true
                    Layout.preferredWidth: 220
                    Layout.minimumWidth: 140
                    Layout.preferredHeight: UiMetrics.controlHeight
                    placeholderText: "Search games"
                    color: Theme.foreground
                    placeholderTextColor: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.body
                    leftPadding: 36
                    rightPadding: searchFieldClear.visible ? searchFieldClear.reservedWidth : 12
                    selectByMouse: true
                    focus: false
                    property Item controllerUpTarget: root.width < 720 ? narrowRecentModeButton : null
                    property Item controllerLeftTarget: root.width >= 1040
                                                        ? recentModeButton : narrowRecentModeButton
                    property Item controllerRightTarget: searchFieldClear.visible ? searchFieldClear : null
                    FieldClearButton { id: searchFieldClear; field: searchField }

                    function acceptInput(event) { root.handleCouchTextEntry(event, searchField, "SEARCH GAMES", false, "Search games") }
                    function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                    Keys.onReturnPressed: event => acceptInput(event)
                    Keys.onEnterPressed: event => root.handleCouchTextEntry(event, searchField, "SEARCH GAMES", false, "Search games")
                    Accessible.name: "Search games"
                    Accessible.description: "Search the current game library"

                    onTextChanged: {
                        Library.searchText = text
                        libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                    }
                    Keys.onEscapePressed: function(event) {
                        if (text.length > 0) {
                            clear()
                        }
                        libraryView.focusGrid()
                        event.accepted = true
                    }

                    function navigateDownInput(event) {
                        libraryView.focusGrid()
                        event.accepted = true
                    }
                    function controllerDown() { const action = { accepted: false }; navigateDownInput(action); return action.accepted }
                    Keys.onDownPressed: event => navigateDownInput(event)

                    background: Rectangle {
                        radius: Math.max(5, Theme.cornerRadius)
                        color: Qt.alpha(Theme.foreground, searchField.activeFocus ? 0.075 : 0.045)
                        border.width: 1
                        border.color: Qt.alpha(Theme.foreground, 0.15)

                        FocusRing { shown: searchField.activeFocus }
                    }

                    Text {
                        anchors.left: parent.left
                        anchors.leftMargin: 13
                        anchors.verticalCenter: parent.verticalCenter
                        text: "⌕"
                        color: searchField.activeFocus ? Theme.accent : Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.scaled(15)
                    }
                }
            }

            Flow {
                Layout.fillWidth: true
                spacing: 8
                GlassButton {
                    id: sourcesMenuButton; objectName: "sourcesMenuButton"
                    readonly property int chipCount: root.visibleLibraryFilters.filter(chip => chip.key === "sourceFilters").length
                    compact: true; text: chipCount ? "SOURCES (" + chipCount + ")" : "SOURCES"
                    selected: Library.sourceFilters.length > 0
                    onClicked: librarySources.open()
                }
                GlassButton {
                    id: filtersMenuButton; objectName: "filtersMenuButton"
                    compact: true; text: root.activeLibraryFilters.length ? "FILTERS (" + root.activeLibraryFilters.length + ")" : "FILTERS"
                    selected: root.activeLibraryFilters.length > 0
                    onClicked: libraryFilters.open()
                }
                GlassButton {
                    id: sortButton
                    property Item controllerLeftTarget: filtersMenuButton
                    property Item controllerRightTarget: viewMenuButton
                    objectName: "sortButton"
                    compact: true
                    text: Library.mode === 2 ? "SORT: RECENT" : Library.sortMode === 0 ? "SORT: TITLE" : Library.sortMode === 1 ? "SORT: RECENT" : Library.sortMode === 2 ? "SORT: PLAYTIME" : Library.sortMode === 3 ? "SORT: RATING" : Library.sortMode === 4 ? "SORT: POPULARITY" : Library.sortMode === 5 ? "SORT: INSTALLED" : "SORT: SIZE"
                    onClicked: librarySort.open()
                }
                GlassButton {
                    id: viewMenuButton; objectName: "viewMenuButton"
                    text: Library.hasConsoleCards
                          ? (Library.expandConsoles ? "VIEW: GAMES" : "VIEW: CONSOLES")
                          : "VIEW: COVERS"
                    compact: true
                    onClicked: libraryViewMenu.open()
                }
                GlassButton {
                    id: libraryMoreButton
                    property Item controllerLeftTarget: viewMenuButton
                    property Item controllerUpTarget: searchField
                    objectName: "libraryMoreButton"
                    text: "MORE"; compact: true
                    onClicked: libraryActions.open()
                }
                Text {
                    text: root.libraryScanning ? "SCANNING…" : Counts.text(libraryView.count, "GAME", "GAMES")
                    color: Theme.mutedText; font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting
                    height: 34; verticalAlignment: Text.AlignVCenter
                }

            }

            Flow {
                Layout.fillWidth: true
                spacing: 6
                visible: root.visibleLibraryFilters.length > 0
                Repeater {
                    model: root.visibleLibraryFilters
                    GlassButton {
                        required property var modelData
                        objectName: modelData.key === "searchText" ? "librarySearchFilterChip"
                                    : modelData.key === "sourceFilters" ? "sourceFilterChip" : ""
                        compact: true
                        maximumLabelWidth: Math.max(80, librarySurface.width - 100)
                        text: modelData.label + " ×"
                        Accessible.name: "Remove " + modelData.label + " filter"
                        onClicked: {
                            // Queue the focus move first: clearing the filter removes this chip,
                            // and ids are out of reach once its delegate is gone.
                            Qt.callLater(filtersMenuButton.forceActiveFocus)
                            if (modelData.key === "searchText") { searchField.clear(); Library.searchText = "" }
                            else if (modelData.key === "sourceFilters")
                                Library.sourceFilters = Library.sourceFilters.filter(source => modelData.sources.indexOf(source) < 0)
                            else Library[modelData.key] = modelData.empty
                        }
                    }
                }
                GlassButton {
                    objectName: "clearAllLibraryFiltersButton"
                    text: "CLEAR ALL"; compact: true
                    onClicked: { root.clearLibraryFilters(); filtersMenuButton.forceActiveFocus() }
                }
            }
            RowLayout {
                Layout.fillWidth: true
                visible: Library.consoleTitle.length > 0
                spacing: 8
                GlassButton {
                    objectName: "consoleBackButton"
                    compact: true
                    text: "BACK"
                    onClicked: root.leaveConsole()
                }
                Text {
                    textFormat: Text.PlainText
                    text: Library.consoleTitle
                    color: Theme.foreground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.scaled(16)
                    font.weight: Font.DemiBold
                }
                Item { Layout.fillWidth: true }
            }

            Rectangle {
                id: libraryGamingSetupBanner
                objectName: "libraryGamingSetupBanner"
                Layout.fillWidth: true
                visible: GamingSetup !== null && GamingSetup.showBanner
                implicitHeight: setupBannerRow.implicitHeight + 18
                radius: 10
                color: Qt.alpha(Theme.accent, 0.10)
                border.color: Qt.alpha(Theme.accent, 0.35)
                border.width: 1

                RowLayout {
                    id: setupBannerRow
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.margins: 10
                    spacing: 10
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 2
                        Text {
                            textFormat: Text.PlainText
                            text: "FINISH GAMING SETUP"
                            color: Theme.accent
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.label
                            font.weight: Font.Bold
                        }
                        Text {
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            wrapMode: Text.Wrap
                            text: "Bind Super + Ctrl + G, enable the controller Home button, turn on Highlights, or install Omarchy gaming tools."
                            color: Theme.foreground
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.supporting
                        }
                    }
                    GlassButton {
                        objectName: "libraryOpenGamingSetupButton"
                        compact: true
                        primary: true
                        text: "SET UP GAMING"
                        onClicked: if (GamingSetup) GamingSetup.openPanel()
                    }
                    GlassButton {
                        objectName: "libraryDismissGamingSetupButton"
                        compact: true
                        text: "DISMISS"
                        onClicked: if (GamingSetup) GamingSetup.dismissBanner()
                    }
                }
            }

            LibraryView {
                id: libraryView
                objectName: "libraryView"
                Layout.fillWidth: true
                Layout.fillHeight: true
                libraryModel: Library
                scanning: root.libraryScanning
                filtersActive: root.visibleLibraryFilters.length > 0
                setupAvailable: root.librarySetupAvailable
                onClearFiltersRequested: root.clearLibraryFilters()
                onSetupRequested: root.openSourceSettings()
                onGuideRequested: Qt.openUrlExternally(root.guideUrl)
                emptyTitle: root.emptyTitleForFilters() !== "" ? root.emptyTitleForFilters()
                            : root.emptySourceFilter === "GOG" && HeroicLibrary && !HeroicLibrary.gogDetected
                            ? "GOG was not found"
                            : root.emptySourceFilter === "Heroic" && HeroicLibrary && !HeroicLibrary.heroicDetected
                            ? "Heroic was not found"
                            : root.emptySourceFilter === "Faugus" && FaugusLibrary && !FaugusLibrary.faugusDetected
                            ? "Faugus was not found"
                            : root.emptySourceFilter === "RetroArch" && RetroArchLibrary && !RetroArchLibrary.retroArchDetected
                            ? "RetroArch was not found"
                            : root.emptySourceFilter === "PCSX2" && Pcsx2Library && !Pcsx2Library.pcsx2Detected
                            ? "PCSX2 was not found"
                            : root.emptySourceFilter === "RPCS3" && Rpcs3Library && !Rpcs3Library.rpcs3Detected
                            ? "RPCS3 was not found"
                            : root.emptySourceFilter === "PPSSPP" && PpssppLibrary && !PpssppLibrary.ppssppDetected
                            ? "PPSSPP was not found"
                            : root.emptySourceFilter === "Ryujinx" && RyujinxLibrary && !RyujinxLibrary.ryujinxDetected
                            ? "Ryujinx was not found"
                            : root.emptySourceFilter === "shadPS4" && Shadps4Library && !Shadps4Library.shadps4Detected
                            ? "shadPS4 was not found"
                            : root.emptySourceFilter === "Cemu" && CemuLibrary && !CemuLibrary.cemuDetected
                            ? "Cemu was not found"
                            : root.emptySourceFilter === "melonDS" && MelondsLibrary && !MelondsLibrary.melondsDetected
                            ? "melonDS was not found"
                            : root.emptySourceFilter === "Xenia" && XeniaLibrary && !XeniaLibrary.xeniaDetected
                            ? "Xenia was not found"
                            : root.emptySourceFilter === "Lichii" && LichiiLibrary && !LichiiLibrary.lichiiDetected
                            ? "Lichii was not found"
                            : root.emptySourceFilter === "Kyty" && KytyLibrary && !KytyLibrary.detected
                            ? "Kyty was not found"
                            : root.emptySourceFilter === "Ports" && NativePortLibrary && !NativePortLibrary.detected
                            ? "No native ports were found"
                            : root.emptySourceFilter === "Game Vibes" && GameVibesLibrary && !GameVibesLibrary.detected
                            ? "Game Vibes was not found"
                            : root.emptySourceFilter === "Dolphin" && DolphinLibrary && !DolphinLibrary.dolphinDetected
                            ? "Dolphin was not found"
                            : root.emptySourceFilter === "Battle.net" && BattleNetLibrary && !BattleNetLibrary.battleNetDetected
                            ? "Battle.net was not found"
                            : root.emptySourceFilter === "Xodus Nexus" && XodusLibrary && !XodusLibrary.xodusDetected
                            ? "Xodus Nexus was not found"
                            : root.emptySourceFilter === "Epic Games" && EpicLibrary && !EpicLibrary.detected
                            ? "The Epic Games launcher was not found"
                            : root.emptySourceFilter === "Lutris" && LutrisLibrary && !LutrisLibrary.lutrisDetected
                            ? "Lutris was not found"
                            : root.emptySourceFilter === "Steam" && SteamLibrary && !SteamLibrary.steamDetected
                              ? "Steam was not found"
                              : Library.mode === 1 ? "No favorites in this view"
                              : Library.mode === 2 ? "No recently played games in this view"
                              : Library.mode === 3 ? "No hidden games"
                              : Library.availability === 2 ? "No games ready to install"
                              : Library.availability === 1 ? "No games in this library"
                              : root.librarySetupAvailable ? "Set up your library"
                              : "No installed games"
                emptyMessage: root.combinedFiltersEmpty
                              ? root.combinedFiltersMessage()
                              : Library.searchText !== "" && (Library.mode === 1 || Library.mode === 2)
                              ? "Try a different search, or choose All to search the whole library."
                              : Library.searchText !== ""
                              ? "Try a different search, or clear it to see the whole library."
                              : root.organizationFiltersActive
                              ? "Clear or change these filters to see more games."
                              : root.emptySourceFilter === "Faugus" && FaugusLibrary && FaugusLibrary.errorText.length > 0
                              ? FaugusLibrary.errorText
                              : root.emptySourceFilter === "RetroArch" && RetroArchLibrary && RetroArchLibrary.errorText.length > 0
                              ? RetroArchLibrary.errorText
                              : root.emptySourceFilter === "PCSX2" && Pcsx2Library && Pcsx2Library.errorText.length > 0
                              ? Pcsx2Library.errorText
                              : root.emptySourceFilter === "RPCS3" && Rpcs3Library && Rpcs3Library.errorText.length > 0
                              ? Rpcs3Library.errorText
                              : root.emptySourceFilter === "PPSSPP" && PpssppLibrary && PpssppLibrary.errorText.length > 0
                              ? PpssppLibrary.errorText
                              : root.emptySourceFilter === "Ryujinx" && RyujinxLibrary && RyujinxLibrary.errorText.length > 0
                              ? RyujinxLibrary.errorText
                              : root.emptySourceFilter === "shadPS4" && Shadps4Library && Shadps4Library.errorText.length > 0
                              ? Shadps4Library.errorText
                              : root.emptySourceFilter === "Cemu" && CemuLibrary && CemuLibrary.errorText.length > 0
                              ? CemuLibrary.errorText
                              : root.emptySourceFilter === "melonDS" && MelondsLibrary && MelondsLibrary.errorText.length > 0
                              ? MelondsLibrary.errorText
                              : root.emptySourceFilter === "Xenia" && XeniaLibrary && XeniaLibrary.errorText.length > 0
                              ? XeniaLibrary.errorText
                              : root.emptySourceFilter === "Lichii" && LichiiLibrary && LichiiLibrary.errorText.length > 0
                              ? LichiiLibrary.errorText
                              : root.emptySourceFilter === "Kyty" && KytyLibrary && KytyLibrary.errorText.length > 0
                              ? KytyLibrary.errorText
                              : root.emptySourceFilter === "Ports" && NativePortLibrary && NativePortLibrary.errorText.length > 0
                              ? NativePortLibrary.errorText
                              : root.emptySourceFilter === "Game Vibes" && GameVibesLibrary && GameVibesLibrary.errorText.length > 0
                              ? GameVibesLibrary.errorText
                              : root.emptySourceFilter === "Dolphin" && DolphinLibrary && DolphinLibrary.errorText.length > 0
                              ? DolphinLibrary.errorText
                              : root.emptySourceFilter === "GOG" && HeroicLibrary && HeroicLibrary.errorText.length > 0
                              ? HeroicLibrary.errorText
                              : root.emptySourceFilter === "Heroic" && HeroicLibrary && HeroicLibrary.errorText.length > 0
                              ? HeroicLibrary.errorText
                              : root.emptySourceFilter === "Lutris" && LutrisLibrary && LutrisLibrary.errorText.length > 0
                              ? LutrisLibrary.errorText
                              : root.emptySourceFilter === "Battle.net" && BattleNetLibrary && BattleNetLibrary.errorText.length > 0
                              ? BattleNetLibrary.errorText
                              : root.emptySourceFilter === "Xodus Nexus" && XodusLibrary && XodusLibrary.errorText.length > 0
                              ? XodusLibrary.errorText
                              : root.emptySourceFilter === "Epic Games" && EpicLibrary && EpicLibrary.errorText.length > 0
                              ? EpicLibrary.errorText
                              : (Library.sourceFilters.length === 0 || Library.sourceFilters.indexOf("Steam") >= 0)
                                && SteamLibrary && SteamLibrary.errorText.length > 0
                                ? SteamLibrary.errorText
                                : Library.mode === 1 ? "Mark games as favorites from their details, or change this view to see more games."
                                : Library.mode === 2 ? "Games you play appear here when they match this view."
                                : root.librarySetupAvailable
                                ? "Omakade finds games in your launchers, emulators and ROM folders. Choose your sources in Settings, then rescan."
                                : "Install a game in Steam, GOG, Lutris, Heroic, Faugus, RetroArch, PCSX2, RPCS3, PPSSPP, Ryujinx, shadPS4, Cemu, melonDS, Dolphin, Battle.net, Xodus Nexus, or Epic Games, then rescan your library."
                onGameActivated: index => root.openGame(index)
                onFavoriteToggled: index => Library.toggleFavorite(index)
                onCoverRequested: function(source, appId) {
            // Demo and UI fixtures use local artwork only. A DNS lookup can
            // otherwise keep Qt's worker pool alive after the test exits.
            if (DemoMode) return
                    if (source === "Steam" && SteamLibrary) {
                        SteamLibrary.requestCover(appId)
                    } else if (source === "Battle.net" && BattleNetLibrary) {
                        BattleNetLibrary.requestCover(appId)
                    } else if (source === "RetroArch" && RetroArchLibrary) {
                        RetroArchLibrary.requestCover(appId)
                    } else if (source === "Dolphin" && DolphinLibrary) {
                        DolphinLibrary.requestCover(appId)
                    }
                }
                onRefreshRequested: {
                    root.rescanLibraries()
                }
                onFocusAboveRequested: root.focusAboveGrid()
            }
        }
    }

    Binding { target: Home; property: "active"; value: root.homeOpen }
    Binding { target: Stats; property: "active"; value: root.statsOpen }
    // The stats screen is loaded the first time it is opened rather than with the window: it and
    // the card it can write are a large slice of the QML, and the startup benchmark holds the first
    // frame to a budget, so a view nobody has opened must not be paid for on every launch. The
    // screen stays loaded once it has been seen.
    property bool statsLoaded: false
    property string pendingCardExport: ""
    property bool pendingCardPreview: false
    onStatsOpenChanged: {
        if (root.statsOpen) root.statsLoaded = true
    }
    Loader {
        id: statsLoader
        objectName: "statsLoader"
        anchors.fill: parent
        active: root.statsLoaded
        source: "screens/StatsScreen.qml"
        visible: root.statsOpen && !root.detailOpen
        // Above the couch library, which is a later sibling and would otherwise paint over it.
        z: 12
        onLoaded: {
            item.couchMode = Qt.binding(function() { return root.couchMode })
            item.currentView = StatsFixtureView
            if (root.pendingCardPreview) {
                root.pendingCardPreview = false
                item.openCardPreview()
            }
            if (root.pendingCardExport.length > 0) {
                const path = root.pendingCardExport
                root.pendingCardExport = ""
                item.exportCard(path)
            }
            if (root.statsOpen) {
                Qt.callLater(function() {
                    if (root.statsOpen && statsLoader.item) statsLoader.item.focusStats()
                })
            }
        }
        Connections {
            target: statsLoader.item
            function onHomeRequested() {
                root.statsOpen = false
                root.homeOpen = true
                Qt.callLater(homeScreen.focusHome)
            }
            function onLibraryRequested() {
                root.statsOpen = false
                root.homeOpen = false
                Qt.callLater(root.focusLibrary)
            }
            function onStatsRequested() {
                Qt.callLater(function() { if (statsLoader.item) statsLoader.item.focusStats() })
            }
            function onSettingsRequested() { root.diagnosticsOpen = true }
            function onCouchRequested() { root.setCouchMode(true) }
        }
    }
    HomeScreen {
        id: homeScreen
        objectName: "homeScreen"
        launchBusy: launchFeedback.pending && launchFeedback.request.gameKey === root.launchIdentity(homeScreen.featured)
        launchBusyText: launchFeedback.busyText
        anchors.fill: parent
        visible: root.homeOpen && !root.detailOpen
        couchMode: root.couchMode
        onHomeRequested: Qt.callLater(homeScreen.focusHome)
        onLibraryRequested: { root.homeOpen = false; root.statsOpen = false; Qt.callLater(root.focusLibrary) }
        onStatsRequested: {
            root.homeOpen = false
            root.statsOpen = true
            Qt.callLater(function() { if (statsLoader.item) statsLoader.item.focusStats() })
        }
        onSettingsRequested: root.diagnosticsOpen = true
        onSourcesRequested: root.openSourceSettings()
        onGuideRequested: Qt.openUrlExternally(root.guideUrl)
        onCouchRequested: root.setCouchMode(true)
        onBrowseRequested: (kind, value) => {
            if (kind === "saved") {
                if (Library.applySavedFilter(value)) {
                    root.homeOpen = false
                    Qt.callLater(root.focusLibrary)
                } else root.showToast(Library.savedFilterMessage || "Could not open saved view")
                return
            }
            root.clearLibraryFilters()
            Library.searchText = ""
            Library.sourceFilters = kind === "source" ? [value] : []
            Library.consoleFilter = kind === "console" ? value : ""
            Library.showHidden = false
            // Recent orders itself by last played, so the saved library sort stays as it is.
            Library.mode = kind === "favorites" ? 1 : kind === "recent" ? 2 : 0
            Library.availability = 0
            Library.completionFilter = kind === "backlog" ? "backlog" : ""
            Library.collectionFilter = kind === "collection" ? value : ""
            root.homeOpen = false
            Qt.callLater(root.focusLibrary)
        }
        function selectHomeGame(game, action) {
            root.homeReturnAction = action || "tile"
            root.homeReturnIdentity = homeScreen.focusKey(game)
            root.homeLibraryState = Library.filterState()
            const row = Library.revealGame(game.source, game.runner || "", game.appId)
            if (row >= 0) {
                root.openGame(row)
                return true
            }
            Library.applyFilterState(root.homeLibraryState)
            root.homeLibraryState = null
            root.showToast("This game is no longer available")
            return false
        }
        onGameRequested: (game, action) => selectHomeGame(game, action)
        onPlayRequested: game => {
            if (root.launchBlocked(root.launchIdentity(game))) root.showToast(launchFeedback.message)
            else if (selectHomeGame(game, "play")) root.playSelected()
        }
    }

    CouchLibraryView {
        id: couchLibraryView
        objectName: "couchLibrary"
        anchors.fill: parent
        visible: !root.homeOpen && root.couchMode && !root.detailOpen
        enabled: visible && root.navigationContainer() === null
        libraryModel: Library
        scanning: root.libraryScanning
        viewOverride: CouchLibraryViewOverride
        modelActive: root.couchMode
        sourceRegistry: root.sourceRegistry

        onGameActivated: index => root.openGame(index)
        onFavoriteToggled: function(index) {
            Library.toggleFavorite(index)
            couchLibraryView.refreshCurrentGame()
        }
        onOrganizeRequested: root.openBulkOrganization()
        onSavedFiltersRequested: root.openSavedFilters()
        onRandomRequested: root.pickRandomGame()
        onSettingsRequested: root.diagnosticsOpen = true
        onStatsRequested: {
            root.statsOpen = true
            Qt.callLater(function() {
                if (statsLoader.item) statsLoader.item.focusStats()
            })
        }
        onHomeRequested: { root.homeOpen = true; Qt.callLater(homeScreen.focusHome) }
        onDesktopRequested: root.setCouchMode(false)
        onCoverRequested: function(source, appId) {
            // Demo and UI fixtures use local artwork only. A DNS lookup can
            // otherwise keep Qt's worker pool alive after the test exits.
            if (DemoMode) return
            if (source === "Steam" && SteamLibrary) {
                SteamLibrary.requestCover(appId)
            } else if (source === "Battle.net" && BattleNetLibrary) {
                BattleNetLibrary.requestCover(appId)
            } else if (source === "RetroArch" && RetroArchLibrary) {
                RetroArchLibrary.requestCover(appId)
            } else if (source === "Dolphin" && DolphinLibrary) {
                DolphinLibrary.requestCover(appId)
            }
        }
    }

    Loader {
        id: detailsLoader
        onLoaded: Qt.callLater(function() {
            if (root.detailOpen && detailsLoader.item) detailsLoader.item.focusPrimary()
        })
        anchors.fill: parent
        active: root.detailOpen
        opacity: root.detailOpen ? 1 : 0
        asynchronous: false

        Behavior on opacity {
            enabled: !Preferences.reducedMotion
            NumberAnimation { duration: 170 }
        }

        sourceComponent: GameDetails {
            game: root.selectedGame
            launchBusy: launchFeedback.pending && root.launchMatchesSelection
            launchBusyText: launchFeedback.busyText
            launchMessage: root.launchMatchesSelection ? launchFeedback.message : ""
            launchFailed: launchFeedback.failed
            installations: root.selectedInstallations
            selectedInstallation: root.selectedInstallation
            couchMode: root.couchMode
            navigationEnabled: !root.gameModeNavigationRestoring && !root.activeActionMenu && !root.backupEditorOpen && !root.bulkOrganizationOpen && !root.savedFiltersOpen && !root.artworkEditorOpen && !root.manualEditorOpen && !root.linkDialogOpen && !root.diagnosticsOpen
                               && !root.collectionDeleteOpen
            onBackRequested: root.closeDetails()
            onRelocationRequested: key => root.openRepairRelocation(key, "")
            onFavoriteRequested: {
                Library.toggleFavorite(root.selectedIndex)
                // The favorite filter can drop or move the row, so find the game again by identity.
                root.refreshAfterOrganization()
            }
            onManualEditRequested: root.editManualGame(root.selectedInstallation.appId)
            onPlayRequested: root.playSelected()
            onManageRequested: root.manageSelected()
            onInstallationSelected: installation => root.selectInstallation(installation)
            onPreferredInstallationRequested: {
                const choice = root.selectedInstallation
                if (Library.setPreferredInstallation(root.selectedIndex, choice.source,
                                                     choice.runner || "", choice.appId)) {
                    root.selectedInstallations = Library.installations(root.selectedIndex)
                    root.selectInstallation(root.preferredInstallation(root.selectedInstallations,
                                                                       root.selectedGame))
                    root.showToast("Default installation saved")
                    Qt.callLater(root.focusCurrentSurface)
                } else {
                    root.showToast("Could not save the default installation")
                }
            }
            onLinkRequested: {
                linkSearch.text = root.selectedGame.title
                root.linkResults = Library.linkCandidates(root.selectedIndex, linkSearch.text)
                root.linkDialogOpen = true
            }
            onUnlinkRequested: {
                const source = root.selectedGame.source
                const runner = root.selectedGame.runner || ""
                const appId = root.selectedGame.appId
                if (Library.unlinkGames(root.selectedIndex)) {
                    if (!root.refreshSelected(source, runner, appId)) {
                        root.closeDetails()
                    }
                    root.showToast("Installations unlinked")
                }
            }
            randomSelection: root.randomSelection
            onRandomRequested: root.pickRandomGame()
            onCoverRequested: root.editArtwork()
            onCoverResetRequested: {
                if (Library.resetCustomCover(root.selectedIndex)) {
                    root.refreshAfterOrganization()
                    root.showToast("Original cover restored")
                }
            }
            // Both of these ask for IGDB.
            onConnectRequested: {
                const settings = root.loadSettingsPanel()
                settings.section = 2
                settings.connection = 2
                root.diagnosticsOpen = true
            }
            onAchievementConnectRequested: {
                const settings = root.loadSettingsPanel()
                settings.section = 2
                // Open the connection for this game's own source, not one left open earlier.
                const source = root.selectedInstallation.source
                settings.connection = source === "Epic Games" ? 4 : source === "RetroArch" ? 1
                                    : source === "Steam" ? 0 : -1
                root.diagnosticsOpen = true
            }
            onHiddenRequested: {
                Library.toggleHidden(root.selectedIndex)
                root.closeDetails()
            }
            onPinRequested: {
                if (Library.setPinned(root.selectedIndex, !root.selectedGame.pinned)) {
                    root.refreshAfterOrganization()
                }
            }
            onCompletionStatusRequested: status => {
                if (Library.setCompletionStatus(root.selectedIndex, status)) {
                    root.refreshAfterOrganization()
                    root.showToast(status.length > 0 ? "Status updated" : "Status cleared")
                }
            }
            onTagsRequested: tags => {
                if (Library.setTags(root.selectedIndex, tags)) {
                    root.refreshAfterOrganization()
                    root.showToast("Tags updated")
                }
            }
            onNoteRequested: note => {
                if (Library.setGameNote(root.selectedIndex, note)) {
                    root.refreshAfterOrganization()
                    root.showToast(note.trim().length > 0 ? "Note saved" : "Note cleared")
                } else {
                    root.showToast("Note could not be saved")
                }
            }
            onOpenInstallFolderRequested: path => {
                if (!Library.openInstallFolder(path)) {
                    root.showToast("Install folder is unavailable")
                }
            }
            onCollectionToggled: function(name, included) {
                if (Library.setCollectionMembership(root.selectedIndex, name, included)) {
                    root.refreshAfterOrganization()
                    root.showToast(included ? "Added to " + name : "Removed from " + name)
                }
            }
            onCollectionCreateRequested: name => {
                if (Library.createCollection(name)
                        && Library.setCollectionMembership(root.selectedIndex, name, true)) {
                    root.refreshAfterOrganization()
                    root.showToast("Added to " + name)
                    detailsLoader.item.closeCollectionEditor()
                } else {
                    root.showToast("That collection already exists or is invalid")
                }
            }
            onTextEntryRequested: function(target, title, password, placeholder) {
                root.openCouchTextEntry(target, title, password, placeholder)
            }
        }
    }

    Rectangle {
        id: linkDialogOverlay
        property var previousFocus: null
        anchors.fill: parent
        visible: root.linkDialogOpen
        z: 25
        Keys.onPressed: function(event) { root.handleArrowKey(linkDialogOverlay, event) }
        color: Qt.alpha(Theme.darkerBackground, 0.72)
        onVisibleChanged: {
            if (visible) {
                previousFocus = root.activeFocusItem
                Qt.callLater(linkSearch.forceActiveFocus)
            } else if (previousFocus) {
                root.restoreFocus(previousFocus)
                previousFocus = null
            }
        }

        MouseArea {
            anchors.fill: parent
            onClicked: root.linkDialogOpen = false
        }

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(620, root.width - 56)
            height: Math.min(560, root.height - 56)
            radius: Math.max(8, Theme.cornerRadius)
            color: Qt.alpha(Theme.background, 0.98)
            border.color: Qt.alpha(Theme.foreground, 0.22)

            MouseArea { anchors.fill: parent }

            ColumnLayout {
            anchors.fill: parent
            anchors.margins: 24
            spacing: 12
            RowLayout {
                Layout.fillWidth: true
                Text {
                    text: "LINK ANOTHER INSTALLATION"
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.scaled(15)
                    font.weight: Font.Bold
                }
                Item { Layout.fillWidth: true }
                GlassButton {
                    compact: true
                    text: "CLOSE"
                    onClicked: root.linkDialogOpen = false
                }
            }
            Text {
                Layout.fillWidth: true
                text: "Choose only another installation of the same game. Omakade will keep every launch target."
                color: Theme.mutedText
                font.family: Theme.fontFamily
                font.pixelSize: UiMetrics.supporting
                wrapMode: Text.Wrap
            }
            TextField {
                id: linkSearch
                property bool controllerNavigation: root.couchMode || (Controller !== null && Controller.driving)
                Layout.fillWidth: true
                placeholderText: "Search installed games"
                Accessible.name: placeholderText
                color: Theme.foreground
                placeholderTextColor: Theme.mutedText
                font.family: Theme.fontFamily
                onTextChanged: root.linkResults = Library.linkCandidates(root.selectedIndex, text)

                function acceptInput(event) {
                    root.handleCouchTextEntry(event, linkSearch,
                                              "SEARCH INSTALLATIONS", false,
                                              linkSearch.placeholderText)
                }
                function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                Keys.onReturnPressed: event => acceptInput(event)
                Keys.onEnterPressed: function(event) {
                    root.handleCouchTextEntry(event, linkSearch,
                                              "SEARCH INSTALLATIONS", false,
                                              linkSearch.placeholderText)
                }

                function navigateDownInput(event) {
                    if (candidateList.count > 0) {
                        candidateList.currentIndex = 0
                        const candidate = candidateList.itemAtIndex(0)
                        if (candidate) {
                            candidate.forceActiveFocus(Qt.TabFocusReason)
                        }
                        event.accepted = true
                    }
                }
                function controllerDown() { const action = { accepted: false }; navigateDownInput(action); return action.accepted }
                Keys.onDownPressed: event => navigateDownInput(event)
                background: Rectangle {
                    radius: Math.max(5, Theme.cornerRadius)
                    color: Qt.alpha(Theme.foreground, 0.05)
                    border.width: 1
                    border.color: Qt.alpha(Theme.foreground, 0.18)

                    FocusRing { shown: linkSearch.activeFocus }
                }
            }
            ListView {
                id: candidateList
                Layout.fillWidth: true
                Layout.fillHeight: true
                clip: true
                spacing: 7
                model: root.linkResults

                delegate: Button {
                    id: candidateDelegate
                    required property var modelData
                    required property int index
                    width: candidateList.width
                    height: UiMetrics.scaled(58)
                    focusPolicy: Qt.StrongFocus
                    Accessible.name: "Link " + modelData.title + " from " + modelData.source
                    onClicked: root.linkCandidate(modelData)

                    function acceptInput(event) {
                        root.linkCandidate(modelData)
                        event.accepted = true
                    }
                    function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                    Keys.onReturnPressed: event => acceptInput(event)
                    Keys.onEnterPressed: function(event) {
                        root.linkCandidate(modelData)
                        event.accepted = true
                    }
                    onActiveFocusChanged: {
                        if (activeFocus) {
                            candidateList.currentIndex = index
                            candidateList.positionViewAtIndex(index, ListView.Contain)
                        }
                    }

                    contentItem: Column {
                        anchors.left: parent.left
                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        anchors.margins: 13
                        spacing: 4
                        Text {
                            width: parent.width
                            text: modelData.title
                            textFormat: Text.PlainText
                            color: Theme.brightForeground
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.label
                            font.weight: Font.DemiBold
                            elide: Text.ElideRight
                        }
                        Text {
                            text: (modelData.source || "LOCAL").toUpperCase()
                                  + (modelData.runner ? "  ·  " + modelData.runner.toUpperCase() : "")
                            color: Theme.accent
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.caption
                        }
                    }

                    background: Rectangle {
                        radius: Math.max(5, Theme.cornerRadius)
                        color: candidateDelegate.down || candidateDelegate.hovered
                               ? Qt.alpha(Theme.foreground, 0.09)
                               : Qt.alpha(Theme.foreground, 0.04)
                        border.width: 1
                        border.color: Qt.alpha(Theme.foreground, 0.14)

                        FocusRing { shown: candidateDelegate.activeFocus }
                    }
                }

                Text {
                    anchors.centerIn: parent
                    visible: candidateList.count === 0
                    text: "No matching installations"
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting
                }
            }
            }
        }
    }

    Rectangle {
        id: filterPickerOverlay
        objectName: "filterPickerOverlay"
        property var previousFocus: null
        anchors.fill: parent
        visible: root.filterPickerOpen
        z: 30
        Keys.onPressed: function(event) { root.handleArrowKey(filterPickerOverlay, event) }
        color: Qt.alpha(Theme.darkerBackground, 0.6)
        onVisibleChanged: {
            if (visible) {
                previousFocus = root.activeFocusItem
                Qt.callLater(function() {
                    // Land on the current value so Enter keeps it and arrows move from it.
                    const current = root.filterPickerCurrent()
                    const index = current === "" ? 0 : root.filterPickerValues.indexOf(current) + 1
                    pickerList.currentIndex = Math.max(0, index)
                    pickerList.positionViewAtIndex(pickerList.currentIndex, ListView.Contain)
                    const item = pickerList.itemAtIndex(pickerList.currentIndex)
                    if (item) {
                        item.forceActiveFocus(Qt.TabFocusReason)
                    } else {
                        root.focusWithin(filterPickerOverlay, true)
                    }
                })
            } else if (root.returnToFilters) {
                root.returnToFilters = false
                previousFocus = null
                Qt.callLater(libraryFilters.open)
            } else if (previousFocus) {
                root.restoreFocus(previousFocus)
                previousFocus = null
            }
        }

        MouseArea {
            anchors.fill: parent
            onClicked: root.filterPickerOpen = false
        }

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(380, root.width - 56)
            height: Math.min(pickerColumn.implicitHeight + 40, root.height - 56)
            radius: Math.max(8, Theme.cornerRadius)
            color: Qt.alpha(Theme.background, 0.98)
            border.color: Qt.alpha(Theme.foreground, 0.22)

            MouseArea { anchors.fill: parent }

            ColumnLayout {
                id: pickerColumn
                anchors.fill: parent
                anchors.margins: 20
                spacing: 10
                RowLayout {
                    Layout.fillWidth: true
                    Text {
                        text: root.filterPickerKind === "status" ? "FILTER BY STATUS"
                            : root.filterPickerKind === "collection" ? "FILTER BY COLLECTION"
                            : "FILTER BY " + root.filterPickerKind.toUpperCase()
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.body
                        font.weight: Font.Bold
                    }
                    Item { Layout.fillWidth: true }
                    GlassButton {
                        compact: true
                        text: "CLOSE"
                        onClicked: root.filterPickerOpen = false
                    }
                }
                Text {
                    Layout.fillWidth: true
                    visible: root.filterPickerKind === "genre" || root.filterPickerKind === "decade"
                    text: "Uses available game metadata. Games without a matching value are excluded."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting
                    wrapMode: Text.Wrap
                }
                ListView {
                    id: pickerList
                    Layout.fillWidth: true
                    Layout.preferredHeight: Math.min(contentHeight, root.height - 160)
                    implicitHeight: Layout.preferredHeight
                    clip: true
                    spacing: 6
                    // The first row clears the filter; the rest are the available values.
                    model: [""].concat(root.filterPickerValues)
                    delegate: GlassButton {
                        required property string modelData
                        required property int index
                        width: pickerList.width
                        compact: true
                        selectable: true
                        selected: modelData === root.filterPickerCurrent()
                        text: modelData === ""
                              ? (root.filterPickerKind === "status" ? "ANY STATUS"
                                 : root.filterPickerKind === "collection" ? "ALL COLLECTIONS"
                                 : root.filterPickerKind === "review" ? "ANY REVIEW STATUS"
                                 : "ANY " + root.filterPickerKind.toUpperCase())
                              : root.filterPickerKind === "review" ? root.reviewFilterLabel(modelData).toUpperCase() : modelData.toUpperCase()
                        onClicked: root.applyFilterPick(modelData)
                    }
                }
            }
        }
    }

    Rectangle {
        id: toast
        objectName: "toast"
        property string message: ""
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 26
        width: Math.min(toastText.implicitWidth + 34, parent.width - 48)
        height: UiMetrics.controlHeight
        // Above the settings panel and dialogs so confirmations stay readable.
        z: 40
        radius: Math.max(6, Theme.cornerRadius)
        color: Qt.alpha(Theme.background, 0.94)
        border.color: Qt.alpha(Theme.accent, 0.5)
        opacity: toastTimer.running ? 1 : 0
        visible: opacity > 0

        Behavior on opacity {
            enabled: !Preferences.reducedMotion
            NumberAnimation { duration: 140 }
        }

        Text {
            id: toastText
            textFormat: Text.PlainText
            anchors.centerIn: parent
            width: toast.width - 34
            horizontalAlignment: Text.AlignHCenter
            elide: Text.ElideRight
            text: toast.message
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting
        }
    }

    Timer {
        id: toastTimer
        objectName: "toastTimer"
        interval: 2400
    }

    ActionMenu {
        id: librarySources
        objectName: "librarySources"
        host: root
        anchorItem: sourcesMenuButton
        title: "SOURCES"
        width: Math.min(540, root.width - 48)
        initialFocus: allSourcesButton
        Text {
            font.pixelSize: UiMetrics.supporting
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: "Select a source. Shift+Enter or the controller favorite button adds or removes a source."
            color: Theme.mutedText
            font.family: Theme.fontFamily
        }
        Flow {
            id: sourceButtonsRow
            Layout.fillWidth: true
            spacing: 6
            GlassButton {
                id: allSourcesButton
                objectName: "allSourcesButton"
                text: "ALL SOURCES"
                compact: true
                selectable: true
                selected: Library.sourceFilters.length === 0
                onClicked: {
                    Library.sourceFilters = []
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: emulatedSourcesButton
                objectName: "emulatedSourcesButton"
                text: "EMULATED"
                compact: true
                visible: !SteamLibrary || Library.emulatorSources.some(source => root.listedSources.indexOf(source) >= 0)
                property string sourceName: "Emulated"
                selectable: true
                selected: Library.emulatorSources.every(source => Library.sourceFilters.indexOf(source) >= 0)
                onClicked: {
                    Library.sourceFilters = Library.emulatorSources
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSources(Library.emulatorSources)
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: steamSourceButton
                objectName: "steamSourceButton"
                text: "STEAM"
                compact: true
                visible: root.sourceListed("Steam")
                property string sourceName: "Steam"
                selectable: true
                selected: Library.sourceFilters.indexOf("Steam") >= 0
                onClicked: {
                    Library.sourceFilters = ["Steam"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Steam")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: battleNetSourceButton
                objectName: "battleNetSourceButton"
                text: "BATTLE.NET"
                compact: true
                visible: root.sourceListed("Battle.net")
                property string sourceName: "Battle.net"
                selectable: true
                selected: Library.sourceFilters.indexOf("Battle.net") >= 0
                onClicked: {
                    Library.sourceFilters = ["Battle.net"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Battle.net")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: xodusSourceButton
                objectName: "xodusSourceButton"
                text: "XODUS NEXUS"
                compact: true
                visible: root.sourceListed("Xodus Nexus")
                property string sourceName: "Xodus Nexus"
                selectable: true
                selected: Library.sourceFilters.indexOf("Xodus Nexus") >= 0
                onClicked: {
                    Library.sourceFilters = ["Xodus Nexus"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Xodus Nexus")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: epicSourceButton
                objectName: "epicSourceButton"
                text: "EPIC GAMES"
                compact: true
                visible: root.sourceListed("Epic Games")
                property string sourceName: "Epic Games"
                selectable: true
                selected: Library.sourceFilters.indexOf("Epic Games") >= 0
                onClicked: {
                    Library.sourceFilters = ["Epic Games"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Epic Games")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: lutrisSourceButton
                objectName: "lutrisSourceButton"
                text: "LUTRIS"
                compact: true
                visible: root.sourceListed("Lutris")
                property string sourceName: "Lutris"
                selectable: true
                selected: Library.sourceFilters.indexOf("Lutris") >= 0
                onClicked: {
                    Library.sourceFilters = ["Lutris"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Lutris")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: heroicSourceButton
                objectName: "heroicSourceButton"
                text: "HEROIC"
                compact: true
                visible: root.sourceListed("Heroic")
                property string sourceName: "Heroic"
                selectable: true
                selected: Library.sourceFilters.indexOf("Heroic") >= 0
                onClicked: {
                    Library.sourceFilters = ["Heroic"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Heroic")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: gogSourceButton
                objectName: "gogSourceButton"
                text: "GOG"
                compact: true
                visible: root.sourceListed("GOG")
                property string sourceName: "GOG"
                selectable: true
                selected: Library.sourceFilters.indexOf("GOG") >= 0
                onClicked: {
                    Library.sourceFilters = ["GOG"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("GOG")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: faugusSourceButton
                objectName: "faugusSourceButton"
                text: "FAUGUS"
                compact: true
                visible: root.sourceListed("Faugus")
                property string sourceName: "Faugus"
                selectable: true
                selected: Library.sourceFilters.indexOf("Faugus") >= 0
                onClicked: {
                    Library.sourceFilters = ["Faugus"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Faugus")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                objectName: "rommSourceButton"
                text: "ROMM"; compact: true; visible: root.sourceListed("RomM")
                property string sourceName: "RomM"
                selectable: true
                selected: Library.sourceFilters.indexOf("RomM") >= 0
                onClicked: { Library.sourceFilters = ["RomM"]; libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1 }
                onSecondaryClicked: Library.toggleSource("RomM")
            }
            GlassButton {
                id: retroArchSourceButton
                objectName: "retroArchSourceButton"
                text: "RETROARCH"
                compact: true
                visible: root.sourceListed("RetroArch")
                property string sourceName: "RetroArch"
                selectable: true
                selected: Library.sourceFilters.indexOf("RetroArch") >= 0
                onClicked: {
                    Library.sourceFilters = ["RetroArch"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("RetroArch")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: pcsx2SourceButton
                objectName: "pcsx2SourceButton"
                text: "PCSX2"
                compact: true
                visible: root.sourceListed("PCSX2")
                property string sourceName: "PCSX2"
                selectable: true
                selected: Library.sourceFilters.indexOf("PCSX2") >= 0
                onClicked: {
                    Library.sourceFilters = ["PCSX2"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("PCSX2")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: rpcs3SourceButton
                objectName: "rpcs3SourceButton"
                text: "RPCS3"
                compact: true
                visible: root.sourceListed("RPCS3")
                property string sourceName: "RPCS3"
                selectable: true
                selected: Library.sourceFilters.indexOf("RPCS3") >= 0
                onClicked: {
                    if (Rpcs3Library) Rpcs3Library.refresh()
                    Library.sourceFilters = ["RPCS3"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    if (Rpcs3Library) Rpcs3Library.refresh()
                    Library.toggleSource("RPCS3")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: ppssppSourceButton
                objectName: "ppssppSourceButton"
                text: "PPSSPP"
                compact: true
                visible: root.sourceListed("PPSSPP")
                property string sourceName: "PPSSPP"
                selectable: true
                selected: Library.sourceFilters.indexOf("PPSSPP") >= 0
                onClicked: {
                    if (PpssppLibrary) PpssppLibrary.refresh()
                    Library.sourceFilters = ["PPSSPP"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    if (PpssppLibrary) PpssppLibrary.refresh()
                    Library.toggleSource("PPSSPP")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: ryujinxSourceButton
                objectName: "ryujinxSourceButton"
                text: "RYUJINX"
                compact: true
                visible: root.sourceListed("Ryujinx")
                property string sourceName: "Ryujinx"
                selectable: true
                selected: Library.sourceFilters.indexOf("Ryujinx") >= 0
                onClicked: {
                    Library.sourceFilters = ["Ryujinx"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Ryujinx")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: shadps4SourceButton
                objectName: "shadps4SourceButton"
                text: "SHADPS4"
                compact: true
                visible: root.sourceListed("shadPS4")
                property string sourceName: "shadPS4"
                selectable: true
                selected: Library.sourceFilters.indexOf("shadPS4") >= 0
                onClicked: {
                    Library.sourceFilters = ["shadPS4"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("shadPS4")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: cemuSourceButton
                objectName: "cemuSourceButton"
                text: "CEMU"
                compact: true
                visible: root.sourceListed("Cemu")
                property string sourceName: "Cemu"
                selectable: true
                selected: Library.sourceFilters.indexOf("Cemu") >= 0
                onClicked: {
                    Library.sourceFilters = ["Cemu"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Cemu")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: melondsSourceButton
                objectName: "melondsSourceButton"
                text: "MELONDS"
                compact: true
                visible: root.sourceListed("melonDS")
                property string sourceName: "melonDS"
                selectable: true
                selected: Library.sourceFilters.indexOf("melonDS") >= 0
                onClicked: {
                    if (MelondsLibrary) MelondsLibrary.refresh()
                    Library.sourceFilters = ["melonDS"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    if (MelondsLibrary) MelondsLibrary.refresh()
                    Library.toggleSource("melonDS")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: xeniaSourceButton
                objectName: "xeniaSourceButton"
                text: "XENIA"
                compact: true
                visible: root.sourceListed("Xenia")
                property string sourceName: "Xenia"
                selectable: true
                selected: Library.sourceFilters.indexOf("Xenia") >= 0
                onClicked: {
                    Library.sourceFilters = ["Xenia"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Xenia")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: lichiiSourceButton
                objectName: "lichiiSourceButton"
                text: "LICHII"
                compact: true
                visible: root.sourceListed("Lichii")
                property string sourceName: "Lichii"
                selectable: true
                selected: Library.sourceFilters.indexOf("Lichii") >= 0
                onClicked: {
                    Library.sourceFilters = ["Lichii"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Lichii")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: kytySourceButton
                objectName: "kytySourceButton"
                text: "KYTY"
                compact: true
                visible: root.sourceListed("Kyty")
                property string sourceName: "Kyty"
                selectable: true
                selected: Library.sourceFilters.indexOf("Kyty") >= 0
                onClicked: {
                    Library.sourceFilters = ["Kyty"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Kyty")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: portsSourceButton
                objectName: "portsSourceButton"
                text: "PORTS"
                compact: true
                visible: root.sourceListed("Ports")
                property string sourceName: "Ports"
                selectable: true
                selected: Library.sourceFilters.indexOf("Ports") >= 0
                onClicked: {
                    Library.sourceFilters = ["Ports"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Ports")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: gameVibesSourceButton
                objectName: "gameVibesSourceButton"
                text: "GAME VIBES"
                compact: true
                visible: root.sourceListed("Game Vibes")
                property string sourceName: "Game Vibes"
                selectable: true
                selected: Library.sourceFilters.indexOf("Game Vibes") >= 0
                onClicked: {
                    Library.sourceFilters = ["Game Vibes"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Game Vibes")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            Repeater {
                model: [
                    { name: "Minecraft", label: "MINECRAFT", obj: "minecraftSourceButton" },
                    { name: "GeForce NOW", label: "GEFORCE NOW", obj: "geforceNowSourceButton" },
                    { name: "Xbox Cloud Gaming", label: "XBOX CLOUD", obj: "xboxCloudSourceButton" },
                    { name: "Bottles", label: "BOTTLES", obj: "bottlesSourceButton" },
                    { name: "Itch.io", label: "ITCH.IO", obj: "itchSourceButton" },
                    { name: "ScummVM", label: "SCUMMVM", obj: "scummvmSourceButton" }
                ]
                GlassButton {
                    required property var modelData
                    objectName: modelData.obj
                    text: modelData.label
                    compact: true
                    visible: root.sourceListed(modelData.name)
                    property string sourceName: modelData.name
                    selectable: true
                    selected: Library.sourceFilters.indexOf(modelData.name) >= 0
                    onClicked: {
                        Library.sourceFilters = [modelData.name]
                        libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                    }
                    onSecondaryClicked: {
                        Library.toggleSource(modelData.name)
                        libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                    }
                }
            }
            GlassButton {
                id: dolphinSourceButton
                objectName: "dolphinSourceButton"
                text: "DOLPHIN"
                compact: true
                visible: root.sourceListed("Dolphin")
                property string sourceName: "Dolphin"
                selectable: true
                selected: Library.sourceFilters.indexOf("Dolphin") >= 0
                onClicked: {
                    Library.sourceFilters = ["Dolphin"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Dolphin")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
            GlassButton {
                id: manualSourceButton
                objectName: "manualSourceButton"
                text: "MANUAL"
                compact: true
                visible: root.sourceRegistry["Manual"].enabled()
                property string sourceName: "Manual"
                selectable: true
                selected: Library.sourceFilters.indexOf("Manual") >= 0
                onClicked: {
                    Library.sourceFilters = ["Manual"]
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
                onSecondaryClicked: {
                    Library.toggleSource("Manual")
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }
        }
    }
    ActionMenu {
        id: libraryFilters
        objectName: "libraryFilters"
        host: root
        anchorItem: filtersMenuButton
        title: "FILTER LIBRARY"
        width: Math.min(540, root.width - 48)
        initialFocus: !DemoMode && root.ownedGameCount > 0 ? installedAvailabilityButton : statusFilterButton
        MenuAction {
            id: hiddenModeButton
            objectName: "hiddenModeButton"
            visible: !DemoMode
            compact: true
            text: "HIDDEN GAMES"
            selectable: true
            selected: Library.mode === 3
            onClicked: Library.mode = Library.mode === 3 ? 0 : 3
        }
        RowLayout {
            Layout.fillWidth: true
            visible: !DemoMode && root.ownedGameCount > 0
            spacing: 6

            Text {
                text: "AVAILABILITY"
                color: Theme.mutedText
                font.family: Theme.fontFamily
                font.pixelSize: UiMetrics.label
                font.weight: Font.DemiBold
            }
            GlassButton {
                id: installedAvailabilityButton
                objectName: "installedAvailabilityButton"
                compact: true
                text: "INSTALLED"
                selectable: true
                selected: Library.availability === 0
                onClicked: {
                    Library.availability = 0
                }
            }
            GlassButton {
                compact: true
                text: "ALL GAMES"
                selectable: true
                selected: Library.availability === 1
                onClicked: {
                    Library.availability = 1
                }
            }
            GlassButton {
                id: readyAvailabilityButton
                objectName: "readyAvailabilityButton"
                compact: true
                text: "READY TO INSTALL"
                selectable: true
                selected: Library.availability === 2
                onClicked: {
                    Library.availability = 2
                }
            }
            Item {
                Layout.fillWidth: true
            }
        }
        Flow {
            Layout.fillWidth: true
            spacing: 6

            GlassButton {
                id: statusFilterButton
                visible: !DemoMode
                objectName: "statusFilterButton"
                maximumLabelWidth: Math.max(80, libraryFilters.width - 80)
                compact: true
                text: root.filterLabel("STATUS", Library.completionFilter)
                selected: Library.completionFilter !== ""
                onClicked: root.openFilterPicker("status", ["backlog", "playing", "completed", "abandoned"])
            }
            GlassButton {
                id: collectionFilterButton
                visible: !DemoMode
                objectName: "collectionFilterButton"
                maximumLabelWidth: Math.max(80, libraryFilters.width - 80)
                compact: true
                text: root.filterLabel("COLLECTION", Library.collectionFilter, Library.collectionNames)
                selected: Library.collectionFilter !== ""
                onClicked: {
                    if (Library.collectionNames.length === 0) {
                        root.showToast("No collections yet. Open a game and use + New Collection.")
                        return
                    }
                    root.openFilterPicker("collection", Library.collectionNames)
                }
            }
            GlassButton {
                id: tagFilterButton
                visible: !DemoMode
                objectName: "tagFilterButton"
                maximumLabelWidth: Math.max(80, libraryFilters.width - 80)
                compact: true
                text: root.filterLabel("TAG", Library.tagFilter, Library.tagNames)
                selected: Library.tagFilter !== ""
                onClicked: {
                    if (Library.tagNames.length === 0) {
                        root.showToast("No tags yet. Open a game and add tags under Organize.")
                        return
                    }
                    root.openFilterPicker("tag", Library.tagNames)
                }
            }
            GlassButton {
                compact: true
                visible: Library.completionFilter !== "" || Library.collectionFilter !== "" || Library.tagFilter !== ""
                text: "CLEAR"
                onClicked: {
                    Library.completionFilter = ""
                    Library.collectionFilter = ""
                    Library.tagFilter = ""
                    libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
                }
            }

            GlassButton {
                objectName: "genreFilterButton"
                maximumLabelWidth: Math.max(80, libraryFilters.width - 80)
                compact: true
                text: root.filterLabel("GENRE", Library.genreFilter)
                selected: Library.genreFilter !== ""
                onClicked: root.openFilterPicker("genre", Library.genreNames)
            }
            GlassButton {
                objectName: "decadeFilterButton"
                maximumLabelWidth: Math.max(80, libraryFilters.width - 80)
                compact: true
                text: root.filterLabel("DECADE", Library.decadeFilter)
                selected: Library.decadeFilter !== ""
                onClicked: root.openFilterPicker("decade", Library.decadeNames)
            }
            GlassButton {
                objectName: "platformFilterButton"
                maximumLabelWidth: Math.max(80, libraryFilters.width - 80)
                compact: true
                text: root.filterLabel("PLATFORM", Library.platformFilter)
                selected: Library.platformFilter !== ""
                onClicked: root.openFilterPicker("platform", Library.platformNames)
            }
            GlassButton {
                objectName: "reviewFilterButton"
                maximumLabelWidth: Math.max(80, libraryFilters.width - 80)
                compact: true
                text: Library.reviewFilter ? root.reviewFilterLabel(Library.reviewFilter).toUpperCase() : "NEEDS REVIEW"
                selected: Library.reviewFilter !== ""
                onClicked: root.openFilterPicker("review", ["identification", "artwork", "either",
                    "missing-file", "missing-storage", "runtime", "source-error", "unavailable", "duplicates"])
            }
            GlassButton {
                compact: true
                visible: Library.genreFilter !== "" || Library.decadeFilter !== "" || Library.platformFilter !== "" || Library.reviewFilter !== ""
                text: "CLEAR METADATA FILTERS"
                onClicked: {
                    Library.genreFilter = ""
                    Library.decadeFilter = ""
                    Library.platformFilter = ""
                    Library.reviewFilter = ""
                }
            }
        }
    }
    ActionMenu {
        id: librarySort
        objectName: "librarySort"
        host: root
        anchorItem: sortButton
        title: "SORT GAMES"
        Repeater {
            model: ["TITLE", "RECENTLY PLAYED", "PLAYTIME", "RATING", "POPULARITY", "INSTALLED", "SIZE"]
            MenuAction {
                required property int index
                required property string modelData
                Layout.fillWidth: true
                compact: true
                text: modelData
                selectable: true
                selected: Library.sortMode === index
                onClicked: {
                    Library.sortMode = index
                    librarySort.close()
                }
            }
        }
    }
    ActionMenu {
        id: libraryViewMenu
        objectName: "libraryViewMenu"
        host: root
        anchorItem: viewMenuButton
        title: "LIBRARY VIEW"
        MenuAction {
            id: consoleGamesButton
            objectName: "consoleGamesButton"
            // Every console system follows this view unless explicitly overridden.
            visible: Library.hasConsoleCards || Library.expandConsoles
            compact: true
            selectable: true
            selected: Library.expandConsoles
            text: Library.expandConsoles ? "CONSOLE VIEW: GAMES" : "CONSOLE VIEW: CONSOLES"
            onClicked: {
                Library.expandConsoles = !Library.expandConsoles
                libraryView.currentIndex = Library.rowCount() > 0 ? 0 : -1
            }
        }
        MenuAction {
            id: coverSizeButton
            objectName: "coverSizeButton"
            compact: true
            text: "COVER SIZE"
            onClicked: {
                root.returnToViewMenu = true
                libraryViewMenu.invoke(coverSizePopup.open)
            }
        }
    }
    ActionMenu {
        id: libraryActions
        objectName: "libraryActions"
        host: root
        anchorItem: libraryMoreButton
        title: "LIBRARY ACTIONS"
        initialFocus: randomGameButton
        MenuAction {
            objectName: "libraryAddGameButton"
            visible: !DemoMode
            Layout.fillWidth: true
            compact: true
            text: "ADD A GAME"
            onClicked: libraryActions.invoke(function () {
                root.editManualGame("")
            })
        }
        MenuAction {
            objectName: "libraryCollectionsButton"
            visible: !DemoMode
            Layout.fillWidth: true
            compact: true
            text: "MANAGE COLLECTIONS"
            onClicked: libraryActions.invoke(function () {
                root.diagnosticsOpen = true
                root.loadSettingsPanel().focusCollections()
            })
        }

        MenuAction {
            id: randomGameButton
            objectName: "randomGameButton"
            compact: true
            text: "PICK A GAME"
            onClicked: libraryActions.invoke(root.pickRandomGame)
        }
        MenuAction {
            objectName: "libraryRepairButton"
            Layout.fillWidth: true
            compact: true
            text: "REPAIR LIBRARY"
            onClicked: libraryActions.invoke(function() {
                LibraryRepair.refresh()
                root.repairOpen = true
                Qt.callLater(repairPanel.focusEditor)
            })
        }
        MenuAction {
            objectName: "stopAllGamesButton"
            Layout.fillWidth: true
            compact: true
            visible: typeof GameStop !== "undefined" && GameStop
            text: "STOP ALL GAMES"
            onClicked: libraryActions.invoke(root.openStopAll)
        }
        MenuAction {
            objectName: "bulkOrganizationButton"
            text: "ORGANIZE"
            Layout.fillWidth: true
            compact: true
            onClicked: libraryActions.invoke(root.openBulkOrganization)
        }
        MenuAction {
            objectName: "savedFiltersButton"
            text: "SAVED FILTERS"
            Layout.fillWidth: true
            compact: true
            onClicked: libraryActions.invoke(root.openSavedFilters)
        }
        MenuAction {
            id: rescanButton
            objectName: "rescanButton"
            Layout.fillWidth: true
            compact: true
            text: root.libraryScanning ? "SCANNING" : "RESCAN"
            enabled: !root.libraryScanning
            onClicked: libraryActions.invoke(root.rescanLibraries)
        }
    }

    Loader {
        id: gameModeControlsLoader
        active: GameMode.hasSession
        sourceComponent: GameModePanel {
            host: root
            anchorItem: couchLibraryView
            steamSignInNoGame: root.steamSignInNoGame
            onRestartSteamRequested: root.restartSteamToSignIn()
            onClosed: root.steamSignInNoGame = false
        }
    }

    GameStopPanel {
        id: stopAllPanel
        namePrefix: "all"
        host: root
        anchorItem: libraryMoreButton
    }

    GamingSetupPanel {
        id: gamingSetupPanel
        host: root
    }

    // A game Omakade started itself closed within seconds. Its log usually says why.
    ActionMenu {
        id: launchClosedNotice
        objectName: "launchClosedNotice"
        property string gameTitle: ""
        property string logPath: ""
        // Set when a game followed by its window, such as Game Vibes, never showed one: what
        // its launcher printed, or a plain sentence.
        property string notOpened: ""
        readonly property real textScale: root.couchMode ? Math.max(1, Math.min(2, root.height / 900)) : 1
        host: root
        anchorItem: libraryMoreButton
        title: notOpened ? "GAME DID NOT OPEN" : "GAME CLOSED"
        fixedHeader: true
        showHeaderCloseButton: false
        headerTextScale: textScale
        preferredWidth: 420
        initialFocus: launchClosedOpenLog.visible ? launchClosedOpenLog : null
        onClosed: if (!anchorItem.visible || !anchorItem.enabled) Qt.callLater(root.focusCurrentSurface)
        Text {
            objectName: "launchClosedText"
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: launchClosedNotice.notOpened || ((launchClosedNotice.gameTitle || "The game") + " closed right after starting.")
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.body * launchClosedNotice.textScale
            font.weight: Font.DemiBold
        }
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: launchClosedNotice.logPath
                  ? (launchClosedNotice.notOpened ? "Its log has what Game Vibes printed."
                                                  : "Its log has what it printed before it closed.")
                  : "Omakade could not keep a log for it."
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.body * launchClosedNotice.textScale
        }
        MenuAction {
            id: launchClosedOpenLog
            objectName: "launchClosedOpenLog"
            visible: launchClosedNotice.logPath.length > 0
            text: "OPEN LOG"
            onClicked: {
                const path = launchClosedNotice.logPath
                launchClosedNotice.close()
                if (!Launcher.openLaunchLog(path)) root.showToast("Could not open the log. It is at " + path)
            }
        }
    }

    property bool returnToViewMenu: false
    Popup {
        id: coverSizePopup
        objectName: "coverSizePopup"
        parent: Overlay.overlay
        width: Math.min(340, root.width - 48)
        onAboutToShow: {
            const anchor = coverSizeButton.mapToItem(Overlay.overlay, 0, coverSizeButton.height)
            x = Math.max(24, Math.min(root.width - width - 24, anchor.x))
            y = Math.max(24, Math.min(root.height - implicitHeight - 24, anchor.y + 8))
        }
        padding: 20; modal: true; focus: true
        closePolicy: Popup.CloseOnEscape | Popup.CloseOnPressOutside
        background: Rectangle { color: Theme.background; radius: Math.max(8, Theme.cornerRadius); border.color: Theme.mutedText }
        contentItem: ColumnLayout {
            spacing: 12
            CoverSizeControl { id: libraryCoverSize; Layout.fillWidth: true; onEditingFinished: coverSizePopup.close() }
            Text { text: libraryView.columns + " PER ROW"; color: Theme.mutedText; font.family: Theme.fontFamily; font.pixelSize: UiMetrics.caption }
        }
        onOpened: libraryCoverSize.focusSlider()
        onClosed: {
            if (root.returnToViewMenu && !root.couchMode) Qt.callLater(libraryViewMenu.open)
            root.returnToViewMenu = false
        }
    }

    // Settings is the largest hidden panel, about a fifth of the time to the first frame.
    // It loads when first needed and then stays, so its pages keep their state.
    property bool settingsRequested: false
    readonly property var settingsOverlay: settingsLoader.item
    function loadSettingsPanel() {
        settingsRequested = true
        return settingsLoader.item
    }
    Loader {
        id: settingsLoader
        anchors.fill: parent
        z: 20
        active: root.diagnosticsOpen || root.settingsRequested
        asynchronous: false
        onLoaded: root.settingsRequested = true
        sourceComponent: Component {
            SettingsPanel {
                host: root
                libraryCount: libraryView.count
            }
        }
    }

    Rectangle {
        id: collectionDeleteOverlay
        property var previousFocus: null
        anchors.fill: parent
        visible: root.collectionDeleteOpen
        z: 35
        Keys.onPressed: function(event) { root.handleArrowKey(collectionDeleteOverlay, event) }
        color: Qt.alpha(Theme.darkerBackground, 0.76)
        onVisibleChanged: {
            if (visible) {
                previousFocus = root.activeFocusItem
                Qt.callLater(function() {
                    root.focusWithin(collectionDeleteOverlay, true, collectionCancelButton)
                })
            } else if (previousFocus) {
                root.restoreFocus(previousFocus)
                previousFocus = null
            }
        }

        MouseArea {
            anchors.fill: parent
            onClicked: {
                root.collectionDeleteOpen = false
                root.pendingCollectionDelete = ""
            }
        }

        Rectangle {
            anchors.centerIn: parent
            width: Math.min(460, parent.width - 48)
            height: 210
            radius: Math.max(8, Theme.cornerRadius)
            color: Qt.alpha(Theme.background, 0.98)
            border.color: Qt.alpha(Theme.foreground, 0.22)

            MouseArea { anchors.fill: parent }

            ColumnLayout {
                anchors.fill: parent
                anchors.margins: 24
                spacing: 12
                Text {
                    text: "DELETE COLLECTION?"
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.scaled(16)
                    font.weight: Font.Bold
                }
                Text {
                    Layout.fillWidth: true
                    text: "Remove “" + root.pendingCollectionDelete
                          + "” and its game memberships? This does not remove any games."
                    color: Theme.foreground
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.supporting
                    wrapMode: Text.Wrap
                }
                Item { Layout.fillHeight: true }
                RowLayout {
                    Layout.alignment: Qt.AlignRight
                    GlassButton {
                        id: collectionCancelButton
                        text: "CANCEL"
                        onClicked: {
                            root.collectionDeleteOpen = false
                            root.pendingCollectionDelete = ""
                        }
                    }
                    GlassButton {
                        text: "DELETE"
                        destructive: true
                        onClicked: root.confirmCollectionDelete()
                    }
                }
            }
        }
    }

    Loader {
        id: couchTextEntryLoader
        // Keep the keyboard and its focus targets through Game Mode park/resume.
        property bool retained: false
        active: root.couchMode || retained
        onLoaded: retained = true
        anchors.fill: parent
        visible: root.couchTextEntryOpen
        enabled: visible
        z: 100

        sourceComponent: CouchKeyboard {
            objectName: "couchTextEntryKeyboard"
            title: root.couchTextEntryTitle
            placeholder: root.couchTextEntryPlaceholder
            passwordMode: root.couchTextEntryPassword
            gridObjectName: "couchTextEntryGrid"
            onAccepted: root.closeCouchTextEntry(true)
            onCanceled: root.closeCouchTextEntry(false)
        }
    }

    LaunchingScreen {
        id: launchingScreen
        anchors.fill: parent
        z: 110
        uiScale: root.couchMode ? Math.max(1, Math.min(2.4, root.height / 900)) : 1
        couchMode: root.couchMode
        game: root.launchingGame
        onVisibleChanged: if (!visible) Qt.callLater(root.focusCurrentSurface)
    }

    // Leaving or parking Game Mode puts held windows back itself; the hold just stops.
    Connections {
        target: GameMode
        function onStateChanged() {
            if (!GameMode.active || GameMode.parked || GameMode.busy) LaunchHold.abandon()
        }
    }

    Component.onCompleted: {
        smokeReady = true
        root.focusLibrary()
    }

    Connections {
        target: SteamAccount
        enabled: SteamAccount !== null
        function onAchievementsUpdated(appId) {
            if (root.detailOpen && root.selectedInstallation.appId === appId) {
                root.selectedGame = Library.get(root.selectedIndex)
            }
        }
        function onOwnedGamesUpdated() {
            if (SteamAccount.ownedGameCount === 0) {
                Library.availability = 0
            }
            if (libraryView.currentIndex < 0 && Library.rowCount() > 0) {
                libraryView.currentIndex = 0
                couchLibraryView.currentIndex = 0
            }
            if (root.detailOpen
                    && !root.refreshSelected(root.selectedGame.source,
                                             root.selectedGame.runner || "",
                                             root.selectedGame.appId)) {
                root.closeDetails()
            }
        }
    }

    Connections {
        // Background rescans and asynchronous Size re-sorting reset or reorder the library model.
        // Re-resolve the open game by identity so detail actions (notes, artwork, launch) never
        // land on whichever game now occupies the old row index.
        target: Library
        function syncSelectedRow() {
            if (!root.detailOpen || !root.selectedGame || !root.selectedGame.appId) {
                return
            }
            const src = root.selectedGame.source || ""
            const runner = root.selectedGame.runner || ""
            const appId = root.selectedGame.appId || ""
            const moved = Library.indexOf(src, runner, appId)
            if (moved >= 0 && moved !== root.selectedIndex) {
                root.selectedIndex = moved
                const updated = Library.get(moved)
                root.selectedGame = updated
                root.selectedInstallations = Library.installations(moved)
                root.selectedInstallation = root.preferredInstallation(root.selectedInstallations, updated)
            }
        }
        function onDataChanged(topLeft, bottomRight) {
            if (!root.detailOpen || !root.selectedGame || !root.selectedGame.appId) {
                return
            }
            syncSelectedRow()
            if (root.selectedIndex >= topLeft.row && root.selectedIndex <= bottomRight.row) {
                const current = Library.get(root.selectedIndex)
                if (current && current.source === root.selectedGame.source
                        && (current.runner || "") === (root.selectedGame.runner || "")
                        && current.appId === root.selectedGame.appId) {
                    if (current.installBytes !== root.selectedGame.installBytes
                            || current.installSizeText !== root.selectedGame.installSizeText
                            || current.note !== root.selectedGame.note) {
                        const merged = Object.assign({}, root.selectedGame)
                        merged.installBytes = current.installBytes
                        merged.installSizeText = current.installSizeText
                        merged.note = current.note
                        root.selectedGame = merged
                    }
                }
            }
        }
        function onLayoutChanged() {
            syncSelectedRow()
        }
        function onModelReset() {
            if (!root.detailOpen || !root.selectedGame || !root.selectedGame.appId) {
                return
            }
            if (!root.refreshSelected(root.selectedGame.source,
                                      root.selectedGame.runner || "",
                                      root.selectedGame.appId)) {
                root.closeDetails()
            }
        }
    }

    Connections {
        target: Controller
        function onControllerChanged() {
            if (Controller.connected && root.couchMode) {
                Qt.callLater(root.focusCurrentSurface)
            }
        }
        function onFocusDirectionRequested(key) { root.controllerCommand(key) }
        function onAcceptRequested() { root.controllerCommand("accept") }
        function onBackRequested() { root.controllerCommand("back") }
        function onStartRequested() { root.controllerCommand("start") }
        function onToolbarRequested() { root.controllerCommand("toolbar") }
        function onFavoriteRequested() { root.controllerCommand("favorite") }
    }
}
