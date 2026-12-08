import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import "GameAccessibility.js" as GameAccessibility

FocusScope {
    id: root

    required property var libraryModel
    property string viewOverride: ""
    property bool scanning: false
    property int currentIndex: 0
    property bool updatingGameViews: false
    property var currentGame: ({})
    property var pendingCurrent: null
    property alias searchKeyboard: couchKeyboard
    property bool searchOpen: false
    property string searchInitial: ""
    property bool browseOpen: false
    readonly property var sourceOptions: [
        { label: "ALL SOURCES", value: "" },
        { label: "EMULATED", value: "Emulated", enabled: true, scanner: SteamLibrary },
        { label: "STEAM", value: "Steam", enabled: Preferences.steamEnabled, scanner: SteamLibrary },
        { label: "BATTLE.NET", value: "Battle.net", enabled: Preferences.battleNetEnabled, scanner: BattleNetLibrary },
        { label: "XODUS NEXUS", value: "Xodus Nexus",
          enabled: Preferences.xodusEnabled && XodusLibrary && XodusLibrary.xodusDetected,
          scanner: XodusLibrary },
        { label: "EPIC GAMES", value: "Epic Games", enabled: Preferences.epicEnabled, scanner: EpicLibrary },
        { label: "LUTRIS", value: "Lutris", enabled: Preferences.lutrisEnabled, scanner: LutrisLibrary },
        { label: "HEROIC", value: "Heroic", enabled: Preferences.heroicEnabled, scanner: HeroicLibrary },
        { label: "GOG", value: "GOG", enabled: Preferences.gogEnabled, scanner: HeroicLibrary },
        { label: "FAUGUS", value: "Faugus", enabled: Preferences.faugusEnabled, scanner: FaugusLibrary },
        { label: "ROMM", value: "RomM", enabled: Preferences.rommEnabled, scanner: RommLibrary },
        { label: "RETROARCH", value: "RetroArch", enabled: Preferences.retroArchEnabled, scanner: RetroArchLibrary },
        { label: "PCSX2", value: "PCSX2", enabled: Preferences.pcsx2Enabled, scanner: Pcsx2Library },
        { label: "RPCS3", value: "RPCS3", enabled: Preferences.rpcs3Enabled, scanner: Rpcs3Library },
        { label: "PPSSPP", value: "PPSSPP", enabled: Preferences.ppssppEnabled, scanner: PpssppLibrary },
        { label: "RYUJINX", value: "Ryujinx", enabled: Preferences.ryujinxEnabled, scanner: RyujinxLibrary },
        { label: "SHADPS4", value: "shadPS4", enabled: Preferences.shadps4Enabled, scanner: Shadps4Library },
        { label: "CEMU", value: "Cemu", enabled: Preferences.cemuEnabled, scanner: CemuLibrary },
        { label: "MELONDS", value: "melonDS", enabled: Preferences.melondsEnabled, scanner: MelondsLibrary },
        { label: "XENIA", value: "Xenia", enabled: Preferences.xeniaEnabled, scanner: XeniaLibrary },
        { label: "LICHII", value: "Lichii", enabled: Preferences.lichiiEnabled, scanner: LichiiLibrary },
        { label: "KYTY", value: "Kyty", enabled: Preferences.kytyEnabled, scanner: KytyLibrary },
        { label: "PORTS", value: "Ports", enabled: Preferences.nativePortsEnabled, scanner: NativePortLibrary },
        { label: "GAME VIBES", value: "Game Vibes", enabled: Preferences.gameVibesEnabled, scanner: GameVibesLibrary },
        { label: "DOLPHIN", value: "Dolphin", enabled: Preferences.dolphinEnabled, scanner: DolphinLibrary },
        // Manual games always have a model, so this matches the desktop button directly.
        { label: "MANUAL", value: "Manual", enabled: !!ManualLibrary && ManualLibrary.count > 0 }
    ].filter(function(option) {
        // Only sources with games in the library. Demo and test libraries have no
        // scanner objects, so every enabled source except Manual stays listed there.
        if (option.enabled === undefined) return true
        if (!option.enabled) return false
        if (!option.scanner) return true
        const listed = root.libraryModel.librarySources
        return option.value === "Emulated"
            ? root.libraryModel.emulatorSources.some(function(source) { return listed.indexOf(source) >= 0 })
            : listed.indexOf(option.value) >= 0
    })
    readonly property bool detailView: (viewOverride.length > 0
                                        ? viewOverride : Preferences.couchLibraryView) !== "grid"
    readonly property bool gridFocused: root.activeGameView().activeFocus
    readonly property real uiScale: Math.max(0.68, Math.min(2.0,
                                                           Math.min(width / 1920,
                                                                    height / 1080)))

    signal gameActivated(int index)
    signal favoriteToggled(int index)
    signal organizeRequested()
    signal savedFiltersRequested()
    signal randomRequested()
    signal settingsRequested()
    signal homeRequested()
    signal desktopRequested()
    signal statsRequested()
    signal coverRequested(string source, string appId)

    Accessible.name: "Couch library"
    Accessible.role: Accessible.List


    function refreshCurrentGame() {
        if (libraryModel && currentIndex >= 0 && currentIndex < libraryModel.rowCount()) {
            currentGame = libraryModel.get(currentIndex)
        } else {
            currentGame = ({})
        }
    }

    function activeGameView() {
        return root.detailView ? gameStrip : gameGrid
    }

    function syncGameViews() {
        // Attaching a model initializes the view's index. Keep that temporary
        // index from replacing the selected game while switching layouts.
        const selectedIndex = root.currentIndex
        root.updatingGameViews = true
        gameStrip.model = root.detailView ? root.libraryModel : null
        gameGrid.model = root.detailView ? null : root.libraryModel
        const view = root.activeGameView()
        view.currentIndex = selectedIndex
        if (selectedIndex >= 0) {
            view.positionViewAtIndex(selectedIndex, GridView.Contain)
        }
        root.updatingGameViews = false
    }

    function focusGrid() {
        const view = root.activeGameView()
        if (view.count > 0) {
            view.forceActiveFocus(Qt.TabFocusReason)
        } else {
            header.settingsButton.forceActiveFocus(Qt.TabFocusReason)
        }
    }

    // One route for keyboard, D-pad and analog input. Geometry is read when a key
    // arrives, so resized and wrapped rows do not retain stale directional links.
    property var gameReturnControl: null
    property var lastNavigationControl: null

    function navigationButtons(usableOnly) {
        const buttons = [header.homeButton, header.libraryButton, header.statsButton,
                         header.settingsButton, header.leaveButton, consoleButton, showButton, sourceButton, sortButton,
                         consoleViewButton, layoutButton, searchButton, filtersButton,
                         viewButton, favoriteButton]
        return usableOnly ? buttons.filter(function(button) {
            return button.visible && button.enabled
        }) : buttons
    }

    function buttonCenter(button) {
        return button.mapToItem(root, button.width / 2, button.height / 2)
    }

    function navigateControls(control, event) {
        if (root.searchOpen || root.browseOpen)
            return
        const key = event.key
        if (key !== Qt.Key_Up && key !== Qt.Key_Down
                && key !== Qt.Key_Left && key !== Qt.Key_Right)
            return
        const vertical = key === Qt.Key_Up || key === Qt.Key_Down
        const forward = key === Qt.Key_Down || key === Qt.Key_Right
        const origin = buttonCenter(control)
        let target = null
        let rowDistance = Infinity
        let crossDistance = Infinity
        for (const candidate of navigationButtons(true)) {
            if (candidate === control)
                continue
            const point = buttonCenter(candidate)
            const along = vertical ? point.y - origin.y : point.x - origin.x
            const across = vertical ? Math.abs(point.x - origin.x) : Math.abs(point.y - origin.y)
            if ((forward ? along <= 3 : along >= -3) || (!vertical && across > 3))
                continue
            const distance = Math.abs(along)
            if (distance < rowDistance - 3
                    || (Math.abs(distance - rowDistance) <= 3 && across < crossDistance)) {
                target = candidate
                rowDistance = distance
                crossDistance = across
            }
        }
        if (target) {
            target.forceActiveFocus(Qt.TabFocusReason)
        } else if (key === Qt.Key_Down && root.activeGameView().count > 0) {
            root.gameReturnControl = control
            root.focusGrid()
        }
        // Boundaries stay in this row instead of leaking to another surface.
        event.accepted = true
    }

    function returnToControls() {
        let target = root.gameReturnControl
        if (!target || !target.visible || !target.enabled)
            target = root.detailView && viewButton.enabled ? viewButton : showButton
        target.forceActiveFocus(Qt.TabFocusReason)
    }

    function tabTarget(control, forward) {
        const buttons = navigationButtons(true)
        if (root.activeGameView().count > 0)
            buttons.push(root.activeGameView())
        if (buttons.length === 0)
            return null
        const current = buttons.indexOf(control)
        const next = current < 0 ? 0 : (current + (forward ? 1 : -1) + buttons.length) % buttons.length
        return buttons[next]
    }

    function repairNavigationFocus() {
        if (!root.visible || !root.enabled || !root.activeFocus || root.searchOpen || root.browseOpen)
            return
        const focused = root.Window.window.activeFocusItem
        if ((root.gridFocused && root.activeGameView().count === 0)
                || (navigationButtons(false).indexOf(focused) >= 0 && (!focused.visible || !focused.enabled))
                || (focused === root && root.lastNavigationControl
                    && (!root.lastNavigationControl.visible || !root.lastNavigationControl.enabled)))
            root.focusGrid()
    }

    component NavigationButton: GlassButton {
        id: navigationButton
        KeyNavigation.tab: root.tabTarget(navigationButton, true)
        KeyNavigation.backtab: root.tabTarget(navigationButton, false)
        Keys.onPressed: function(event) { root.navigateControls(navigationButton, event) }
        onActiveFocusChanged: {
            if (activeFocus)
                root.lastNavigationControl = navigationButton
        }
        onVisibleChanged: Qt.callLater(root.repairNavigationFocus)
        onEnabledChanged: Qt.callLater(root.repairNavigationFocus)
    }

    function toggleLibraryView() {
        const hadGameFocus = root.gridFocused
        Preferences.couchLibraryView = root.detailView ? "grid" : "detail"
        if (hadGameFocus)
            root.focusGrid()
    }

    function toggleControls() {
        if (searchOpen || browseOpen) {
            return
        }
        if (root.gridFocused) {
            if (root.detailView) {
                viewButton.forceActiveFocus(Qt.TabFocusReason)
            } else {
                layoutButton.forceActiveFocus(Qt.TabFocusReason)
            }
        } else {
            const focused = root.Window.window.activeFocusItem
            if (navigationButtons(true).indexOf(focused) >= 0)
                root.gameReturnControl = focused
            focusGrid()
        }
    }

    readonly property string sourceLabel: {
        const chosen = root.libraryModel.sourceFilters
        if (!chosen || chosen.length === 0)
            return "ALL"
        if (chosen.length === 1)
            return chosen[0].toUpperCase()
        const grouped = root.libraryModel.sourceFilter
        if (grouped && grouped.toUpperCase() === "EMULATED")
            return "EMULATED"
        return chosen.length + " SOURCES"
    }
    // Filters chosen in the panel that nothing else on the bar states. FILTERS lights up
    // while any is on, which is what tells a narrowed library from a broken one. The label
    // keeps its width: at 1080p the bar is full, and a longer one wraps it onto a second row.
    readonly property int panelFilterCount:
        (root.libraryModel.mode === 3 ? 1 : 0)
        + (root.libraryModel.availability !== 0 ? 1 : 0)
        + (root.libraryModel.completionFilter !== "" ? 1 : 0)
        + (root.libraryModel.collectionFilter !== "" ? 1 : 0)
        + (root.libraryModel.tagFilter !== "" ? 1 : 0)
        + (root.libraryModel.genreFilter !== "" ? 1 : 0)
        + (root.libraryModel.decadeFilter !== "" ? 1 : 0)
        + (root.libraryModel.platformFilter !== "" ? 1 : 0)
        + (root.libraryModel.reviewFilter !== "" ? 1 : 0)
    // Recently played is always listed newest first, whatever the library is sorted by.
    readonly property string sortLabel:
        root.libraryModel.mode === 2 || root.libraryModel.sortMode === 1 ? "RECENT"
      : root.libraryModel.sortMode === 2 ? "PLAYTIME"
      : root.libraryModel.sortMode === 3 ? "RATING"
      : root.libraryModel.sortMode === 4 ? "POPULARITY"
      : root.libraryModel.sortMode === 5 ? "INSTALLED" : "TITLE"

    function selectMode(mode) {
        libraryModel.mode = mode
        currentIndex = libraryModel.rowCount() > 0 ? 0 : -1
    }

    function cycleSource() {
        const current = root.libraryModel.sourceFilter
        const index = root.sourceOptions.findIndex(function(option) { return option.value === current })
        root.libraryModel.sourceFilter = root.sourceOptions[(index + 1) % root.sourceOptions.length].value
    }

    function openSearch() {
        searchInitial = libraryModel.searchText
        couchKeyboard.value = searchInitial
        searchOpen = true
        Qt.callLater(couchKeyboard.focusKeyboard)
    }

    function openBrowse() {
        couchBrowse.categoryIndex = 0
        couchBrowse.rebuildOptions()
        browseOpen = true
        Qt.callLater(couchBrowse.focusPanel)
    }

    function closeBrowse() {
        browseOpen = false
        currentIndex = libraryModel.rowCount() > 0
                       ? Math.max(0, Math.min(currentIndex,
                                             libraryModel.rowCount() - 1))
                       : -1
        refreshCurrentGame()
        Qt.callLater(function() {
            filtersButton.forceActiveFocus(Qt.TabFocusReason)
        })
    }

    function closeSearch(accepted) {
        if (!accepted) {
            libraryModel.searchText = searchInitial
        }
        searchOpen = false
        currentIndex = libraryModel.rowCount() > 0 ? 0 : -1
        Qt.callLater(function() {
            // With no match there is no grid to focus: stay on Search to change it.
            if (accepted && root.libraryModel.rowCount() > 0) {
                root.focusGrid()
            } else {
                searchButton.forceActiveFocus(Qt.TabFocusReason)
            }
        })
    }

    // A view stops following its currentIndex binding once anything assigns it, so a
    // selection set here (a sort, a filter, a return from details) is handed to the view.
    // Otherwise the hero shows one game while the focused card is another.
    function syncViewIndex() {
        const view = root.activeGameView()
        if (!view.model || view.currentIndex === root.currentIndex)
            return
        root.updatingGameViews = true
        view.currentIndex = root.currentIndex
        root.updatingGameViews = false
    }

    onCurrentIndexChanged: {
        refreshCurrentGame()
        syncViewIndex()
    }
    onVisibleChanged: if (visible) syncViewIndex()
    onLibraryModelChanged: {
        syncGameViews()
        refreshCurrentGame()
    }
    onDetailViewChanged: syncGameViews()

    Connections {
        target: root.libraryModel
        function onModelAboutToBeReset() {
            if (root.currentIndex >= 0 && root.currentIndex < root.libraryModel.rowCount()) {
                const game = root.libraryModel.get(root.currentIndex)
                root.pendingCurrent = { source: game.source, runner: game.runner || "",
                                        appId: game.appId }
            } else {
                root.pendingCurrent = null
            }
        }
        function onModelReset() {
            const needsInitialFocus = root.currentIndex < 0
            const pending = root.pendingCurrent
            root.pendingCurrent = null
            const matched = pending
                            ? root.libraryModel.indexOf(pending.source, pending.runner,
                                                        pending.appId)
                            : -1
            root.currentIndex = matched >= 0 ? matched
                                : root.libraryModel.rowCount() > 0
                                  ? Math.max(0, Math.min(root.currentIndex,
                                                        root.libraryModel.rowCount() - 1))
                                  : -1
            root.refreshCurrentGame()
            root.syncViewIndex()
            if (needsInitialFocus && root.currentIndex >= 0 && root.visible
                    && root.gridFocused && !root.searchOpen && !root.browseOpen) {
                Qt.callLater(root.focusGrid)
            }
        }
        function onRowsInserted() {
            const needsInitialFocus = root.currentIndex < 0
            if (needsInitialFocus && root.libraryModel.rowCount() > 0) {
                root.currentIndex = 0
            }
            root.refreshCurrentGame()
            if (needsInitialFocus && root.currentIndex >= 0 && root.visible
                    && root.gridFocused && !root.searchOpen && !root.browseOpen) {
                Qt.callLater(root.focusGrid)
            }
        }
        function onRowsRemoved() {
            root.currentIndex = root.libraryModel.rowCount() > 0
                                ? Math.max(0, Math.min(root.currentIndex,
                                                      root.libraryModel.rowCount() - 1))
                                : -1
            root.refreshCurrentGame()
        }
        function onDataChanged() { root.refreshCurrentGame() }
    }

    Rectangle {
        anchors.fill: parent
        color: Qt.alpha(Theme.darkerBackground, Math.max(0.90, Theme.surfaceAlpha))
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop {
                position: 0
                color: root.currentGame.accentStart
                       ? Qt.alpha(root.currentGame.accentStart, 0.38)
                       : Qt.alpha(Theme.accent, 0.24)
            }
            GradientStop {
                position: 0.52
                color: Qt.alpha(Theme.darkerBackground, 0.74)
            }
            GradientStop {
                position: 1
                color: Qt.alpha(Theme.darkerBackground, 0.96)
            }
        }
    }

    Image {
        id: heroArtwork
        anchors.fill: parent
        source: root.currentGame.heroPath || ""
        asynchronous: true
        cache: false
        fillMode: Image.PreserveAspectCrop
        sourceSize.width: Math.ceil(width * Math.max(1, Screen.devicePixelRatio) / 128) * 128
        sourceSize.height: Math.ceil(height * Math.max(1, Screen.devicePixelRatio) / 128) * 128
        opacity: status === Image.Ready ? 0.58 : 0

        Behavior on opacity {
            enabled: !Preferences.reducedMotion
            NumberAnimation { duration: 220 }
        }
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.alpha(Theme.darkerBackground, 0.12) }
            GradientStop { position: 0.58; color: Qt.alpha(Theme.darkerBackground, 0.62) }
            GradientStop { position: 1; color: Qt.alpha(Theme.darkerBackground, 0.98) }
        }
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            orientation: Gradient.Horizontal
            GradientStop { position: 0; color: Qt.alpha(Theme.darkerBackground, 0.94) }
            GradientStop { position: 0.58; color: Qt.alpha(Theme.darkerBackground, 0.34) }
            GradientStop { position: 1; color: Qt.alpha(Theme.darkerBackground, 0.12) }
        }
    }

    Rectangle {
        anchors.left: topBar.left
        anchors.right: topBar.right
        anchors.top: topBar.top
        anchors.bottom: topBar.bottom
        anchors.margins: -12 * root.uiScale
        radius: Math.max(12 * root.uiScale, Theme.cornerRadius * 2)
        color: Qt.alpha(Theme.background, Math.min(0.78, Theme.surfaceAlpha * 0.78))
        border.color: Qt.alpha(Theme.foreground, 0.12)
    }

    ColumnLayout {
        id: topBar
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.topMargin: 32 * root.uiScale
        anchors.leftMargin: 54 * root.uiScale
        anchors.rightMargin: 54 * root.uiScale
        spacing: 12 * root.uiScale

        GameModeHeader {
            id: header
            current: "library"
            uiScale: root.uiScale
            navigate: root.navigateControls
            tabTarget: root.tabTarget
            buttonChanged: function(button) {
                if (button.activeFocus) root.lastNavigationControl = button
                Qt.callLater(root.repairNavigationFocus)
            }
            homeName: "couchHomeButton"
            libraryName: "couchLibraryButton"
            statsName: "couchStatsButton"
            settingsName: "couchSettingsButton"
            leaveName: "couchDesktopButton"
            onHomeRequested: root.homeRequested()
            onLibraryRequested: root.focusGrid()
            onStatsRequested: root.statsRequested()
            onSettingsRequested: root.settingsRequested()
            onLeaveRequested: root.desktopRequested()
        }
        Flow {
            Layout.fillWidth: true
            spacing: 7 * root.uiScale

            NavigationButton {
                id: consoleButton
                objectName: "couchConsoleButton"
                // Inside a console the grid only shows that system's cartridges;
                // this is the visible way back on a controller.
                visible: root.libraryModel.consoleTitle.length > 0
                text: "\u2190 " + root.libraryModel.consoleTitle.toUpperCase()
                compact: true
                displayScale: Math.max(1, root.uiScale * 1.18)
                onClicked: {
                    root.libraryModel.consoleFilter = ""
                    root.currentIndex = root.libraryModel.rowCount() > 0 ? 0 : -1
                }
            }
            // What the library is showing, and what it is filtered and sorted by, are stated on
            // the bar rather than hidden inside Browse. Being unable to tell that only one
            // source was selected is what made the library look broken.
            NavigationButton {
                id: showButton
                objectName: "couchShowButton"
                text: "SHOW: " + (root.libraryModel.mode === 1 ? "FAVORITES" : root.libraryModel.mode === 2 ? "RECENT" : "ALL")
                Accessible.name: "Showing " + (root.libraryModel.mode === 1 ? "favorites" : root.libraryModel.mode === 2 ? "recently played" : "all games")
                compact: true
                displayScale: Math.max(1, root.uiScale * 1.18)
                selected: root.libraryModel.mode !== 0
                onClicked: root.selectMode((root.libraryModel.mode + 1) % 3)
            }
            NavigationButton {
                id: sourceButton
                objectName: "couchSourceButton"
                text: "SOURCE: " + root.sourceLabel
                Accessible.name: "Source filter: " + root.sourceLabel.toLowerCase()
                compact: true
                displayScale: Math.max(1, root.uiScale * 1.18)
                selected: root.libraryModel.sourceFilters.length > 0
                onClicked: root.cycleSource()
            }
            NavigationButton {
                id: sortButton
                objectName: "couchSortButton"
                text: "SORT: " + root.sortLabel
                Accessible.name: "Sorted by " + root.sortLabel.toLowerCase()
                compact: true
                displayScale: Math.max(1, root.uiScale * 1.18)
                selected: root.libraryModel.sortMode !== 0
                onClicked: {
                    root.libraryModel.sortMode = (root.libraryModel.sortMode + 1) % 6
                    root.currentIndex = root.libraryModel.rowCount() > 0 ? 0 : -1
                    root.refreshCurrentGame()
                }
            }
            NavigationButton {
                id: consoleViewButton
                objectName: "couchConsoleViewButton"
                text: "CONSOLES"
                Accessible.name: "Console view: " + (root.libraryModel.expandConsoles ? "games" : "cards")
                compact: true
                displayScale: Math.max(1, root.uiScale * 1.18)
                selected: !root.libraryModel.expandConsoles
                onClicked: {
                    root.libraryModel.expandConsoles = !root.libraryModel.expandConsoles
                    root.currentIndex = root.libraryModel.rowCount() > 0 ? 0 : -1
                    root.refreshCurrentGame()
                }
            }
            NavigationButton {
                id: layoutButton
                objectName: "couchLayoutButton"
                text: root.detailView ? "VIEW: DETAIL" : "VIEW: GRID"
                iconText: root.detailView ? "▤" : "▦"
                compact: true
                displayScale: Math.max(1, root.uiScale * 1.18)
                selected: true
                onClicked: root.toggleLibraryView()
            }
            NavigationButton {
                id: searchButton
                objectName: "couchSearchButton"
                text: root.libraryModel.searchText.length > 0 ? "SEARCH · " + root.libraryModel.searchText.substring(0, 12).toUpperCase() + (root.libraryModel.searchText.length > 12 ? "…" : "") : "SEARCH"
                compact: true
                displayScale: Math.max(1, root.uiScale * 1.18)
                onClicked: root.openSearch()
            }
            NavigationButton {
                id: filtersButton
                objectName: "couchFiltersButton"
                text: "FILTERS"
                Accessible.name: root.panelFilterCount > 0
                                 ? "Filters, " + root.panelFilterCount + " on" : "Filters"
                selected: root.panelFilterCount > 0
                compact: true
                displayScale: Math.max(1, root.uiScale * 1.18)
                onClicked: root.openBrowse()
            }
        }
    }

    Item {
        id: heroCoverFrame
        anchors.top: topBar.bottom
        anchors.topMargin: 44 * root.uiScale
        anchors.right: parent.right
        anchors.rightMargin: 116 * root.uiScale
        // Shrinks to the space above the card strip, which the toolbar leaves short on a
        // small display, such as 1200x675 at scale 1.6.
        width: Math.min(330 * root.uiScale,
                        Math.max(0, gameStrip.y - y - 24 * root.uiScale) / 1.5)
        height: width * 1.5
        visible: root.detailView && gameStrip.count > 0 && root.width >= 1200

        Rectangle {
            anchors.fill: parent
            anchors.margins: 14 * root.uiScale
            rotation: 7
            radius: 18 * root.uiScale
            color: Qt.alpha(root.currentGame.accentEnd || Theme.accent, 0.18)
            border.color: Qt.alpha(Theme.brightForeground, 0.10)
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: 8 * root.uiScale
            rotation: -4
            radius: 18 * root.uiScale
            color: Qt.alpha(root.currentGame.accentStart || Theme.green, 0.24)
            border.color: Qt.alpha(Theme.brightForeground, 0.12)
        }

        Rectangle {
            id: featuredCover
            anchors.fill: parent
            radius: 16 * root.uiScale
            clip: true
            border.width: 2
            border.color: Qt.alpha(Theme.brightForeground, 0.22)
            gradient: Gradient {
                GradientStop {
                    position: 0
                    color: root.currentGame.accentStart || Theme.accent
                }
                GradientStop {
                    position: 1
                    color: root.currentGame.accentEnd || Theme.darkerBackground
                }
            }

            CoverArtwork {
                anchors.fill: parent
                source: root.currentGame.coverPath || ""
            }

            Rectangle {
                anchors.fill: parent
                visible: !root.currentGame.coverPath
                color: "transparent"

                Rectangle {
                    width: parent.width * 0.9
                    height: width
                    radius: width / 2
                    x: parent.width * 0.44
                    y: -height * 0.2
                    color: Qt.alpha(Theme.brightForeground, 0.11)
                }
                Rectangle {
                    width: parent.width * 0.72
                    height: width
                    radius: width / 2
                    x: -width * 0.38
                    y: parent.height * 0.5
                    color: Qt.alpha(Theme.darkerBackground, 0.2)
                }
                Text {
                    anchors.centerIn: parent
                    text: root.currentGame.coverMark || "◇"
                    color: Qt.alpha(Theme.brightForeground, 0.88)
                    font.family: Theme.fontFamily
                    font.pixelSize: 92 * root.uiScale
                    font.weight: Font.Light
                }
            }

            Rectangle {
                anchors.fill: parent
                visible: root.currentGame.installed === false
                color: Qt.alpha(Theme.darkerBackground, 0.38)
            }
        }
    }

    Column {
        id: heroCopy
        anchors.left: parent.left
        anchors.leftMargin: 64 * root.uiScale
        anchors.bottom: gameStrip.top
        anchors.bottomMargin: 42 * root.uiScale
        width: Math.min(parent.width * 0.58, 920 * root.uiScale)
        spacing: 12 * root.uiScale
        visible: root.detailView && gameStrip.count > 0

        Text {
            width: parent.width
            text: ((root.currentIndex + 1) + " / " + root.libraryModel.rowCount()
                   + "  ·  " + (root.currentGame.source || "LIBRARY")
                   + (root.currentGame.year ? "  ·  " + root.currentGame.year : "")).toUpperCase()
            textFormat: Text.PlainText
            color: Theme.accent
            font.family: Theme.fontFamily
            font.pixelSize: 13 * root.uiScale
            font.weight: Font.Bold
            font.letterSpacing: 1.8
            elide: Text.ElideRight
        }

        Image {
            id: logoArtwork
            width: Math.min(parent.width * 0.72, 560 * root.uiScale)
            height: 120 * root.uiScale
            source: root.currentGame.logoPath || ""
            fillMode: Image.PreserveAspectFit
            horizontalAlignment: Image.AlignLeft
            visible: status === Image.Ready
            sourceSize.width: Math.ceil(width * Math.max(1, Screen.devicePixelRatio))
        }

        Text {
            width: parent.width
            text: root.currentGame.title || ""
            textFormat: Text.PlainText
            color: Theme.brightForeground
            font.family: Theme.fontFamily
            font.pixelSize: 50 * root.uiScale
            font.weight: Font.Bold
            wrapMode: Text.Wrap
            maximumLineCount: 2
            elide: Text.ElideRight
            visible: !logoArtwork.visible
        }

        Text {
            width: parent.width
            text: root.currentGame.description || root.currentGame.subtitle || ""
            textFormat: Text.PlainText
            color: Qt.alpha(Theme.brightForeground, 0.78)
            font.family: Theme.fontFamily
            font.pixelSize: 17 * root.uiScale
            lineHeight: 1.22
            wrapMode: Text.Wrap
            maximumLineCount: 3
            elide: Text.ElideRight
        }


        Row {
            spacing: 10 * root.uiScale

            NavigationButton {
                id: viewButton
                objectName: "couchViewButton"
                text: "VIEW GAME"
                iconText: "▶"
                primary: true
                displayScale: Math.max(1, root.uiScale * 1.2)
                enabled: root.currentIndex >= 0 && root.currentIndex < root.libraryModel.rowCount()
                onClicked: root.gameActivated(root.currentIndex)
            }
            NavigationButton {
                id: favoriteButton
                objectName: "couchFavoriteButton"
                selectable: true
                selected: !!root.currentGame.favorite
                text: root.currentGame.favorite ? "FAVORITED" : "ADD FAVORITE"
                Accessible.description: root.currentGame.favorite ? "Press to remove from favorites" : ""
                iconDelegate: HeartIcon {
                    filled: favoriteButton.selected
                    color: filled ? Theme.accent : favoriteButton.iconColor
                    size: favoriteButton.iconSize + 2 * favoriteButton.displayScale
                }
                displayScale: Math.max(1, root.uiScale * 1.2)
                enabled: root.currentIndex >= 0
                onClicked: root.favoriteToggled(root.currentIndex)
            }
        }
    }

    Column {
        objectName: "couchEmptyState"
        anchors.centerIn: parent
        spacing: 14 * root.uiScale
        visible: root.activeGameView().count === 0

        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: root.scanning ? "SCANNING YOUR LIBRARY" : "NO GAMES HERE"
            color: Theme.brightForeground
            font.family: Theme.fontFamily
            font.pixelSize: 26 * root.uiScale
            font.weight: Font.Bold
        }
        Text {
            anchors.horizontalCenter: parent.horizontalCenter
            text: root.scanning ? "Looking for installed games and artwork."
                                : "Change the library view or rescan from Settings."
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: 15 * root.uiScale
        }
    }

    ListView {
        id: gameStrip
        objectName: "couchGameStrip"
        activeFocusOnTab: true
        KeyNavigation.priority: KeyNavigation.BeforeItem
        KeyNavigation.tab: root.tabTarget(gameStrip, true)
        KeyNavigation.backtab: root.tabTarget(gameStrip, false)
        visible: root.detailView
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: hintBar.top
        anchors.leftMargin: 52 * root.uiScale
        anchors.rightMargin: 52 * root.uiScale
        anchors.bottomMargin: 22 * root.uiScale
        height: 260 * root.uiScale
        orientation: ListView.Horizontal
        spacing: 14 * root.uiScale
        clip: true
        cacheBuffer: Math.max(0, width)
        model: null
        currentIndex: root.currentIndex
        keyNavigationEnabled: true
        onCountChanged: Qt.callLater(root.repairNavigationFocus)
        highlightFollowsCurrentItem: true
        highlight: Item {
            Rectangle {
                anchors.top: parent.top
                anchors.topMargin: root.uiScale
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width
                height: 233 * root.uiScale
                radius: 16 * root.uiScale
                color: Qt.alpha(Theme.accent, 0.18)
                border.width: 2 * root.uiScale
                border.color: Qt.alpha(Theme.accent, 0.72)
            }
        }
        highlightMoveDuration: Preferences.reducedMotion ? 0 : 90
        highlightResizeDuration: Preferences.reducedMotion ? 0 : 90
        highlightRangeMode: ListView.ApplyRange
        preferredHighlightBegin: width * 0.08
        preferredHighlightEnd: width * 0.72
        boundsBehavior: Flickable.StopAtBounds

        onCurrentIndexChanged: {
            if (visible && !root.updatingGameViews) {
                root.currentIndex = currentIndex
            }
        }

        function navigateUpInput(event) {
            root.returnToControls()
            event.accepted = true
        }
        function controllerUp() { const action = { accepted: false }; navigateUpInput(action); return action.accepted }
        Keys.onUpPressed: event => navigateUpInput(event)

        function acceptInput(event) {
            if (currentIndex >= 0 && currentIndex < count) {
                root.gameActivated(currentIndex)
            }
            event.accepted = true
        }
        function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
        Keys.onReturnPressed: event => acceptInput(event)
        Keys.onEnterPressed: function(event) {
            if (currentIndex >= 0 && currentIndex < count) {
                root.gameActivated(currentIndex)
            }
            event.accepted = true
        }

        delegate: FocusScope {
            id: card
            required property int index
            required property string title
            required property string subtitle
            required property string coverPath
            required property string coverMark
            required property string source
            required property string appId
            required property bool installed
            required property bool favorite
            required property string completionStatus
            required property color accentStart
            required property color accentEnd
            required property bool keyboardOnly

            width: 160 * root.uiScale
            height: gameStrip.height
            z: 1
            Accessible.name: title
            Accessible.description: GameAccessibility.cardDescription({
                source: source || subtitle, favorite: favorite,
                completionStatus: completionStatus, installed: installed, keyboardOnly: keyboardOnly
            })
            Accessible.role: Accessible.ListItem
            Accessible.onPressAction: if (index >= 0) root.gameActivated(index)

            function requestMissingCover() {
                if (visible && coverPath.length === 0)
                    root.coverRequested(source, appId)
            }
            Component.onCompleted: requestMissingCover()
            onAppIdChanged: requestMissingCover()
            onCoverPathChanged: requestMissingCover()
            Timer {
                interval: 1000
                repeat: true
                running: root.visible && gameStrip.visible && card.visible && card.coverPath.length === 0
                         && card.x + card.width > gameStrip.contentX
                         && card.x < gameStrip.contentX + gameStrip.width
                onTriggered: card.requestMissingCover()
            }

            Rectangle {
                id: cover
                anchors.top: parent.top
                anchors.topMargin: 8 * root.uiScale
                anchors.horizontalCenter: parent.horizontalCenter
                width: 146 * root.uiScale
                height: width * 1.5
                radius: 10 * root.uiScale
                clip: true
                border.width: gameStrip.currentIndex === card.index ? 5 : 1
                border.color: gameStrip.currentIndex === card.index
                              ? Theme.brightForeground : Qt.alpha(Theme.foreground, 0.16)
                gradient: Gradient {
                    GradientStop { position: 0; color: card.accentStart }
                    GradientStop { position: 1; color: card.accentEnd }
                }

                CoverArtwork {
                    anchors.fill: parent
                    source: card.coverPath
                }

                Text {
                    anchors.centerIn: parent
                    visible: card.coverPath.length === 0
                    text: card.coverMark
                    color: Qt.alpha(Theme.brightForeground, 0.86)
                    font.family: Theme.fontFamily
                    font.pixelSize: 42 * root.uiScale
                }

                // Keyboard and mouse only, such as most Game Vibes games: said before it is
                // launched with a pad in hand. The guide's Quit still gets a pad user out.
                Rectangle {
                    objectName: "couchKeyboardBadgeA"
                    visible: card.keyboardOnly
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.margins: 8 * root.uiScale
                    height: (UiMetrics.caption + 10) * root.uiScale
                    width: keyboardLabelA.implicitWidth + 18 * root.uiScale
                    radius: height / 2
                    // Opaque, like the desktop status pill, so it reads on any artwork.
                    color: Theme.darkerBackground
                    border.color: Qt.alpha(Theme.brightForeground, 0.20)
                    Text {
                        id: keyboardLabelA
                        anchors.centerIn: parent
                        text: "KEYBOARD"
                        textFormat: Text.PlainText
                        color: {
                            Theme.brightForeground
                            Theme.darkerBackground
                            return Theme.readableOn(Theme.darkerBackground)
                        }
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.caption * root.uiScale
                        font.weight: Font.Bold
                        font.letterSpacing: 0.5
                    }
                }

                Rectangle {
                    anchors.fill: parent
                    anchors.margins: cover.border.width
                    visible: !card.installed
                    color: Qt.alpha(Theme.darkerBackground, 0.52)
                }

                Rectangle {
                    visible: card.favorite
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.margins: 8 * root.uiScale
                    width: 28 * root.uiScale
                    height: width
                    radius: width / 2
                    // Opaque accent with a drawn heart, as on the desktop library cards.
                    color: Theme.accent

                    Loader {
                        active: card.favorite
                        anchors.centerIn: parent
                        sourceComponent: HeartIcon {
                            filled: true
                            size: 14 * root.uiScale
                            color: {
                                Theme.brightForeground
                                Theme.darkerBackground
                                return Theme.readableOn(Theme.accent)
                            }
                        }
                    }
                }

                Rectangle {
                    visible: gameStrip.currentIndex === card.index
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 8 * root.uiScale
                    color: Theme.accent
                }
            }

            Text {
                anchors.top: cover.bottom
                anchors.topMargin: 9 * root.uiScale
                width: parent.width
                text: card.title
                textFormat: Text.PlainText
                color: gameStrip.currentIndex === card.index
                       ? Theme.brightForeground : Theme.foreground
                font.family: Theme.fontFamily
                font.pixelSize: 14 * root.uiScale
                font.weight: gameStrip.currentIndex === card.index ? Font.Bold : Font.Medium
                elide: Text.ElideRight
            }

            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    gameStrip.currentIndex = card.index
                    gameStrip.forceActiveFocus(Qt.MouseFocusReason)
                }
                onDoubleClicked: if (card.index >= 0) root.gameActivated(card.index)
            }

            opacity: gameStrip.currentIndex === card.index ? 1 : 0.58
            Behavior on opacity {
                enabled: !Preferences.reducedMotion
                NumberAnimation { duration: 90; easing.type: Easing.OutCubic }
            }
        }
    }

    Rectangle {
        anchors.fill: gameGrid
        anchors.margins: -16 * root.uiScale
        visible: gameGrid.visible
        radius: Math.max(16 * root.uiScale, Theme.cornerRadius * 2)
        color: Qt.alpha(Theme.background, Math.min(0.64, Theme.surfaceAlpha * 0.64))
        border.color: Qt.alpha(Theme.foreground, 0.11)
    }

    GridView {
        id: gameGrid
        objectName: "couchGameGrid"
        activeFocusOnTab: true
        KeyNavigation.priority: KeyNavigation.BeforeItem
        KeyNavigation.tab: root.tabTarget(gameGrid, true)
        KeyNavigation.backtab: root.tabTarget(gameGrid, false)
        visible: !root.detailView
        anchors.top: topBar.bottom
        anchors.bottom: hintBar.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.topMargin: 38 * root.uiScale
        anchors.bottomMargin: 24 * root.uiScale
        anchors.leftMargin: 58 * root.uiScale
        anchors.rightMargin: 58 * root.uiScale
        readonly property real coverScale: Preferences.couchCoverSize / 100
        cellWidth: width / columnCount
        cellHeight: (258 * coverScale + 92) * root.uiScale
        onCellWidthChanged: Qt.callLater(function() { if (gameGrid.currentIndex >= 0) gameGrid.positionViewAtIndex(gameGrid.currentIndex, GridView.Contain) })
        readonly property int columnCount: Math.max(1, Math.floor(width / ((196 * coverScale + 16) * root.uiScale)))
        model: null
        currentIndex: root.currentIndex
        keyNavigationEnabled: true
        onCountChanged: Qt.callLater(root.repairNavigationFocus)
        highlightFollowsCurrentItem: true
        highlight: Item {}
        highlightMoveDuration: Preferences.reducedMotion ? 0 : 90
        boundsBehavior: Flickable.StopAtBounds
        clip: true
        cacheBuffer: Math.max(0, height)

        onCurrentIndexChanged: {
            if (visible && !root.updatingGameViews) {
                root.currentIndex = currentIndex
            }
        }

        function navigateUpInput(event) {
            if (currentIndex >= 0 && currentIndex < columnCount) {
                root.returnToControls()
                event.accepted = true
            } else {
                event.accepted = false
            }
        }
        function controllerUp() { const action = { accepted: false }; navigateUpInput(action); return action.accepted }
        Keys.onUpPressed: event => navigateUpInput(event)

        function acceptInput(event) {
            if (currentIndex >= 0 && currentIndex < count) {
                root.gameActivated(currentIndex)
            }
            event.accepted = true
        }
        function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
        Keys.onReturnPressed: event => acceptInput(event)
        Keys.onEnterPressed: function(event) {
            if (currentIndex >= 0 && currentIndex < count) {
                root.gameActivated(currentIndex)
            }
            event.accepted = true
        }

        delegate: Item {
            id: gridCard
            required property int index
            required property string title
            required property string subtitle
            required property string coverPath
            required property string coverMark
            required property string source
            required property string appId
            required property bool installed
            required property bool favorite
            required property int rating
            required property int hours
            required property string completionStatus
            required property color accentStart
            required property color accentEnd
            required property bool keyboardOnly

            readonly property bool current: gameGrid.currentIndex === index

            width: 196 * gameGrid.coverScale * root.uiScale
            height: (258 * gameGrid.coverScale + 72) * root.uiScale
            transform: Translate { x: (gameGrid.cellWidth - gridCard.width) / 2 }
            transformOrigin: Item.TopLeft
            scale: current ? 1.025 : 1
            z: current ? 2 : 1
            Accessible.name: title
            Accessible.description: GameAccessibility.cardDescription({
                source: source || subtitle, playtime: hours > 0 ? hours + "h" : "", rating: rating,
                favorite: favorite, completionStatus: completionStatus, installed: installed,
                keyboardOnly: keyboardOnly
            })
            Accessible.role: Accessible.ListItem
            Accessible.onPressAction: if (index >= 0) root.gameActivated(index)

            Behavior on scale {
                enabled: !Preferences.reducedMotion
                NumberAnimation { duration: 90; easing.type: Easing.OutCubic }
            }

            function requestMissingCover() {
                if (visible && coverPath.length === 0)
                    root.coverRequested(source, appId)
            }
            Component.onCompleted: requestMissingCover()
            onAppIdChanged: requestMissingCover()
            onCoverPathChanged: requestMissingCover()
            Timer {
                interval: 1000
                repeat: true
                running: root.visible && gameGrid.visible && gridCard.visible && gridCard.coverPath.length === 0
                         && gridCard.y + gridCard.height > gameGrid.contentY
                         && gridCard.y < gameGrid.contentY + gameGrid.height
                onTriggered: gridCard.requestMissingCover()
            }

            Rectangle {
                anchors.fill: parent
                radius: Math.max(12 * root.uiScale, Theme.cornerRadius * 1.5)
                color: Qt.alpha(Theme.background, gridCard.current ? 0.90 : 0.58)
                border.width: gridCard.current ? 4 * root.uiScale : 1
                border.color: gridCard.current
                              ? Theme.accent : Qt.alpha(Theme.foreground, 0.14)

                Rectangle {
                    anchors.fill: parent
                    anchors.margins: gridCard.current ? 7 * root.uiScale : 0
                    radius: Math.max(8 * root.uiScale, Theme.cornerRadius)
                    visible: gridCard.current
                    color: "transparent"
                    border.width: 1
                    border.color: Qt.alpha(Theme.brightForeground, 0.46)
                }
            }

            Rectangle {
                id: gridCover
                anchors.top: parent.top
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.margins: 10 * root.uiScale
                height: 258 * gameGrid.coverScale * root.uiScale
                radius: Math.max(8 * root.uiScale, Theme.cornerRadius)
                clip: true
                gradient: Gradient {
                    GradientStop { position: 0; color: gridCard.accentStart }
                    GradientStop { position: 1; color: gridCard.accentEnd }
                }

                CoverArtwork {
                    anchors.fill: parent
                    source: gridCard.coverPath
                }

                Text {
                    anchors.centerIn: parent
                    visible: gridCard.coverPath.length === 0
                    text: gridCard.coverMark
                    color: Qt.alpha(Theme.brightForeground, 0.88)
                    font.family: Theme.fontFamily
                    font.pixelSize: 48 * root.uiScale
                }

                // Keyboard and mouse only, such as most Game Vibes games: said before it is
                // launched with a pad in hand. The guide's Quit still gets a pad user out.
                Rectangle {
                    objectName: "couchKeyboardBadgeB"
                    visible: gridCard.keyboardOnly
                    anchors.top: parent.top
                    anchors.left: parent.left
                    anchors.margins: 8 * root.uiScale
                    height: (UiMetrics.caption + 10) * root.uiScale
                    width: keyboardLabelB.implicitWidth + 18 * root.uiScale
                    radius: height / 2
                    // Opaque, like the desktop status pill, so it reads on any artwork.
                    color: Theme.darkerBackground
                    border.color: Qt.alpha(Theme.brightForeground, 0.20)
                    Text {
                        id: keyboardLabelB
                        anchors.centerIn: parent
                        text: "KEYBOARD"
                        textFormat: Text.PlainText
                        color: {
                            Theme.brightForeground
                            Theme.darkerBackground
                            return Theme.readableOn(Theme.darkerBackground)
                        }
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.caption * root.uiScale
                        font.weight: Font.Bold
                        font.letterSpacing: 0.5
                    }
                }

                Rectangle {
                    anchors.fill: parent
                    visible: !gridCard.installed
                    color: Qt.alpha(Theme.darkerBackground, 0.52)
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: gridCard.current ? 10 * root.uiScale : 4 * root.uiScale
                    color: gridCard.current ? Theme.accent
                                            : Qt.alpha(Theme.brightForeground, 0.20)
                }

                Rectangle {
                    visible: gridCard.favorite
                    anchors.top: parent.top
                    anchors.right: parent.right
                    anchors.margins: 10 * root.uiScale
                    width: 32 * root.uiScale
                    height: width
                    radius: width / 2
                    color: Theme.accent
                    border.color: Qt.alpha(Theme.brightForeground, 0.28)

                    Loader {
                        active: gridCard.favorite
                        anchors.centerIn: parent
                        sourceComponent: HeartIcon {
                            filled: true
                            size: 16 * root.uiScale
                            color: {
                                Theme.brightForeground
                                Theme.darkerBackground
                                return Theme.readableOn(Theme.accent)
                            }
                        }
                    }
                }

                // Sitting in a fixed corner lets the eye read a column of ratings down the grid,
                // which a line of text under the card cannot do at television distance. Games
                // without a rating simply have no badge.
                Rectangle {
                    objectName: "couchCardRating"
                    visible: gridCard.rating >= 0
                    anchors.bottom: parent.bottom
                    anchors.right: parent.right
                    anchors.rightMargin: 10 * root.uiScale
                    anchors.bottomMargin: 14 * root.uiScale
                    width: gridRatingText.implicitWidth + 14 * root.uiScale
                    height: 26 * root.uiScale
                    radius: 5 * root.uiScale
                    color: Qt.alpha(Theme.darkerBackground, 0.86)
                    border.color: Qt.alpha(Theme.brightForeground, 0.24)

                    Text {
                        id: gridRatingText
                        anchors.centerIn: parent
                        text: gridCard.rating + "%"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: 13 * root.uiScale
                        font.weight: Font.DemiBold
                    }
                }

                Rectangle {
                    visible: gridCard.current
                    anchors.left: parent.left
                    anchors.top: parent.top
                    anchors.margins: 10 * root.uiScale
                    width: selectedText.implicitWidth + 16 * root.uiScale
                    height: 28 * root.uiScale
                    radius: height / 2
                    color: Theme.accent

                    Text {
                        id: selectedText
                        anchors.centerIn: parent
                        text: "SELECTED"
                        color: Theme.darkerBackground
                        font.family: Theme.fontFamily
                        font.pixelSize: 10 * root.uiScale
                        font.weight: Font.Bold
                        font.letterSpacing: 0.8
                    }
                }
            }

            Text {
                anchors.top: gridCover.bottom
                anchors.topMargin: 10 * root.uiScale
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: 11 * root.uiScale
                anchors.rightMargin: 11 * root.uiScale
                text: gridCard.title
                textFormat: Text.PlainText
                color: gridCard.current ? Theme.brightForeground : Theme.foreground
                font.family: Theme.fontFamily
                font.pixelSize: 16 * root.uiScale
                font.weight: gridCard.current ? Font.Bold : Font.DemiBold
                elide: Text.ElideRight
            }

            Text {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                anchors.leftMargin: 11 * root.uiScale
                anchors.rightMargin: 11 * root.uiScale
                anchors.bottomMargin: 8 * root.uiScale
                text: (gridCard.source || gridCard.subtitle || "LIBRARY").toUpperCase()
                      + (gridCard.hours > 0 ? " · " + gridCard.hours + "H" : "")
                textFormat: Text.PlainText
                color: gridCard.current ? Theme.accent : Theme.mutedText
                font.family: Theme.fontFamily
                font.pixelSize: 10 * root.uiScale
                font.weight: Font.DemiBold
                font.letterSpacing: 0.8
                elide: Text.ElideRight
            }

            MouseArea {
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: {
                    if (gridCard.index >= 0) gameGrid.currentIndex = gridCard.index
                    gameGrid.forceActiveFocus(Qt.MouseFocusReason)
                }
                onDoubleClicked: if (gridCard.index >= 0) root.gameActivated(gridCard.index)
            }

            opacity: gridCard.current ? 1 : 0.72
            Behavior on opacity {
                enabled: !Preferences.reducedMotion
                NumberAnimation { duration: 100 }
            }
        }
    }

    Row {
        id: hintBar
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: 54 * root.uiScale
        anchors.bottomMargin: 22 * root.uiScale
        spacing: 22 * root.uiScale

        Repeater {
            model: [
                { glyph: Controller.primaryGlyph, label: "OPEN" },
                { glyph: Controller.favoriteGlyph, label: "FAVORITE" },
                { glyph: Controller.toolbarGlyph, label: "CONTROLS" },
                { glyph: "START", label: GameMode.hasSession ? "LEAVE" : "DESKTOP" }
            ]

            Row {
                required property var modelData
                spacing: 7 * root.uiScale

                Rectangle {
                    width: Math.max(31 * root.uiScale, glyphText.implicitWidth + 14 * root.uiScale)
                    height: 31 * root.uiScale
                    radius: height / 2
                    color: Qt.alpha(Theme.foreground, 0.12)
                    border.color: Qt.alpha(Theme.foreground, 0.22)

                    Text {
                        id: glyphText
                        anchors.centerIn: parent
                        text: modelData.glyph
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: 11 * root.uiScale
                        font.weight: Font.Bold
                    }
                }

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.label
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: 12 * root.uiScale
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.8
                }
            }
        }
    }

    CouchKeyboard {
        id: couchKeyboard
        objectName: "couchKeyboard"
        anchors.fill: parent
        visible: root.searchOpen
        enabled: visible
        z: 50

        onValueEdited: function(value) {
            root.libraryModel.searchText = value
            root.currentIndex = root.libraryModel.rowCount() > 0 ? 0 : -1
        }
        onAccepted: function(value) {
            root.libraryModel.searchText = value
            root.closeSearch(true)
        }
        onCanceled: root.closeSearch(false)
    }

    CouchBrowsePanel {
        id: couchBrowse
        objectName: "couchBrowsePanel"
        anchors.fill: parent
        visible: root.browseOpen
        enabled: visible
        z: 50
        libraryModel: root.libraryModel
        sourceOptions: root.sourceOptions

        onFiltersChanged: {
            root.currentIndex = root.libraryModel.rowCount() > 0 ? 0 : -1
            root.refreshCurrentGame()
        }
        onOrganizeRequested: { root.closeBrowse(); root.organizeRequested() }
        onSavedFiltersRequested: { root.closeBrowse(); root.savedFiltersRequested() }
        onRandomRequested: { root.closeBrowse(); root.randomRequested() }
        onClosed: root.closeBrowse()
    }

    Component.onCompleted: {
        currentIndex = libraryModel.rowCount() > 0 ? 0 : -1
        syncGameViews()
        refreshCurrentGame()
        Qt.callLater(focusGrid)
    }
}
