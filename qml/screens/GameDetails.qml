import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import QtQuick.Window
import "../components"
import "../components/Counts.js" as Counts
import "../components/UserDates.js" as UserDates

Item {
    id: root
    objectName: "gameDetails"

    Accessible.name: (game.title || "Game") + " details"
    Accessible.role: Accessible.Pane

    required property var game
    required property var installations
    required property var selectedInstallation
    readonly property var nativePortSuggestions: {
        if (DemoMode || typeof NativePorts === "undefined" || !NativePorts) return []
        const revision = NativePorts.revision
        return NativePorts.portsFor(root.selectedInstallation)
    }
    readonly property var detailsEntry: gameInfoSection.entry || ({})
    readonly property int releaseYear: gameInfoSection.entry && gameInfoSection.entry.year > 0
                                       ? gameInfoSection.entry.year : (game.year || 0)
    property bool showOrganizationControls: !DemoMode
    property bool collectionEditorOpen: false
    property bool aliasesExpanded: false
    property bool romDetailsExpanded: false
    // A ROM's patch tags only make sense next to its file name.
    readonly property string unpatchedTitle: root.game.source === "RetroArch"
        ? (root.game.title || "").replace(/\s*\([^)]*\b(?:translated|translation|patch|patched|rev|revision|hack|fastrom)\b[^)]*\)/gi, "").trim()
        : (root.game.title || "")
    // Its region tag is shown as the ROM region below the title instead.
    readonly property string displayTitle: root.game.source === "RetroArch"
        ? root.unpatchedTitle.replace(/\s*\((?:NA|USA?|EU|Europe|JP|Japan|World)(?:,\s*(?:NA|USA?|EU|Europe|JP|Japan|World))*\)/gi, "").trim()
            || root.unpatchedTitle
        : root.unpatchedTitle
    readonly property string detailIdentity: game.metadataKey || game.appId || game.title || ""
    onDetailIdentityChanged: { aliasesExpanded = false; romDetailsExpanded = false; gameInfoSection.expanded = false }
    property bool couchMode: false
    // Asking for IGDB is a setup step for the desk. On the TV it is only noise.
    readonly property bool metadataStatusShown: !DemoMode && Metadata && Metadata.selectedStatus !== ""
                                                && !(root.couchMode && Metadata.selectedNeedsInsights)
    property var runningSessionsOverride: null
    readonly property var runningSessions: runningSessionsOverride !== null
                                           ? runningSessionsOverride
                                           : typeof SessionRecorderStatus !== "undefined" && SessionRecorderStatus
                                               ? SessionRecorderStatus.nowPlaying : []
    function isSessionForGame(session) {
        if (!session) return false
        const installation = root.selectedInstallation || ({})
        const source = String(installation.source || root.game.source || "").toLowerCase()
        const sessionSource = String(session.source || "").toLowerCase()
        if (source && sessionSource && source !== sessionSource) return false
        const sessionPath = String(session.path || "")
        if (!sessionPath) return false
        const selectedPaths = source === "ports" ? [installation.appId]
                              : [installation.installPath, installation.launchTarget]
        const paths = selectedPaths.some(path => String(path || "").length > 0)
                      ? selectedPaths : [root.game.installPath, root.game.launchTarget]
        return paths.some(path => String(path || "") === sessionPath)
    }
    function hasActiveSessionForGame() {
        for (const session of root.runningSessions || [])
            if (session.stoppable !== false && root.isSessionForGame(session)) return true
        return false
    }
    property bool detectedStopTarget: false
    readonly property string stopTargetIdentity: {
        const installation = root.selectedInstallation || ({})
        return JSON.stringify([
            root.game.source, root.game.appId, root.game.title, root.game.installPath,
            root.game.launchTarget, root.game.runner, root.game.flatpak,
            installation.source, installation.appId, installation.installPath,
            installation.launchTarget, installation.runner, installation.flatpak
        ])
    }
    onStopTargetIdentityChanged: {
        detectedStopTarget = false
        Qt.callLater(root.refreshStopTarget)
    }
    readonly property bool stopGameAvailable: root.hasActiveSessionForGame() || root.detectedStopTarget
    function stopGameRow() {
        const installation = root.selectedInstallation || ({})
        const hasSelectedPath = !!(installation.installPath || installation.launchTarget)
        return {
            title: root.game.title || "",
            source: installation.source || root.game.source || "",
            appId: installation.appId || root.game.appId || "",
            installPath: hasSelectedPath ? installation.installPath || "" : root.game.installPath || "",
            runner: installation.runner || root.game.runner || "",
            flatpak: installation.flatpak === undefined ? root.game.flatpak === true
                                                       : installation.flatpak === true,
            launchTarget: hasSelectedPath ? installation.launchTarget || "" : root.game.launchTarget || ""
        }
    }
    function refreshStopTarget() {
        if (stopGamePanel.opened) return
        const focusedStop = stopButton.activeFocus
        detectedStopTarget = root.visible && typeof GameStop !== "undefined" && GameStop
                             ? GameStop.preview(root.stopGameRow()).length > 0 : false
        if (focusedStop && !root.stopGameAvailable)
            detailManageButton.forceActiveFocus()
    }
    Timer {
        interval: 3000
        repeat: true
        running: root.visible && !stopGamePanel.opened
                 && !(typeof DemoMode !== "undefined" && DemoMode)
        triggeredOnStart: true
        onTriggered: root.refreshStopTarget()
    }
    Connections {
        target: typeof GameStop !== "undefined" ? GameStop : null
        function onFinished() {
            if (!stopGamePanel.opened) Qt.callLater(root.refreshStopTarget)
        }
    }
    Connections {
        target: stopGamePanel
        function onClosed() { Qt.callLater(root.refreshStopTarget) }
    }
    readonly property real uiScale: couchMode
                                    ? Math.max(1, Math.min(2.4,
                                                          Math.min(width / 1920,
                                                                   height / 1080) * 1.18))
                                    : 1
    // Text in the Organize and Achievements sections. Game Mode holds the desktop text size
    // setting at 1 and scales to the television here, like the rest of the page.
    readonly property real sectionTitleSize: (couchMode ? 18 : UiMetrics.body) * uiScale
    readonly property real sectionLabelSize: (couchMode ? 15 : UiMetrics.label) * uiScale
    readonly property real sectionNoteSize: (couchMode ? 15 : UiMetrics.supporting) * uiScale
    readonly property real sectionLabelWidth: couchMode ? 120 * uiScale : UiMetrics.scaled(90)

    // Closing the editor hides the focused field, so hand focus back to the button that
    // opened it and drop the draft instead of showing it again next time.
    function closeCollectionEditor() {
        collectionEditorOpen = false
        collectionField.clear()
        newCollectionButton.forceActiveFocus()
    }
    property bool navigationEnabled: true
    property bool launchBusy: false
    property string launchBusyText: "OPENING..."
    property string launchMessage: ""
    property bool launchFailed: false
    // Games outside Steam reach IGDB's critic score and play times through the match the
    // library already made.
    readonly property string igdbInsightsKey: selectedInstallation.source !== "Steam"
                                              && detailsEntry.igdbId > 0
                                              && !detailsEntry.identityAmbiguous && !detailsEntry.rejected
                                              ? "igdb:" + detailsEntry.igdbId : ""
    readonly property string insightsKey: selectedInstallation.source === "Steam"
                                          ? (selectedInstallation.appId || "") : igdbInsightsKey
    function loadIgdbInsights() {
        if (typeof Insights !== "undefined" && Insights && root.selectedInstallation.source !== "Steam")
            Insights.loadSteam(root.igdbInsightsKey)
    }
    // Main.qml clears the insights when the selection changes, so load after it. The page is
    // created after the selection is made, and reopening a game keeps the same key.
    onIgdbInsightsKeyChanged: Qt.callLater(loadIgdbInsights)
    onSelectedInstallationChanged: Qt.callLater(loadIgdbInsights)
    Component.onCompleted: Qt.callLater(loadIgdbInsights)
    readonly property bool achievementSourceIsRetroArch: selectedInstallation.source === "RetroArch"
    readonly property bool achievementSourceIsXbox: selectedInstallation.source === "Xodus Nexus"
    readonly property bool achievementSourceIsEpic: selectedInstallation.source === "Epic Games"
    readonly property var achievementAccount: achievementSourceIsRetroArch ? RetroAchievements
                                              : achievementSourceIsXbox
                                                ? (typeof XboxAchievements !== "undefined" ? XboxAchievements : null)
                                              : achievementSourceIsEpic
                                                ? (typeof EpicAchievements !== "undefined" ? EpicAchievements : null)
                                                : SteamAccount
    // The library card's count stands in until the cache loads. For Epic, not after signing out,
    // which deletes that cache, nor on a linked game whose card shows another source's count.
    readonly property bool achievementCardCountUsable: !achievementSourceIsEpic
                                                       || (game.source === "Epic Games" && achievementAccount !== null
                                                           && achievementAccount.hasApiKey)
    readonly property int cardProgress: achievementCardCountUsable ? (game.progress || 0) : 0
    readonly property int displayedAchievementTotal: Achievements.total > 0
                                                       ? Achievements.total
                                                       : achievementCardCountUsable ? (game.achievementsTotal || 0) : 0
    readonly property int displayedAchievementsUnlocked: Achievements.total > 0
                                                            ? Achievements.unlocked
                                                            : achievementCardCountUsable ? (game.achievementsUnlocked || 0) : 0
    property bool randomSelection: false
    signal randomRequested()
    signal backRequested()
    signal favoriteRequested()
    signal pinRequested()
    signal playRequested()
    signal relocationRequested(string key)
    Connections { target: typeof Metadata !== "undefined" ? Metadata : null; function onEntryChanged() { root.reviewRevision++ } }
    property int reviewRevision: 0
    Connections { target: typeof LibraryRepair !== "undefined" ? LibraryRepair : null; function onChanged() { root.reviewRevision++ } }
    Connections {
        target: typeof Library !== "undefined" ? Library : null
        function onDataChanged() { root.reviewRevision++ }
        function onModelReset() { root.reviewRevision++ }
    }
    readonly property var reviewReasons: { const update=reviewRevision; return typeof LibraryRepair !== "undefined" && LibraryRepair ? LibraryRepair.reasonsFor(root.game.metadataKey || "") : [] }
    readonly property var reviewReasonDetails: { const update=reviewRevision; return typeof LibraryRepair !== "undefined" && LibraryRepair ? LibraryRepair.reasonDetailsFor(root.game.metadataKey || "") : [] }
    // Identifying a game needs IGDB, which is connected at the desk, not from the TV.
    readonly property var shownReviewReasons: root.couchMode && !(Insights && Insights.configured)
        ? root.reviewReasonDetails.filter(reason => reason.key !== "identification")
        : root.reviewReasonDetails
    property int setupRevision: 0
    readonly property var launchPlan: { const revision = setupRevision; return typeof Launcher !== "undefined" && Launcher ? Launcher.inspect(selectedInstallation) : ({}) }
    Connections { target: typeof Launcher !== "undefined" ? Launcher : null; function onSetupChanged() { root.setupRevision++ } }
    readonly property bool saveSourceSupported: launchPlan.supported === true
    readonly property string saveGamePath: saveSourceSupported ? (launchPlan.gamePath || selectedInstallation.installPath || selectedInstallation.launchTarget || "") : ""
    // Highlight clips and screenshots indexed for any of this game's installations.
    readonly property var highlightClips: {
        if (typeof HighlightClips === "undefined" || !HighlightClips) return []
        const revision = HighlightClips.revision
        return HighlightClips.mediaFor([root.selectedInstallation].concat(root.installations || []))
    }
    // The media item ("clip:<id>" or "screenshot:<id>") whose trash button was pressed once.
    property string trashArmedClip: ""
    property int historyPage: 0
    readonly property string historyIdentity: JSON.stringify(sessionHistoryPaths.slice().sort())
    onHistoryIdentityChanged: historyPage = 0
    readonly property var sessionHistoryPaths: {
        const paths = []
        const candidates = [root.selectedInstallation].concat(root.installations || [])
        for (const installation of candidates) {
            const path = installation ? (installation.source === "Ports" ? installation.appId
                                                                  : installation.installPath || "") : ""
            if (path && paths.indexOf(path) < 0) paths.push(path)
        }
        return paths
    }
    readonly property var recordedSessions: {
        if (typeof SessionRecorderStatus === "undefined" || !SessionRecorderStatus
                || !SessionRecorderStatus.storageAvailable || sessionHistoryPaths.length === 0)
            return []
        const revision = SessionRecorderStatus.revision
        const history = SessionRecorderStatus.historyRevision
        return SessionRecorderStatus.historyForPaths(sessionHistoryPaths, 9, historyPage * 8)
    }
    function sessionDurationText(value) {
        const seconds = Math.max(0, Number(value) || 0)
        if (seconds < 60) return "Less than 1m"
        const hours = Math.floor(seconds / 3600)
        const minutes = Math.floor((seconds % 3600) / 60)
        if (hours > 0) return hours + "h" + (minutes > 0 ? " " + minutes + "m" : "")
        return minutes + "m"
    }
    function storageSizeText(value) {
        const bytes = Math.max(0, Number(value) || 0)
        if (bytes < 1024) return bytes + " B"
        if (bytes < 1024 * 1024) return (bytes / 1024).toFixed(bytes < 10 * 1024 ? 1 : 0) + " KiB"
        return (bytes / (1024 * 1024)).toFixed(bytes < 10 * 1024 * 1024 ? 1 : 0) + " MiB"
    }
    function openIdentification() { identifyPanel.open() }
    function showLaunchSetup() {
        launchSetup.expanded = true
        Qt.callLater(function() { root.Window.window.restoreFocus(launchSetup.firstControl); root.revealFocusedItem(launchSetup.firstControl) })
    }
    function showSaveBackups() {
        const context = launchPlan.saveContext || ({})
        SaveBackups.selectLaunch(context.source || selectedInstallation.source, saveGamePath,
                                 context.core || "", context.flatpak || false, context.id || selectedInstallation.appId || "",
                                 context.runner || "", context.target || "")
        saveBackupsMenu.pendingVersion = ""
        saveBackupsMenu.pendingDelete = false
        saveBackupsMenu.open()
    }
    function showStopGame() {
        stopGamePanel.begin(root.stopGameRow())
    }
    signal manageRequested()
    signal hiddenRequested()
    signal connectRequested()
    // The achievements box asks for its own source's sign-in, such as Epic's.
    signal achievementConnectRequested()
    signal coverRequested()
    signal coverResetRequested()
    signal installationSelected(var installation)
    signal preferredInstallationRequested()
    signal manualEditRequested()
    signal linkRequested()
    signal unlinkRequested()
    signal completionStatusRequested(string status)
    signal tagsRequested(string tags)
    signal noteRequested(string note)
    signal openInstallFolderRequested(string path)
    signal collectionToggled(string name, bool included)
    signal collectionCreateRequested(string name)
    signal textEntryRequested(var target, string title, bool password, string placeholder)

    readonly property Item primaryFocusItem: playButton
    function focusPrimary() {
        playButton.forceActiveFocus(Qt.TabFocusReason)
        const flickable = detailsScroll.navigationFlickable
        if (flickable) flickable.contentY = flickable.originY
    }

    function comparableTitle(value) {
        return (value || "").toLowerCase().replace(/\([^)]*\)|\[[^\]]*\]/g, "").replace(/[\s_:.!?'-]+/g, "")
    }

    function revealFocusedItem(item) {
        const flickable = detailsScroll.navigationFlickable
        if (!item || !flickable) {
            return
        }
        let ancestor = item
        while (ancestor) {
            if (ancestor === backButton) {
                flickable.contentY = flickable.originY
                return
            }
            if (ancestor === coverSidebar) {
                return
            }
            ancestor = ancestor.parent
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

    Keys.onPressed: function(event) {
        if (root.navigationEnabled && event.key === Qt.Key_F) {
            root.favoriteRequested()
            event.accepted = true
        }
    }

    Connections {
        target: root.Window.window
        enabled: root.navigationEnabled && target !== null
        function onActiveFocusItemChanged() {
            Qt.callLater(function() {
                const window = root.Window.window
                if (window) {
                    root.revealFocusedItem(window.activeFocusItem)
                }
            })
        }
    }

    Rectangle {
        anchors.fill: parent
        color: Qt.alpha(Theme.darkerBackground, root.couchMode ? 0.88 : 0.76)
    }

    Image {
        id: detailsHeroImage
        objectName: "detailsHero"
        anchors.top: parent.top
        anchors.right: parent.right
        height: root.couchMode ? Math.min(parent.height * 0.60, 600 * root.uiScale)
                               : Math.min(parent.height * 0.50, 500)
        width: Math.min(parent.width, height * 16 / 9)
        // Never enlarge a portrait cover into a backdrop or reuse legacy first-artwork picks.
        source: root.game.heroPath || (root.detailsEntry.heroKind === "screenshot"
                                       && !root.detailsEntry.identityAmbiguous && !root.detailsEntry.rejected
                                       ? root.detailsEntry.heroUrl || "" : "")
        asynchronous: true
        cache: true
        visible: false
        fillMode: Image.PreserveAspectFit
        horizontalAlignment: Image.AlignRight
        verticalAlignment: Image.AlignTop
        sourceSize.width: Math.ceil(width * Math.max(1, Screen.devicePixelRatio) / 64) * 64
        sourceSize.height: Math.ceil(height * Math.max(1, Screen.devicePixelRatio) / 64) * 64
    }

    Canvas {
        id: heroCanvas
        objectName: "detailsHeroBackdrop"
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        height: detailsHeroImage.height
        property string canvasSource: detailsHeroImage.source.toString()
        function rgba(color, opacity) {
            return "rgba(" + Math.round(color.r * 255) + ","
                    + Math.round(color.g * 255) + "," + Math.round(color.b * 255)
                    + "," + opacity + ")"
        }
        onCanvasSourceChanged: {
            if (canvasSource.length > 0) loadImage(canvasSource)
            requestPaint()
        }
        onWidthChanged: requestPaint()
        onHeightChanged: requestPaint()
        onImageLoaded: requestPaint()
        onPaint: {
            const context = getContext("2d")
            context.clearRect(0, 0, width, height)
            context.globalCompositeOperation = "source-over"
            context.globalAlpha = 0.42
            const accent = context.createLinearGradient(0, 0, width, 0)
            accent.addColorStop(0, rgba(root.game.accentStart || Theme.accent, 1))
            accent.addColorStop(1, rgba(root.game.accentEnd || Theme.blue, 1))
            context.fillStyle = accent
            context.fillRect(0, 0, width, height)
            context.globalAlpha = 1
            if (canvasSource.length > 0 && isImageLoaded(canvasSource)
                    && detailsHeroImage.status === Image.Ready) {
                const imageX = detailsHeroImage.x + detailsHeroImage.width
                                 - detailsHeroImage.paintedWidth
                context.globalAlpha = 0.40
                context.drawImage(canvasSource, imageX, detailsHeroImage.y,
                                  detailsHeroImage.paintedWidth,
                                  detailsHeroImage.paintedHeight)
                context.globalAlpha = 1
                const horizontal = context.createLinearGradient(0, 0, width, 0)
                const fadeStart = Math.max(0, Math.min(0.8,
                    1 - detailsHeroImage.paintedWidth / root.width))
                horizontal.addColorStop(0, rgba(Theme.darkerBackground, 1))
                horizontal.addColorStop(fadeStart, rgba(Theme.darkerBackground, 1))
                horizontal.addColorStop(1, rgba(Theme.darkerBackground, 0))
                context.fillStyle = horizontal
                context.fillRect(0, 0, width, detailsHeroImage.height)
            }
            const vertical = context.createLinearGradient(0, 0, 0, height)
            vertical.addColorStop(0, rgba(Theme.darkerBackground, 0))
            vertical.addColorStop(1, rgba(Theme.darkerBackground,
                                          root.couchMode ? 0.88 : 0.76))
            context.fillStyle = vertical
            context.fillRect(0, 0, width, height)
            const mask = context.createLinearGradient(0, 0, 0, height)
            mask.addColorStop(0, "rgba(255,255,255,1)")
            mask.addColorStop(1, "rgba(255,255,255,0)")
            context.globalCompositeOperation = "destination-in"
            context.fillStyle = mask
            context.fillRect(0, 0, width, height)
            context.globalCompositeOperation = "source-over"
        }
    }

    Connections {
        target: detailsHeroImage
        function onStatusChanged() { heroCanvas.requestPaint() }
    }
    Connections {
        target: Theme
        function onThemeChanged() { heroCanvas.requestPaint() }
    }
    Connections {
        target: root
        function onGameChanged() { heroCanvas.requestPaint() }
    }

    GlassButton {
        id: backButton
        objectName: "detailsBackButton"
        property Item controllerDownTarget: playButton
        property Item controllerRightTarget: detailSettingsButton
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.margins: root.couchMode ? 42 * root.uiScale : 24
        text: "BACK"
        iconText: "←"
        compact: true
        onClicked: root.backRequested()
    }

    GlassButton {
        id: detailSettingsButton
        property Item controllerLeftTarget: backButton
        property Item controllerDownTarget: detailManageButton
        anchors.right: parent.right; anchors.top: parent.top
        anchors.margins: root.couchMode ? 42 * root.uiScale : 24
        text: "SETTINGS"; compact: true
        onClicked: root.Window.window.diagnosticsOpen = true
    }

    Item {
        id: detailsArea
        anchors.fill: parent
        anchors.topMargin: root.couchMode
                           ? Math.max(100, Math.min(112 * root.uiScale, root.height * 0.14)) : 80
        anchors.leftMargin: root.couchMode ? 64 * root.uiScale
                                           : Math.max(28, parent.width * 0.055)
        anchors.rightMargin: root.couchMode ? 64 * root.uiScale
                                            : Math.max(28, parent.width * 0.055)
        anchors.bottomMargin: root.couchMode ? 64 * root.uiScale : 22
        readonly property real columnSpacing: Math.max(28, width * 0.045)
        readonly property bool narrowLayout: width < 700 * root.uiScale

        ColumnLayout {
            id: coverSidebar
            visible: !detailsArea.narrowLayout
            anchors.top: parent.top
            anchors.left: parent.left
            // Fixed 2:3 frame so every game shows the same cover size; keep it
            // compact so the description column stays the focus.
            width: Math.max(0, Math.min(root.couchMode ? 300 * root.uiScale : 240,
                                        root.width * (root.couchMode ? 0.2 : 0.22),
                                        (detailsArea.height - reservedControlHeight) / 1.5,
                                        detailsArea.width * 0.4))
            spacing: 8
            readonly property real reservedControlHeight: (coverEditButton.visible ? 42 * root.uiScale : 0)

            Rectangle {
                Layout.fillWidth: true
                Layout.preferredHeight: width * 1.5
                radius: Math.max(6, Theme.cornerRadius)
                clip: true
                border.color: Qt.alpha(Theme.foreground, 0.22)
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0.0; color: root.game.accentStart || Theme.accent }
                    GradientStop { position: 1.0; color: root.game.accentEnd || Theme.blue }
                }

                // Shaped the way the library cards are, so a wide box scan is shown whole
                // rather than cropped through its title.
                CoverArtwork {
                    id: coverArtwork
                    anchors.fill: parent
                    source: root.game.coverPath || ""
                }

                Rectangle {
                    visible: coverArtwork.status !== Image.Ready
                    width: parent.width * 0.95
                    height: width
                    radius: width / 2
                    x: parent.width * 0.44
                    y: -height * 0.18
                    color: Qt.alpha(Theme.brightForeground, 0.10)
                }

                Text {
                    visible: coverArtwork.status !== Image.Ready
                    anchors.centerIn: parent
                    text: root.game.coverMark || "◇"
                    color: Qt.alpha(Theme.brightForeground, 0.9)
                    font.family: Theme.fontFamily
                    font.pixelSize: Math.max(74, parent.width * 0.34)
                }

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: parent.height * 0.34
                    gradient: Gradient {
                        GradientStop { position: 0.0; color: "transparent" }
                        GradientStop { position: 1.0; color: Qt.alpha(Theme.darkerBackground, 0.84) }
                    }
                }
            }

            MenuAction {
                id: coverEditButton
                objectName: "coverEditButton"
                text: !(root.detailsEntry.igdbId > 0) ? "IDENTIFY GAME"
                      : !(root.game.coverPath || root.detailsEntry.portrait) ? "FIND COVER" : "GAME & ARTWORK"
                visible: !DemoMode
                onClicked: identifyPanel.open()
            }
            GlassButton {
                objectName: "pickAnotherButton"
                visible: root.randomSelection
                Layout.fillWidth: true
                displayScale: root.uiScale
                text: "PICK ANOTHER"
                onClicked: root.randomRequested()
            }

        }

        ScrollView {
            id: detailsScroll
            objectName: "detailsScroll"
            readonly property var navigationFlickable: contentItem
            readonly property real navigationContentY: contentItem ? contentItem.contentY : 0
            anchors.top: parent.top
            anchors.bottom: parent.bottom
            anchors.left: detailsArea.narrowLayout ? parent.left : coverSidebar.right
            anchors.leftMargin: detailsArea.narrowLayout ? 0 : detailsArea.columnSpacing
            anchors.right: parent.right
            rightPadding: 18
            contentWidth: Math.max(0, width - leftPadding - rightPadding)
            clip: true

            ColumnLayout {
                id: detailsContent
                objectName: "detailsContent"
                width: detailsScroll.contentWidth
                spacing: root.couchMode ? (root.height < 900 ? 12 : 20) * root.uiScale : 16

                Text {
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: detailsContent.width
                    id: gameTitle
                    objectName: "gameDetailsTitle"
                    // A title is essential in Details; let it wrap at narrow widths.
                    HoverHandler { id: titleHover }
                    ToolTip.visible: titleHover.hovered && gameTitle.truncated
                    ToolTip.text: root.game.title || ""
                    text: root.displayTitle || "Unknown game"
                    textFormat: Text.PlainText
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: root.couchMode
                                    ? Math.max(26, Math.min(40, width * 0.055)) * root.uiScale
                                    : Math.max(26, Math.min(44, width * 0.065))
                    font.weight: Font.Bold
                    wrapMode: Text.WrapAtWordBoundaryOrAnywhere
                }

                ColumnLayout {
                    id: identitySummary
                    objectName: "gameIdentitySummary"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: detailsContent.width
                    spacing: 4 * root.uiScale
                    Text {
                        id: gamePlatformRelease
                        objectName: "gamePlatformRelease"
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: {
                            const info = root.detailsEntry
                            const values = []
                            const platform = info.platformText
                                    || (root.game.system ? Preferences.consoleName(root.game.system) : "")
                            if (platform) values.push(platform)
                            if (info.releaseText) values.push((info.releaseLabel || "First catalog release") + ": " + info.releaseText)
                            else if (root.releaseYear > 0) values.push(String(root.releaseYear))
                            return values.join("  ·  ")
                        }
                        visible: text !== ""
                        textFormat: Text.PlainText
                        color: Theme.accent
                        font.family: Theme.fontFamily
                        font.pixelSize: (root.couchMode ? 18 : UiMetrics.body) * root.uiScale
                        wrapMode: Text.Wrap
                    }
                    Text {
                        id: gameRating
                        objectName: "gameRating"
                        visible: root.detailsEntry.rating >= 0
                        Layout.fillWidth: true
                        Layout.minimumWidth: 0
                        text: visible ? root.detailsEntry.rating + "/100 · IGDB" : ""
                        textFormat: Text.PlainText
                        color: Theme.accent
                        font.family: Theme.fontFamily
                        font.pixelSize: (root.couchMode ? 18 : UiMetrics.body) * root.uiScale
                        wrapMode: Text.Wrap
                        Accessible.role: Accessible.StaticText
                        Accessible.name: text + (root.detailsEntry.ratingCount > 0
                                                ? ", " + Counts.text(root.detailsEntry.ratingCount, "IGDB rating") : "")
                        HoverHandler { id: ratingHover; enabled: gameRating.visible }
                        ToolTip {
                            objectName: "gameRatingTooltip"
                            visible: gameRating.visible && ratingHover.hovered && root.detailsEntry.ratingCount > 0
                            text: Counts.text(root.detailsEntry.ratingCount, "IGDB rating")
                            delay: 500
                            x: 0
                            y: gameRating.height + 4
                            width: Math.min(implicitWidth, detailsScroll.availableWidth)
                            margins: 8
                        }
                    }
                }
                Text {
                    objectName: "gameActivitySummary"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: detailsContent.width
                    text: {
                        const values = []
                        const seconds = root.game.playtimeSeconds || (root.game.hours || 0) * 3600
                        values.push(seconds > 0 ? (root.game.playtimeText || root.game.hours + "h") + " played"
                                               : root.game.lastPlayed > 0 ? "Less than a minute recorded" : "Not played in Omakade")
                        if (root.game.lastPlayed > 0) values.push("Last played " + UserDates.format(new Date(root.game.lastPlayed * 1000), "day"))
                        if (root.game.completionStatus) values.push(root.game.completionStatus.charAt(0).toUpperCase() + root.game.completionStatus.slice(1))
                        if (root.displayedAchievementTotal > 0) {
                            values.push(root.displayedAchievementsUnlocked + "/"
                                        + Counts.text(root.displayedAchievementTotal, "achievement"))
                        }
                        return values.join("  ·  ")
                    }
                    color: Theme.foreground
                    font.family: Theme.fontFamily
                    font.pixelSize: (root.couchMode ? 18 : UiMetrics.body) * root.uiScale
                    wrapMode: Text.WrapAnywhere
                }
                Text {
                    objectName: "playtimeProvenanceText"
                    Layout.fillWidth: true
                    // Where the hours came from is bookkeeping for the desk, not the TV.
                    visible: text !== "" && !root.couchMode
                    text: root.selectedInstallation.playtimeProvenance || ""
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: (root.couchMode ? 18 : UiMetrics.supporting) * root.uiScale
                    wrapMode: Text.Wrap
                }
                GlassButton {
                    id: playHistoryButton
                    objectName: "playHistoryButton"
                    Layout.alignment: Qt.AlignLeft
                    visible: root.recordedSessions.length > 0
                    compact: true
                    text: "PLAY HISTORY"
                    onClicked: playHistoryMenu.open()
                }
                Text {
                    objectName: "launchInstallationSummary"
                    Layout.fillWidth: true
                    text: "Launch with " + (root.selectedInstallation.source || "local installation")
                          + (root.selectedInstallation.runner ? " · " + root.selectedInstallation.runner : "")
                          + (root.game.installSizeText ? " · " + root.game.installSizeText : "")
                          + (root.installations.length > 1 && root.selectedInstallation.installPath
                             ? "\nSelected file: " + root.selectedInstallation.installPath : "")
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: (root.couchMode ? 18 : UiMetrics.body) * root.uiScale
                    wrapMode: Text.WrapAnywhere
                }

                Text {
                    objectName: "preferredUnavailableText"
                    Layout.fillWidth: true
                    visible: root.selectedInstallation.preferredUnavailable === true || (root.selectedInstallation.launchAvailable === false && root.selectedInstallation.installed !== false)
                    text: "This installation is unavailable. Choose another in Manage or reconnect its drive."
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: (root.couchMode ? 16 : UiMetrics.supporting) * root.uiScale
                    wrapMode: Text.Wrap
                }

                Text {
                    objectName: "launchStatusText"
                    Layout.fillWidth: true
                    visible: root.launchMessage !== ""
                    text: (root.launchFailed ? "Launch failed: " : "") + root.launchMessage
                    color: Theme.brightForeground
                    font.family: Theme.fontFamily
                    font.pixelSize: (root.couchMode ? 16 : UiMetrics.supporting) * root.uiScale
                    wrapMode: Text.Wrap
                    Accessible.role: Accessible.StaticText
                    Accessible.name: text
                }

                GridLayout {
                    id: gameActions
                    objectName: "gameActions"
                    Layout.fillWidth: true
                    Layout.minimumWidth: 0
                    Layout.maximumWidth: Math.min(detailsContent.width,
                                                  columns * 220 * root.uiScale + (columns - 1) * columnSpacing)
                    uniformCellWidths: true
                    Layout.alignment: Qt.AlignLeft
                    // One column below the width where two buttons and their text fit, for the
                    // same reason as the status grid: a GridLayout overflows rather than
                    // shrinking a child under its own label.
                    readonly property int actionCount: root.stopGameAvailable ? 5 : 4
                    // Stop Game holds every cell to its scaled minimum, so with it showing,
                    // only take as many columns as that minimum fits; a fixed breakpoint
                    // pushed MANAGE past the edge at couch scale.
                    readonly property real stopCellWidth: 220 * root.uiScale
                    function fits(count) {
                        return count * stopCellWidth + (count - 1) * columnSpacing
                               <= detailsContent.width
                    }
                    columns: !root.stopGameAvailable
                             ? (detailsContent.width < 300 ? 1 : detailsContent.width < 620 ? 2 : 4)
                             : fits(5) ? 5 : fits(3) ? 3 : fits(2) ? 2 : 1
                    columnSpacing: 10
                    rowSpacing: 8

                    GlassButton {
                        id: playButton
                        Layout.fillWidth: true
                        objectName: "playButton"
                        property Item controllerUpTarget: backButton
                        property Item controllerRightTarget: favoriteButton
                        property Item controllerDownTarget:
                            gameActions.columns === 1 ? favoriteButton
                            : gameActions.columns === 2 ? addToQueueButton
                            : gameActions.columns === 4 && root.stopGameAvailable
                                ? detailManageButton : null
                        text: root.launchBusy ? root.launchBusyText : root.selectedInstallation.installed === false && root.selectedInstallation.source === "Steam"
                              ? "INSTALL IN STEAM" : root.selectedInstallation.installed === false && root.selectedInstallation.source === "Heroic"
                              ? "OPEN IN HEROIC" : "PLAY"
                        iconText: root.selectedInstallation.installed === false && root.selectedInstallation.source === "Steam" ? "↓" : "▶"
                        primary: true
                        // Keep focus on this button while suppressing repeated launches.
                        Accessible.description: root.launchBusy ? "Launch request in progress" : ""
                        onClicked: if (!root.launchBusy) root.playRequested()
                        Component.onCompleted: forceActiveFocus()
                    }

                    GlassButton {
                        id: favoriteButton
                        Layout.fillWidth: true
                        objectName: "favoriteButton"
                        property Item controllerLeftTarget: playButton
                        property Item controllerRightTarget: addToQueueButton
                        property Item controllerDownTarget:
                            gameActions.columns === 1 ? addToQueueButton
                            : gameActions.columns === 2
                                ? (root.stopGameAvailable ? stopButton : detailManageButton) : null
                        property Item controllerUpTarget:
                            gameActions.columns === 1 ? playButton : null
                        // A toggle: favorites get the selected fill and read as checked.
                        selectable: true
                        selected: !!root.game.favorite
                        text: root.game.favorite ? "FAVORITED" : "ADD FAVORITE"
                        Accessible.description: root.game.favorite ? "Press to remove from favorites" : ""
                        iconDelegate: HeartIcon {
                            objectName: "favoriteHeart"
                            filled: favoriteButton.selected
                            color: filled ? Theme.accent : favoriteButton.iconColor
                            size: favoriteButton.iconSize + 2 * favoriteButton.displayScale
                        }
                        onClicked: root.favoriteRequested()
                    }

                    GlassButton {
                        id: addToQueueButton
                        Layout.fillWidth: true
                        objectName: "addToQueueButton"
                        property Item controllerLeftTarget: favoriteButton
                        property Item controllerRightTarget:
                            root.stopGameAvailable ? stopButton : detailManageButton
                        property Item controllerUpTarget:
                            gameActions.columns === 1 ? favoriteButton
                            : gameActions.columns === 2 ? playButton : null
                        property Item controllerDownTarget:
                            gameActions.columns === 1
                                ? (root.stopGameAvailable ? stopButton : detailManageButton)
                                : gameActions.columns === 2 && root.stopGameAvailable
                                    ? detailManageButton : null
                        property string addedIdentity: ""
                        property string currentIdentity: root.game.metadataKey || ""
                        onCurrentIdentityChanged: { addedIdentity = ""; saveFailed = false }
                        property bool saveFailed: false
                        text: saveFailed ? "RETRY ADD TO UP NEXT"
                              : addedIdentity !== "" && addedIdentity === root.game.metadataKey ? "ADDED TO UP NEXT" : "ADD TO UP NEXT"
                        onClicked: {
                            saveFailed = !Home.enqueue(root.game.source, root.game.runner || "", root.game.appId)
                            if (!saveFailed) addedIdentity = root.game.metadataKey || ""
                        }
                    }

                    GlassButton {
                        id: stopButton
                        Layout.fillWidth: true
                        Layout.minimumWidth: 220 * root.uiScale
                        Layout.preferredWidth: 220 * root.uiScale
                        objectName: "stopGameButton"
                        property Item controllerLeftTarget: addToQueueButton
                        property Item controllerRightTarget: detailManageButton
                        property Item controllerUpTarget:
                            gameActions.columns === 1 ? addToQueueButton
                            : gameActions.columns === 2 ? favoriteButton : null
                        property Item controllerDownTarget:
                            gameActions.columns === 1 || gameActions.columns === 2 || gameActions.columns === 4
                                ? detailManageButton : null
                        visible: root.stopGameAvailable
                        text: "STOP GAME"
                        iconText: "■"
                        // What this would close is worked out when it is pressed, not from a
                        // binding: the answer needs a process snapshot, and a binding would
                        // take one every time the layout re-evaluates.
                        onClicked: root.showStopGame()
                    }

                    GlassButton {
                        id: detailManageButton
                        Layout.fillWidth: true
                        objectName: "detailManageButton"
                        text: "MANAGE"
                        property Item controllerLeftTarget:
                            root.stopGameAvailable ? stopButton : addToQueueButton
                        property Item controllerUpTarget:
                            gameActions.columns === 1
                                ? (root.stopGameAvailable ? stopButton : addToQueueButton)
                                : gameActions.columns === 2
                                    ? (root.stopGameAvailable ? addToQueueButton : favoriteButton)
                                    : gameActions.columns === 4 && root.stopGameAvailable
                                        ? playButton : null
                        onClicked: detailManage.open()
                    }
                }

                ColumnLayout {
                    id: gameInfoSection
                    objectName: "gameInfoSection"
                    Layout.fillWidth: true
                    Layout.topMargin: 12
                    spacing: 10
                    property var entry: Metadata !== null ? Metadata.current : null
                    property bool expanded: false

                    readonly property var facts: {
                        const info = gameInfoSection.entry
                        if (!info) {
                            return []
                        }
                        const values = []
                        if (info.genres && info.genres.length > 0) {
                            values.push(info.genres.join(" · "))
                        }
                        return values
                    }
                    readonly property string credits: {
                        const info = gameInfoSection.entry
                        if (!info) {
                            return ""
                        }
                        const parts = []
                        if (info.developers && info.developers.length > 0) {
                            parts.push("Developed by " + info.developers.join(", "))
                        }
                        if (info.publishers && info.publishers.length > 0) {
                            parts.push("Published by " + info.publishers.join(", "))
                        }
                        return parts.join(". ")
                    }
                    readonly property string background:
                        (gameInfoSection.entry ? gameInfoSection.entry.summary : "") || root.game.description || ""
                    // A launcher's own description is not IGDB's, so it gets no credit line.
                    readonly property bool fromIgdb: gameInfoSection.facts.length > 0
                                                     || gameInfoSection.credits !== ""
                                                     || !!(gameInfoSection.entry && gameInfoSection.entry.summary)
                    visible: !game.isPortal
                             && (gameInfoSection.facts.length > 0 || gameInfoSection.credits !== ""
                                 || gameInfoSection.background !== ""
                                 || root.nativePortSuggestions.length > 0
                                 || root.metadataStatusShown
                                 || root.displayTitle !== (root.game.title || ""))

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: "ABOUT THE GAME"
                            color: Theme.brightForeground
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.body * root.uiScale
                            font.weight: Font.Bold
                            font.letterSpacing: 0.6
                        }
                        Item { Layout.fillWidth: true }
                    }
                    RowLayout {
                        Layout.fillWidth: true
                        visible: root.metadataStatusShown
                        Text {
                            Layout.fillWidth: true
                            text: Metadata ? Metadata.selectedStatus : ""
                            wrapMode: Text.Wrap
                            color: Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.body * root.uiScale
                        }
                        GlassButton {
                            objectName: "detailsRetryButton"
                            visible: !(Metadata && Metadata.selectedNeedsInsights)
                            text: "RETRY"
                            compact: true
                            enabled: Metadata && !Metadata.busy && (Metadata.selectedWritePending || (Insights && Insights.configured))
                            onClicked: Metadata.refreshSelected()
                        }
                    }
                    GridLayout {
                        Layout.fillWidth: true
                        Layout.maximumWidth: 760 * root.uiScale
                        columns: 1
                        rowSpacing: 6
                        Text {
                            Layout.fillWidth: true
                            visible: gameInfoSection.background !== ""
                            Layout.row: gameInfoSection.expanded ? 1 : 0
                            id: gameDescription
                            objectName: "gameDescription"
                            text: gameInfoSection.background
                            Layout.maximumWidth: 760 * root.uiScale
                            textFormat: Text.PlainText
                            maximumLineCount: gameInfoSection.expanded ? 1000 : 3
                            elide: Text.ElideRight
                            color: Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: (root.couchMode ? 17 : UiMetrics.body) * root.uiScale
                            lineHeight: 1.3
                            wrapMode: Text.Wrap
                        }
                        GlassButton {
                            Layout.row: gameInfoSection.expanded ? 0 : 1
                            id: descriptionToggle
                            objectName: "descriptionToggle"
                            visible: gameDescription.truncated || gameInfoSection.expanded
                            compact: true
                            text: gameInfoSection.expanded ? "READ LESS" : "READ MORE"
                            property Item controllerUpTarget: playButton
                            property Item controllerDownTarget: aliasesToggle.visible ? aliasesToggle : statusButtons.firstControl
                            onClicked: {
                                gameInfoSection.expanded = !gameInfoSection.expanded
                                Qt.callLater(function() { root.revealFocusedItem(descriptionToggle) })
                            }
                        }
                    }
                    Text {
                        Layout.fillWidth: true
                        visible: gameInfoSection.facts.length > 0
                        text: gameInfoSection.facts.join("  ·  ")
                        textFormat: Text.PlainText
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: (root.couchMode ? 15 : UiMetrics.label) * root.uiScale
                        wrapMode: Text.Wrap
                    }
                    Text {
                        objectName: "gameCredits"
                        Layout.fillWidth: true
                        visible: gameInfoSection.credits !== ""
                        text: gameInfoSection.credits
                        textFormat: Text.PlainText
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: (root.couchMode ? 15 : UiMetrics.supporting) * root.uiScale
                        wrapMode: Text.Wrap
                    }
                    Text {
                        objectName: "regionalIdentityText"
                        Layout.fillWidth: true
                        readonly property var info: gameInfoSection.entry || ({})
                        text: {
                            const lines = []
                            if (info.romContext) lines.push(info.romContext)
                            if (info.title && root.comparableTitle(info.title) !== root.comparableTitle(info.localTitle || root.game.title)) {
                                lines.push("Catalog title: " + (info.title || ""))

                            }
                            return lines.join("\n")
                        }
                        visible: text !== ""
                        textFormat: Text.PlainText
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: (root.couchMode ? 15 : UiMetrics.supporting) * root.uiScale
                        wrapMode: Text.Wrap
                    }
                    GlassButton {
                        id: aliasesToggle
                        property Item controllerUpTarget: descriptionToggle.visible ? descriptionToggle : playButton
                        property Item controllerDownTarget: statusButtons.firstControl
                        objectName: "aliasesToggle"
                        readonly property var names: ((gameInfoSection.entry || {}).titleEvidence || []).filter((name, index, all) => all.indexOf(name) === index)
                        visible: names.length > 0
                        compact: true
                        text: (root.aliasesExpanded ? "HIDE OTHER NAMES" : "OTHER NAMES") + " (" + names.length + ")"
                        onClicked: root.aliasesExpanded = !root.aliasesExpanded
                    }
                    Text {
                        objectName: "aliasesText"
                        Layout.fillWidth: true
                        visible: aliasesToggle.visible && root.aliasesExpanded
                        text: aliasesToggle.names.join("\n")
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: (root.couchMode ? 15 : UiMetrics.supporting) * root.uiScale
                    }
                    ProtonDbBadge {
                        id: detailsProtonBadge
                        Layout.fillWidth: true
                        gameSource: root.selectedInstallation.source || ""
                        appId: root.selectedInstallation.appId || ""
                        font.pixelSize: (root.couchMode ? 15 : UiMetrics.label) * root.uiScale
                        fetchEnabled: root.visible && !DemoMode
                    }
                    Text {
                        Layout.fillWidth: true
                        visible: detailsProtonBadge.visible
                        text: detailsProtonBadge.details
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: (root.couchMode ? 13 : UiMetrics.supporting) * root.uiScale
                    }
                    Flow {
                        Layout.fillWidth: true
                        id: externalLinks
                        spacing: 8
                        visible: !DemoMode

                        GlassButton {
                            visible: root.selectedInstallation.source === "Steam"
                                     && /^[1-9][0-9]{0,9}$/.test(root.selectedInstallation.appId)
                                     && Number(root.selectedInstallation.appId) < 2147483648
                            compact: true
                            text: "PROTONDB"
                            onClicked: Qt.openUrlExternally(
                                "https://www.protondb.com/app/" + root.selectedInstallation.appId)
                        }

                        // A dump of a game with a native PC port links to the port.
                        Repeater {
                            model: root.nativePortSuggestions
                            GlassButton {
                                required property var modelData
                                objectName: "nativePortButton"
                                compact: true
                                text: "NATIVE PORT: " + modelData.name.toUpperCase()
                                      + (modelData.linux ? "" : " (WINDOWS)")
                                Accessible.name: "Open " + modelData.name + ", a native PC port of this game"
                                onClicked: Qt.openUrlExternally(modelData.repo)
                            }
                        }

                        GlassButton {
                            objectName: "pcGamingWikiButton"
                            compact: true
                            text: "PCGAMINGWIKI"
                            onClicked: Qt.openUrlExternally(
                                "https://www.pcgamingwiki.com/w/index.php?search="
                                + encodeURIComponent(root.game.title || ""))
                        }
                    }

                    GlassButton {
                        objectName: "romDetailsToggle"
                        visible: root.displayTitle !== (root.game.title || "")
                        compact: true
                        text: root.romDetailsExpanded ? "HIDE ROM DETAILS" : "ROM DETAILS"
                        onClicked: root.romDetailsExpanded = !root.romDetailsExpanded
                    }
                    Text {
                        Layout.fillWidth: true
                        Layout.maximumWidth: 760 * root.uiScale
                        visible: root.romDetailsExpanded
                        text: (root.detailsEntry.romFilename || root.game.title || "")
                        textFormat: Text.PlainText
                        wrapMode: Text.Wrap
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting * root.uiScale
                    }
                    Text {
                        Layout.fillWidth: true
                        visible: gameInfoSection.fromIgdb
                        text: "Game information from IGDB"
                        textFormat: Text.PlainText
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting * root.uiScale
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 8
                    visible: root.showOrganizationControls
                    spacing: 9

                    Text {
                        text: "ORGANIZE"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: root.sectionTitleSize
                        font.weight: Font.Bold
                        font.letterSpacing: 0.6
                    }

                    GridLayout {
                        id: statusLayout
                        objectName: "statusLayout"
                        Layout.fillWidth: true
                        // Two columns of buttons need about two hundred and thirty pixels, and
                        // a GridLayout does not shrink a child below the width of its own text:
                        // it overflows and the scroll view clips it. Drop to a single column
                        // before that happens rather than cutting the labels in half.
                        columns: detailsContent.width < 300 ? 1
                               : detailsContent.width < 560 ? 2 : 5
                        columnSpacing: 6
                        rowSpacing: 6
                        Text {
                            text: "STATUS"
                            color: Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: root.sectionLabelSize
                            Layout.preferredWidth: statusLayout.columns === 1 ? -1 : root.sectionLabelWidth
                            Layout.columnSpan: statusLayout.columns === 2 ? 2 : 1
                        }
                        Repeater {
                            id: statusButtons
                            property Item firstControl: null
                            onItemAdded: function(index, item) { if (index === 0) firstControl = item }
                            onItemRemoved: function(index, item) { if (firstControl === item) firstControl = null }
                            model: ["backlog", "playing", "completed", "abandoned"]
                            GlassButton {
                                required property string modelData
                                required property int index
                                objectName: "completionStatus-" + modelData
                                property Item controllerUpTarget: index === 0 ? (aliasesToggle.visible ? aliasesToggle : descriptionToggle.visible ? descriptionToggle : playButton) : null
                                compact: true
                                Layout.fillWidth: true
                                text: modelData.toUpperCase()
                                selectable: true
                                selected: (root.game.completionStatus || "") === modelData
                                onClicked: root.completionStatusRequested(
                                               selected ? "" : modelData)
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            text: "TAGS"
                            color: Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: root.sectionLabelSize
                            Layout.preferredWidth: statusLayout.columns === 1 ? -1 : root.sectionLabelWidth
                        }
                        TextField {
                            id: tagsField
                            objectName: "detailsTagsField"
                            property Item controllerRightTarget: tagsFieldClear.visible ? tagsFieldClear : null
                            rightPadding: tagsFieldClear.reservedWidth
                            FieldClearButton { id: tagsFieldClear; field: tagsField }
                            property bool controllerNavigation: root.couchMode || (Controller !== null && Controller.driving)
                            Layout.fillWidth: true
                            placeholderText: "Co-op, cozy, difficult"
                            Accessible.name: "Tags"
                            Binding { target: tagsField; property: "font.pixelSize"; when: root.couchMode; value: 16 * root.uiScale }
                            // Copy the saved tags in instead of binding so an achievement
                            // refresh or rescan mid-edit cannot overwrite what is being typed.
                            readonly property string savedText: root.game.tags ? root.game.tags.join(", ") : ""
                            onSavedTextChanged: if (!activeFocus) text = savedText
                            Component.onCompleted: text = savedText
                            color: Theme.foreground
                            placeholderTextColor: Theme.mutedText
                            font.family: Theme.fontFamily
                            selectByMouse: true
                            background: Rectangle {
                                radius: Math.max(5, Theme.cornerRadius)
                                color: Qt.alpha(Theme.foreground, 0.045)
                                border.color: tagsField.activeFocus
                                              ? Theme.accent
                                              : Qt.alpha(Theme.foreground, 0.15)
                            }

                            function acceptInput(event) {
                                if (TextEntry.keyboardNeeded) {
                                    root.textEntryRequested(tagsField, "EDIT TAGS", false,
                                                            tagsField.placeholderText)
                                    event.accepted = true
                                } else {
                                    root.tagsRequested(text)
                                }
                            }
                            function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                            Keys.onReturnPressed: event => acceptInput(event)
                            Keys.onEnterPressed: function(event) {
                                if (TextEntry.keyboardNeeded) {
                                    root.textEntryRequested(tagsField, "EDIT TAGS", false,
                                                            tagsField.placeholderText)
                                    event.accepted = true
                                } else {
                                    root.tagsRequested(text)
                                }
                            }
                        }
                        GlassButton {
                            compact: true
                            text: "SAVE"
                            onClicked: root.tagsRequested(tagsField.text)
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            text: "NOTES"
                            color: Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: root.sectionLabelSize
                            Layout.preferredWidth: root.sectionLabelWidth
                        }
                        TextField {
                            id: noteField
                            objectName: "gameNoteField"
                            property bool controllerNavigation: root.couchMode || (Controller !== null && Controller.driving)
                            Layout.fillWidth: true
                            placeholderText: "Build notes, controls, boss tips..."
                            Accessible.name: "Personal game notes"
                            Binding { target: noteField; property: "font.pixelSize"; when: root.couchMode; value: 16 * root.uiScale }
                            readonly property string savedNote: root.game.note || ""
                            property string lastSyncedNote: ""
                            onSavedNoteChanged: {
                                if (!activeFocus || text === lastSyncedNote) {
                                    text = savedNote
                                    lastSyncedNote = savedNote
                                }
                            }
                            Component.onCompleted: {
                                text = savedNote
                                lastSyncedNote = savedNote
                            }
                            color: Theme.foreground
                            placeholderTextColor: Theme.mutedText
                            font.family: Theme.fontFamily
                            selectByMouse: true
                            background: Rectangle {
                                radius: Math.max(5, Theme.cornerRadius)
                                color: Qt.alpha(Theme.foreground, 0.045)
                                border.color: noteField.activeFocus
                                              ? Theme.accent
                                              : Qt.alpha(Theme.foreground, 0.15)
                            }
                            function acceptInput(event) {
                                if (TextEntry.keyboardNeeded) {
                                    root.textEntryRequested(noteField, "GAME NOTES", false,
                                                            noteField.placeholderText)
                                    event.accepted = true
                                } else {
                                    noteField.lastSyncedNote = text
                                    root.noteRequested(text)
                                }
                            }
                            function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                            Keys.onReturnPressed: event => acceptInput(event)
                            Keys.onEnterPressed: event => acceptInput(event)
                        }
                        GlassButton {
                            objectName: "saveNoteButton"
                            compact: true
                            text: "SAVE"
                            onClicked: {
                                noteField.lastSyncedNote = noteField.text
                                root.noteRequested(noteField.text)
                            }
                        }
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        spacing: 8
                        Text {
                            text: "COLLECTIONS"
                            color: Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: root.sectionLabelSize
                            Layout.preferredWidth: statusLayout.columns === 1 ? -1 : root.sectionLabelWidth
                            Layout.alignment: Qt.AlignTop
                            topPadding: Math.max(0, Math.round((newCollectionButton.height - font.pixelSize) / 2))
                        }
                        Flow {
                            id: collectionButtons
                            objectName: "collectionsFlow"
                            Layout.fillWidth: true
                            spacing: 6
                            Repeater {
                                model: Library.collectionNames
                                GlassButton {
                                    required property string modelData
                                    compact: true
                                    maximumLabelWidth: Math.max(80, collectionButtons.width - 22 * displayScale)
                                    text: modelData.toUpperCase()
                                    selectable: true
                                    selected: root.game.collections
                                              ? root.game.collections.indexOf(modelData) >= 0
                                              : false
                                    onClicked: root.collectionToggled(modelData, !selected)
                                }
                            }
                            GlassButton {
                                id: newCollectionButton
                                objectName: "newCollectionButton"
                                property Item controllerDownTarget:
                                    metadataEditor.visible && metadataEditor.firstControl.enabled
                                    ? metadataEditor.firstControl
                                    : insightRefreshButton.visible && insightRefreshButton.enabled
                                      ? insightRefreshButton
                                      : achievementSortButton.visible && achievementSortButton.enabled
                                        ? achievementSortButton
                                        : achievementRefreshButton.visible && achievementRefreshButton.enabled
                                          ? achievementRefreshButton : null
                                compact: true
                                text: "+ NEW COLLECTION"
                                onClicked: {
                                    root.collectionEditorOpen = true
                                    Qt.callLater(function() {
                                        if (TextEntry.keyboardNeeded) {
                                            root.textEntryRequested(
                                                collectionField, "NEW COLLECTION", false,
                                                collectionField.placeholderText)
                                        } else {
                                            collectionField.forceActiveFocus()
                                        }
                                    })
                                }
                            }
                        }
                    }

                    GridLayout {
                        id: collectionEditor
                        Layout.fillWidth: true
                        visible: root.collectionEditorOpen
                        columns: detailsContent.width < 600 ? 2 : 4
                        columnSpacing: 8
                        rowSpacing: 8
                        Text {
                            text: "NEW"
                            color: Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: root.sectionLabelSize
                            Layout.preferredWidth: root.sectionLabelWidth
                            Layout.columnSpan: collectionEditor.columns === 2 ? 2 : 1
                        }
                        TextField {
                            id: collectionField
                            property Item controllerRightTarget: collectionFieldClear.visible ? collectionFieldClear : null
                            rightPadding: collectionFieldClear.reservedWidth
                            FieldClearButton { id: collectionFieldClear; field: collectionField }
                            property bool controllerNavigation: root.couchMode || (Controller !== null && Controller.driving)
                            Layout.fillWidth: true
                            Layout.maximumWidth: 360 * root.uiScale
                            Layout.columnSpan: collectionEditor.columns === 2 ? 2 : 1
                            placeholderText: "New collection"
                            Binding { target: collectionField; property: "font.pixelSize"; when: root.couchMode; value: 16 * root.uiScale }
                            Accessible.name: placeholderText
                            color: Theme.foreground
                            placeholderTextColor: Theme.mutedText
                            font.family: Theme.fontFamily
                            selectByMouse: true
                            background: Rectangle {
                                radius: Math.max(5, Theme.cornerRadius)
                                color: Qt.alpha(Theme.foreground, 0.045)
                                border.color: collectionField.activeFocus
                                              ? Theme.accent
                                              : Qt.alpha(Theme.foreground, 0.15)
                            }

                            function acceptInput(event) {
                                if (TextEntry.keyboardNeeded) {
                                    root.textEntryRequested(collectionField, "NEW COLLECTION",
                                                            false, collectionField.placeholderText)
                                } else {
                                    root.collectionCreateRequested(text)
                                    clear()
                                }
                            }
                            function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
                            Keys.onReturnPressed: event => acceptInput(event)
                            Keys.onEnterPressed: {
                                if (TextEntry.keyboardNeeded) {
                                    root.textEntryRequested(collectionField, "NEW COLLECTION",
                                                            false, collectionField.placeholderText)
                                } else {
                                    root.collectionCreateRequested(text)
                                    clear()
                                }
                            }
                        }
                        GlassButton {
                            compact: true
                            Layout.fillWidth: collectionEditor.columns === 2
                            text: "CREATE + ADD"
                            onClicked: {
                                root.collectionCreateRequested(collectionField.text)
                                collectionField.clear()
                            }
                        }
                        GlassButton {
                            compact: true
                            Layout.fillWidth: collectionEditor.columns === 2
                            text: "CANCEL"
                            onClicked: root.closeCollectionEditor()
                        }
                    }
                }

                ColumnLayout {
                    id: insightsSection
                    objectName: "insightsSection"
                    Layout.fillWidth: true
                    Layout.topMargin: 12
                    spacing: 10
                    visible: root.insightsKey !== "" && Insights !== null
                    readonly property var metrics: {
                        if (!Insights) {
                            return []
                        }
                        const values = []
                        if (Insights.criticScore >= 0) {
                            values.push({ label: "IGDB CRITIC",
                                          value: Insights.criticScore + " / 100" })
                        }
                        if (Insights.rushedHours > 0) {
                            values.push({ label: "RUSHED",
                                          value: Insights.rushedHours + " H" })
                        }
                        if (Insights.normalHours > 0) {
                            values.push({ label: "MAIN + EXTRAS",
                                          value: Insights.normalHours + " H" })
                        }
                        if (Insights.completeHours > 0) {
                            values.push({ label: "COMPLETIONIST",
                                          value: Insights.completeHours + " H" })
                        }
                        return values
                    }

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: "GAME INSIGHTS · IGDB"
                            color: Theme.brightForeground
                            font.family: Theme.fontFamily
                            font.pixelSize: UiMetrics.body
                            font.weight: Font.Bold
                            font.letterSpacing: 0.6
                        }
                        Item { Layout.fillWidth: true }
                        GlassButton {
                            id: insightRefreshButton
                            objectName: "insightRefreshButton"
                            property Item controllerUpTarget:
                                metadataEditor.visible && metadataEditor.lastControl.enabled
                                ? metadataEditor.lastControl : newCollectionButton
                            property Item controllerDownTarget:
                                achievementSortButton.visible && achievementSortButton.enabled
                                ? achievementSortButton
                                : achievementRefreshButton.visible && achievementRefreshButton.enabled
                                  ? achievementRefreshButton : null
                            compact: true
                            text: Insights && Insights.configured
                                  ? (Insights.refreshing ? "REFRESHING" : "REFRESH")
                                  : "CONNECT IGDB"
                            enabled: Insights && !Insights.refreshing
                            onClicked: {
                                if (Insights.configured) {
                                    Insights.refreshSteam(root.insightsKey)
                                } else {
                                    root.connectRequested()
                                }
                            }
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        text: Insights ? Insights.statusText : ""
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting
                        wrapMode: Text.Wrap
                    }

                    GridLayout {
                        id: insightsGrid
                        Layout.fillWidth: true
                        visible: insightsSection.metrics.length > 0
                        readonly property real minimumMetricWidth: UiMetrics.scaled(130)
                        columns: Math.max(1, Math.min(
                                              insightsSection.metrics.length,
                                              Math.floor((detailsContent.width + columnSpacing)
                                                         / (minimumMetricWidth + columnSpacing))))
                        columnSpacing: 10
                        rowSpacing: 10

                        Repeater {
                            model: insightsSection.metrics

                            Rectangle {
                                required property var modelData
                                Layout.fillWidth: true
                                Layout.minimumWidth: insightsGrid.minimumMetricWidth
                                Layout.maximumWidth: 340
                                Layout.preferredHeight: UiMetrics.scaled(72)
                                radius: Math.max(5, Theme.cornerRadius)
                                color: Qt.alpha(Theme.foreground, 0.045)
                                border.color: Qt.alpha(Theme.foreground, 0.13)

                                Column {
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.verticalCenter: parent.verticalCenter
                                    anchors.leftMargin: 14
                                    anchors.rightMargin: 14
                                    spacing: 6
                                    Text {
                                        width: parent.width
                                        elide: Text.ElideRight
                                        text: modelData.label
                                        color: Theme.mutedText
                                        font.family: Theme.fontFamily
                                        font.pixelSize: UiMetrics.caption
                                        font.weight: Font.DemiBold
                                    }
                                    Text {
                                        width: parent.width
                                        elide: Text.ElideRight
                                        text: modelData.value
                                        color: Theme.brightForeground
                                        font.family: Theme.fontFamily
                                        font.pixelSize: UiMetrics.body
                                        font.weight: Font.DemiBold
                                    }
                                }
                            }
                        }
                    }

                    Text {
                        visible: insightsSection.metrics.length > 0
                        text: "Critic aggregate and time estimates provided by IGDB"
                        color: Qt.alpha(Theme.foreground, 0.48)
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.supporting
                    }
                }

                Text { Layout.fillWidth: true; wrapMode: Text.Wrap; visible: root.shownReviewReasons.length > 0; text: "Needs review: " + root.shownReviewReasons.map(reason => reason.label).join(", "); color: Theme.mutedText; font.family: Theme.fontFamily; font.pixelSize: root.sectionNoteSize }
                LaunchSetupPanel {
                    id: launchSetup
                    Layout.fillWidth: true
                    installation: root.selectedInstallation
                    undoRelocationAvailable: {
                        const update = root.reviewRevision
                        return typeof LibraryRepair !== "undefined" && LibraryRepair
                               && LibraryRepair.hasRelocation(root.game.metadataKey || "")
                    }
                    onTextEntryRequested: (target,title,password,placeholder) => root.textEntryRequested(target,title,password,placeholder)
                    onLocateMissingContentRequested: path => root.relocationRequested(root.game.metadataKey || "")
                    onUndoRelocationRequested: if (typeof LibraryRepair !== "undefined" && LibraryRepair)
                                                   LibraryRepair.undoRelocation(root.game.metadataKey || "")
                }

                ColumnLayout {
                    id: achievementListSection
                    objectName: "achievementListSection"
                    Layout.fillWidth: true
                    Layout.topMargin: 12
                    spacing: 9
                    visible: root.selectedInstallation.source === "Steam"
                             || root.selectedInstallation.source === "RetroArch"
                             || root.achievementSourceIsXbox
                             || (root.achievementSourceIsEpic && root.achievementAccount !== null)

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: "ACHIEVEMENT PROGRESS"
                            color: Theme.foreground
                            font.family: Theme.fontFamily
                            font.pixelSize: root.sectionLabelSize
                            font.weight: Font.DemiBold
                        }
                        Item { Layout.fillWidth: true }
                        Text {
                            text: root.displayedAchievementTotal > 0
                                  ? Math.round(root.displayedAchievementsUnlocked * 100
                                               / root.displayedAchievementTotal) + "%"
                                  : root.cardProgress + "%"
                            color: Theme.accent
                            font.family: Theme.fontFamily
                            font.pixelSize: root.sectionLabelSize
                            font.weight: Font.DemiBold
                        }
                    }

                    Rectangle {
                        Layout.fillWidth: true
                        Layout.preferredHeight: Math.round(5 * root.uiScale)
                        radius: height / 2
                        color: Qt.alpha(Theme.foreground, 0.1)

                        Rectangle {
                            width: parent.width * (root.displayedAchievementTotal > 0
                                                   ? root.displayedAchievementsUnlocked
                                                     / root.displayedAchievementTotal
                                                   : root.cardProgress / 100)
                            height: parent.height
                            radius: parent.radius
                            color: Theme.accent
                        }
                    }
                }

                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.topMargin: 18
                    spacing: 10
                    visible: root.selectedInstallation.source === "Steam"
                             || root.selectedInstallation.source === "RetroArch"
                             || root.achievementSourceIsXbox
                             || (root.achievementSourceIsEpic && root.achievementAccount !== null)

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: "ACHIEVEMENTS"
                            color: Theme.brightForeground
                            font.family: Theme.fontFamily
                            font.pixelSize: root.sectionTitleSize
                            font.weight: Font.Bold
                            font.letterSpacing: 0.7
                        }
                        Item { Layout.fillWidth: true }
                        GlassButton {
                            id: achievementSortButton
                            objectName: "achievementSortButton"
                            property Item controllerUpTarget:
                                insightRefreshButton.visible && insightRefreshButton.enabled
                                ? insightRefreshButton
                                : metadataEditor.visible && metadataEditor.lastControl.enabled
                                  ? metadataEditor.lastControl : newCollectionButton
                            property Item controllerRightTarget:
                                achievementRefreshButton.visible && achievementRefreshButton.enabled
                                ? achievementRefreshButton : null
                            visible: Achievements.total > 1
                            compact: true
                            text: Achievements.sortMode === 0
                                  ? "SORT: STATUS" : "SORT: UNLOCK DATE"
                            onClicked: Achievements.sortMode = (Achievements.sortMode + 1) % 2
                        }
                        GlassButton {
                            id: achievementRefreshButton
                            objectName: "achievementRefreshButton"
                            property Item controllerUpTarget:
                                insightRefreshButton.visible && insightRefreshButton.enabled
                                ? insightRefreshButton
                                : metadataEditor.visible && metadataEditor.lastControl.enabled
                                  ? metadataEditor.lastControl : newCollectionButton
                            property Item controllerLeftTarget:
                                achievementSortButton.visible && achievementSortButton.enabled
                                ? achievementSortButton : null
                            // Xbox achievements come through Xodus Nexus, which has nothing to
                            // connect here.
                            visible: root.achievementAccount !== null
                                     && (root.achievementAccount.hasApiKey || !root.achievementSourceIsXbox)
                            compact: true
                            text: root.achievementAccount && root.achievementAccount.hasApiKey
                                  ? (root.achievementAccount.busy ? "REFRESHING"
                                     : root.achievementSourceIsRetroArch ? "REFRESH RETROACHIEVEMENTS"
                                     : root.achievementSourceIsXbox ? "REFRESH XBOX"
                                     : root.achievementSourceIsEpic ? "REFRESH EPIC"
                                     : "REFRESH STEAM")
                                  : root.achievementSourceIsRetroArch ? "CONNECT RETROACHIEVEMENTS"
                                  : root.achievementSourceIsEpic ? "SIGN IN TO EPIC"
                                                                       : "CONNECT STEAM"
                            enabled: !root.achievementAccount || !root.achievementAccount.busy
                            onClicked: {
                                if (root.achievementAccount.hasApiKey) {
                                    root.achievementAccount.refreshAchievements(
                                                root.selectedInstallation.appId)
                                } else {
                                    root.achievementConnectRequested()
                                }
                            }
                        }
                        Text {
                            objectName: "achievementCountText"
                            Layout.leftMargin: 10 * root.uiScale
                            text: root.displayedAchievementsUnlocked + " / "
                                  + root.displayedAchievementTotal
                            color: Theme.accent
                            font.family: Theme.fontFamily
                            font.pixelSize: root.sectionLabelSize
                            font.weight: Font.DemiBold
                        }
                    }

                    Text {
                        Layout.fillWidth: true
                        text: Achievements.statusText
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: root.sectionNoteSize
                        wrapMode: Text.Wrap
                    }

                    Text {
                        Layout.fillWidth: true
                        visible: root.achievementAccount && root.achievementAccount.statusText.length > 0
                        text: root.achievementAccount ? root.achievementAccount.statusText : ""
                        color: root.achievementAccount && (root.achievementAccount.state === "invalid-key"
                                                || root.achievementAccount.state === "private"
                                                || root.achievementAccount.state === "unsupported"
                                                || root.achievementAccount.state === "rate-limited")
                               ? Theme.yellow : Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: root.sectionNoteSize
                        wrapMode: Text.Wrap
                    }

                    GridLayout {
                        id: achievementGrid
                        Layout.fillWidth: true
                        visible: Achievements.total > 0
                        columns: detailsContent.width < 620 * root.uiScale ? 1 : 2
                        columnSpacing: 10 * root.uiScale
                        rowSpacing: 10 * root.uiScale

                        Repeater {
                            model: Achievements

                            AchievementCard {
                                Layout.fillWidth: true
                                displayScale: root.uiScale
                                sourceLabel: root.achievementSourceIsRetroArch ? "RETROACHIEVEMENTS"
                                             : root.achievementSourceIsXbox ? "XBOX"
                                             : root.achievementSourceIsEpic ? "EPIC" : "STEAM"
                            }
                        }
                    }
                }

                ColumnLayout {
                    id: clipSection
                    objectName: "clipSection"
                    Layout.fillWidth: true
                    Layout.topMargin: 18
                    spacing: 10
                    visible: root.highlightClips.length > 0

                    RowLayout {
                        Layout.fillWidth: true
                        Text {
                            text: "MEDIA"
                            color: Theme.brightForeground
                            font.family: Theme.fontFamily
                            font.pixelSize: (root.couchMode ? 18 : UiMetrics.body) * root.uiScale
                            font.weight: Font.Bold
                            font.letterSpacing: 0.7
                        }
                        Text {
                            objectName: "clipCountText"
                            Layout.leftMargin: 10 * root.uiScale
                            text: root.highlightClips.length
                            color: Theme.accent
                            font.family: Theme.fontFamily
                            font.pixelSize: (root.couchMode ? 16 : UiMetrics.caption) * root.uiScale
                            font.weight: Font.DemiBold
                        }
                        Item { Layout.fillWidth: true }
                        GlassButton {
                            objectName: "clipFolderButton"
                            // Opening a file manager is for the desk, not the TV.
                            visible: !root.couchMode && root.highlightClips.length > 0
                            compact: true
                            text: "SHOW IN FOLDER"
                            onClicked: HighlightClips.showInFolder(root.highlightClips[0].path)
                        }
                    }

                    GridLayout {
                        id: clipGrid
                        objectName: "clipGrid"
                        // Cards keep a thumbnail size instead of stretching, so one clip does not
                        // fill the page with its still.
                        readonly property real cardWidth: Math.min(detailsContent.width, 300 * root.uiScale)
                        columns: Math.max(1, Math.floor((detailsContent.width + columnSpacing)
                                                        / (cardWidth + columnSpacing)))
                        columnSpacing: 10
                        rowSpacing: 10

                        Repeater {
                            model: root.highlightClips

                            Rectangle {
                                id: clipCard
                                required property int index
                                required property var modelData
                                readonly property bool isScreenshot: modelData.kind === "screenshot"
                                readonly property string mediaKey: (modelData.kind || "clip") + ":" + modelData.id
                                readonly property bool armed: root.trashArmedClip === mediaKey
                                objectName: "clipCard" + index
                                Layout.preferredWidth: clipGrid.cardWidth
                                Layout.preferredHeight: clipColumn.implicitHeight + 16 * root.uiScale
                                radius: Math.max(6, Theme.cornerRadius)
                                color: Qt.alpha(Theme.foreground, 0.05)
                                border.width: clipCard.activeFocus || playClip.activeFocus || trashClip.activeFocus ? 2 : 1
                                border.color: clipCard.activeFocus || playClip.activeFocus || trashClip.activeFocus
                                              ? Theme.accent : Qt.alpha(Theme.foreground, 0.10)
                                Accessible.role: Accessible.ListItem
                                Accessible.name: (modelData.label || "Clip") + ", " + modelData.when

                                ColumnLayout {
                                    id: clipColumn
                                    anchors.left: parent.left
                                    anchors.right: parent.right
                                    anchors.top: parent.top
                                    anchors.margins: 8 * root.uiScale
                                    spacing: 7 * root.uiScale

                                    Rectangle {
                                        Layout.fillWidth: true
                                        Layout.preferredHeight: width * 9 / 16
                                        radius: 4
                                        color: Qt.alpha(Theme.darkerBackground, 0.7)
                                        clip: true
                                        Image {
                                            anchors.fill: parent
                                            source: clipCard.modelData.image
                                            sourceSize.width: Math.max(1, Math.ceil(width * Math.max(1, Screen.devicePixelRatio)))
                                            sourceSize.height: Math.max(1, Math.ceil(height * Math.max(1, Screen.devicePixelRatio)))
                                            asynchronous: true
                                            fillMode: Image.PreserveAspectCrop
                                            visible: source !== ""
                                        }
                                        Text {
                                            anchors.centerIn: parent
                                            visible: clipCard.modelData.image === ""
                                            text: "\u25b6"
                                            color: Theme.mutedText
                                            font.pixelSize: 22 * root.uiScale
                                        }
                                        Rectangle {
                                            anchors.right: parent.right
                                            anchors.bottom: parent.bottom
                                            anchors.margins: 6 * root.uiScale
                                            width: lengthText.implicitWidth + 10 * root.uiScale
                                            height: lengthText.implicitHeight + 4 * root.uiScale
                                            radius: 3
                                            color: Qt.alpha(Theme.darkerBackground, 0.8)
                                            Text {
                                                id: lengthText
                                                anchors.centerIn: parent
                                                text: clipCard.isScreenshot ? "PNG" : (clipCard.modelData.seconds + " s")
                                                color: Theme.brightForeground
                                                font.family: Theme.fontFamily
                                                font.pixelSize: (root.couchMode ? 13 : UiMetrics.caption) * root.uiScale
                                            }
                                        }
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: clipCard.modelData.label !== "" ? clipCard.modelData.label
                                              : clipCard.modelData.trigger === "achievement" ? "Achievement" : "Clip"
                                        textFormat: Text.PlainText
                                        color: Theme.brightForeground
                                        font.family: Theme.fontFamily
                                        font.pixelSize: (root.couchMode ? 16 : UiMetrics.caption) * root.uiScale
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        Layout.fillWidth: true
                                        text: (clipCard.modelData.trigger === "achievement" ? "ACHIEVEMENT \u00b7 " : "")
                                              + clipCard.modelData.when.toUpperCase()
                                        color: clipCard.modelData.trigger === "achievement" ? Theme.accent : Theme.mutedText
                                        font.family: Theme.fontFamily
                                        font.pixelSize: (root.couchMode ? 12 : UiMetrics.caption) * root.uiScale
                                        font.weight: Font.DemiBold
                                        elide: Text.ElideRight
                                    }
                                    RowLayout {
                                        Layout.fillWidth: true
                                        spacing: 8 * root.uiScale
                                        GlassButton {
                                            id: playClip
                                            objectName: "playClip" + clipCard.index
                                            Layout.fillWidth: true
                                            compact: true
                                            text: clipCard.isScreenshot ? "VIEW" : "PLAY"
                                            onClicked: HighlightClips.play(clipCard.modelData.path)
                                            onActiveFocusChanged: if (!activeFocus && clipCard.armed && !trashClip.activeFocus) root.trashArmedClip = ""
                                        }
                                        GlassButton {
                                            id: trashClip
                                            objectName: "trashClip" + clipCard.index
                                            Layout.fillWidth: true
                                            compact: true
                                            // A second press confirms, so one stray press cannot lose a clip or screenshot.
                                            text: clipCard.armed ? "CONFIRM TRASH" : "TRASH"
                                            selected: clipCard.armed
                                            onClicked: {
                                                if (!clipCard.armed) { root.trashArmedClip = clipCard.mediaKey; return }
                                                root.trashArmedClip = ""
                                                if (clipCard.isScreenshot) HighlightClips.moveScreenshotToTrash(clipCard.modelData.id)
                                                else HighlightClips.moveToTrash(clipCard.modelData.id)
                                            }
                                            onActiveFocusChanged: if (!activeFocus && clipCard.armed) root.trashArmedClip = ""
                                        }
                                    }
                                }
                            }
                        }
                    }
                }
        }
    }

    Row {
        id: detailsFooter
        objectName: "detailsFooter"
        parent: root
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.rightMargin: 54 * root.uiScale
        anchors.bottomMargin: 20 * root.uiScale
        spacing: 20 * root.uiScale
        visible: root.couchMode
        z: 20

        Repeater {
            model: [
                { glyph: Controller.primaryGlyph, label: "SELECT" },
                { glyph: Controller.backGlyph, label: "BACK" },
                { glyph: Controller.favoriteGlyph, label: "FAVORITE" },
                { glyph: "START", label: "DESKTOP" }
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
                        font.pixelSize: UiMetrics.caption * root.uiScale
                        font.weight: Font.Bold
                    }
                }

                Text {
                    anchors.verticalCenter: parent.verticalCenter
                    text: modelData.label
                    color: Theme.mutedText
                    font.family: Theme.fontFamily
                    font.pixelSize: UiMetrics.label * root.uiScale
                    font.weight: Font.DemiBold
                    font.letterSpacing: 0.8
                }
            }
        }
    }
}
    ActionMenu {
        id: identifyPanel
        objectName: "identifyGamePanel"
        host: root.Window.window
        anchorItem: detailsArea.narrowLayout ? detailManageButton : coverEditButton
        title: "GAME & ARTWORK"
        width: Math.min(760 * root.uiScale, root.width - 48)
        height: Math.min(implicitHeight, host.height - 48, 820 * root.uiScale)
        showCloseButton: false
        fixedHeader: true
        doneObjectName: "metadataArtworkButton"
        headerDownTarget: metadataEditor.firstBodyControl
        GameMetadataEditor {
            id: metadataEditor
            objectName: "metadataEditor"
            panelMode: true
            externalDone: identifyPanel.doneControl
            onLocalArtworkRequested: identifyPanel.invoke(root.coverRequested)
            onConnectionsRequested: identifyPanel.invoke(root.connectRequested)
            game: root.game
            couchMode: root.couchMode
            uiScale: root.uiScale
            previousSection: null
            nextSection: null
            onTextEntryRequested: (target, title, password, placeholder) => root.textEntryRequested(target, title, password, placeholder)
        }

    }
    Connections {
        target: identifyPanel
        function onOpened() {
            metadataEditor.editing = true
            Qt.callLater(function() { root.Window.window.focusWithin(identifyPanel.contentItem, true, metadataEditor.firstControl) })
        }
        function onClosed() { metadataEditor.editing = false }
    }
    Connections {
        target: metadataEditor
        function onEditingChanged() { if (!metadataEditor.editing && identifyPanel.opened) identifyPanel.close() }
    }

    ActionMenu {
        id: detailManage
        objectName: "detailManageMenu"
        host: root.Window.window
        anchorItem: detailManageButton
        title: "MANAGE GAME"
                ColumnLayout {
                    Layout.fillWidth: true
                    visible: root.installations.length > 1
                    spacing: 7
                    Text {
                        text: "LAUNCH WITH"
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.label
                        font.weight: Font.DemiBold
                    }
                    GridLayout {
                        Layout.fillWidth: true
                        columns: 1
                        columnSpacing: 8
                        rowSpacing: 8
                        Repeater {
                            id: installationButtons
                            model: root.installations
                            MenuAction {
                                required property var modelData
                                required property int index

                                objectName: "installationChoice_" + index
                                compact: true
                                text: (modelData.source || "LOCAL").toUpperCase()
                                      + (modelData.runner ? " · " + modelData.runner.toUpperCase() : "")
                                      + (modelData.preferred ? " · DEFAULT" : "")
                                selectable: true
                                selected: root.selectedInstallation.source === modelData.source
                                          && (root.selectedInstallation.runner || "") === (modelData.runner || "")
                                          && root.selectedInstallation.appId === modelData.appId
                                onClicked: { root.installationSelected(modelData); detailManage.close() }
                            }
                        }
                    }
                }


        MenuAction {
            id: manageButton
            Layout.fillWidth: true
            compact: true
            objectName: "manageButton"
            visible: root.selectedInstallation.source === "Steam" || root.selectedInstallation.source === "Epic Games" || root.selectedInstallation.source === "Lutris" || root.selectedInstallation.source === "Heroic" || root.selectedInstallation.source === "GOG" || root.selectedInstallation.source === "Faugus" || root.selectedInstallation.source === "RetroArch" || root.selectedInstallation.source === "PCSX2" || root.selectedInstallation.source === "Ryujinx" || root.selectedInstallation.source === "shadPS4" || root.selectedInstallation.source === "Cemu" || root.selectedInstallation.source === "Dolphin" || root.selectedInstallation.source === "Battle.net" || root.selectedInstallation.source === "Xodus Nexus"
            text: "MANAGE IN " + (root.selectedInstallation.source || "LAUNCHER").toUpperCase()
            onClicked: detailManage.invoke(root.manageRequested)
        }
        MenuAction {
            Layout.fillWidth: true
            compact: true
            objectName: "openInstallFolderButton"
            visible: !root.couchMode && (root.selectedInstallation.installPath || root.selectedInstallation.launchTarget || "") !== ""
            text: "OPEN INSTALL FOLDER"
            onClicked: detailManage.invoke(function() {
                root.openInstallFolderRequested(root.selectedInstallation.installPath || root.selectedInstallation.launchTarget || "")
            })
        }
        MenuAction {
            Layout.fillWidth: true
            compact: true
            objectName: "launchSetupMenuButton"
            text: "LAUNCH SETUP"
            onClicked: detailManage.invoke(root.showLaunchSetup)
        }
        MenuAction {
            Layout.fillWidth: true
            compact: true
            objectName: "saveBackupsButton"
            visible: root.saveSourceSupported
            text: "SAVE BACKUPS"
            onClicked: detailManage.invoke(root.showSaveBackups)
        }
        MenuAction {
            id: hideButton
            Layout.fillWidth: true
            compact: true
            objectName: "hideButton"
            text: root.game.hidden ? "UNHIDE" : "HIDE"
            onClicked: detailManage.invoke(root.hiddenRequested)
        }
        MenuAction {
            id: pinButton
            Layout.fillWidth: true
            compact: true
            objectName: "pinButton"
            // Games of a system that lives behind a console card can
            // still hold a spot in the main library.
            visible: !root.game.isPortal && !!root.game.system && Preferences.consolePortalsEnabled && Preferences.consoleLayout(root.game.system) === "card"
            text: root.game.pinned ? "SHOW ONLY INSIDE CONSOLE" : "SHOW BESIDE CONSOLE"
            onClicked: detailManage.invoke(root.pinRequested)
        }
        MenuAction {
            Layout.fillWidth: true
            compact: true
            objectName: "editManualGameButton"
            visible: root.selectedInstallation.source === "Manual"
            text: "EDIT MANUAL GAME"
            onClicked: detailManage.invoke(root.manualEditRequested)
        }
        MenuAction {
            Layout.fillWidth: true
            compact: true
            objectName: "preferredInstallationButton"
            visible: root.installations.length > 1
            text: root.selectedInstallation.preferred ? "DEFAULT INSTALLATION" : "MAKE DEFAULT"
            enabled: !root.selectedInstallation.preferred
            onClicked: detailManage.invoke(root.preferredInstallationRequested)
        }
        MenuAction {
            Layout.fillWidth: true
            compact: true
            visible: !DemoMode
            text: root.game.linked ? "UNLINK INSTALLATIONS" : "LINK INSTALLATION"
            onClicked: detailManage.invoke(function () {
                root.game.linked ? root.unlinkRequested() : root.linkRequested()
            })
        }
    }

    ActionMenu {
        id: playHistoryMenu
        objectName: "playHistoryMenu"
        showCloseButton: false
        host: root.Window.window
        anchorItem: playHistoryButton
        title: "PLAY HISTORY"
        fixedHeader: true
        preferredWidth: 460
        doneObjectName: "playHistoryDoneButton"
        initialFocus: doneControl
        // Empty means the entry list is showing. Otherwise the menu is confirming
        // one deletion, or every recorded session for this game.
        property string pendingKey: ""
        property bool pendingClearAll: false
        property string message: ""
        readonly property bool confirming: pendingKey !== "" || pendingClearAll
        onClosed: {
            pendingKey = ""
            pendingClearAll = false
            message = ""
        }
        // Deleting asks first, and the confirmation always starts on the way out,
        // so a controller or a stray Enter can never remove history by accident.
        function beginDelete(key) {
            pendingClearAll = false
            pendingKey = key
            message = ""
            Qt.callLater(cancelHistoryDelete.forceActiveFocus)
        }
        function beginClearAll() {
            pendingKey = ""
            pendingClearAll = true
            message = ""
            Qt.callLater(cancelHistoryDelete.forceActiveFocus)
        }
        function cancelDelete() {
            pendingKey = ""
            pendingClearAll = false
            message = ""
            Qt.callLater(playHistoryMenu.doneControl.forceActiveFocus)
        }
        function applyDelete() {
            const paths = root.sessionHistoryPaths
            if (pendingClearAll) {
                const removed = SessionRecorderStatus.deleteHistoryForPaths(paths)
                message = removed > 0 ? "Removed " + removed + (removed === 1 ? " session." : " sessions.")
                                      : removed === 0 ? "No recorded sessions were left."
                                                      : "The recorded history could not be removed."
            } else {
                const key = pendingKey
                message = SessionRecorderStatus.deleteSession(key, paths)
                          ? "Session removed."
                          : "This session could not be removed."
            }
            if (pendingClearAll) root.historyPage = 0
            pendingKey = ""
            pendingClearAll = false
            Qt.callLater(function() {
                if (root.historyPage > 0 && root.recordedSessions.length === 0)
                    root.historyPage--
                playHistoryMenu.doneControl.forceActiveFocus()
            })
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting
            visible: !playHistoryMenu.confirming
            text: (SessionRecorderStatus && SessionRecorderStatus.enabled
                   ? "Sessions recorded locally by Omakade. "
                   : "Recording is off. Existing local history is retained. ")
                  + "Deleting a session forgets recorded time only; playtime your emulator "
                  + "or Steam reports is kept."
        }
        Text {
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting
            lineHeight: 1.2
            visible: playHistoryMenu.confirming
            text: playHistoryMenu.pendingClearAll
                  ? "Delete every recorded session for this game? This cannot be undone. "
                    + "Playtime your emulator or Steam reports is not changed."
                  : "Delete this recorded session? This cannot be undone. Playtime your "
                    + "emulator or Steam reports is not changed."
        }
        Text {
            objectName: "playHistoryMessage"
            Layout.fillWidth: true
            visible: text.length > 0
            wrapMode: Text.Wrap
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting
            font.weight: Font.DemiBold
            text: playHistoryMenu.message
        }
        MenuAction {
            id: cancelHistoryDelete
            objectName: "cancelHistoryDelete"
            Layout.fillWidth: true
            visible: playHistoryMenu.confirming
            text: "KEEP"
            onClicked: playHistoryMenu.cancelDelete()
        }
        MenuAction {
            objectName: "confirmHistoryDelete"
            Layout.fillWidth: true
            visible: playHistoryMenu.confirming
            text: playHistoryMenu.pendingClearAll ? "DELETE ALL SESSIONS" : "DELETE SESSION"
            destructive: true
            onClicked: playHistoryMenu.applyDelete()
        }
        Repeater {
            model: root.recordedSessions.slice(0, 8)
            MenuAction {
                required property var modelData
                required property int index
                objectName: "playHistoryEntry_" + index
                Layout.fillWidth: true
                visible: !playHistoryMenu.confirming
                // A session the recorder is still tracking cannot be deleted, so it
                // stays listed without an action and says why.
                enabled: !modelData.active && modelData.sessionKey !== ""
                text: UserDates.format(new Date(modelData.startedAt * 1000), "datetime")
                      + "  ·  " + root.sessionDurationText(modelData.seconds)
                      + "  ·  " + (modelData.source || "Omakade")
                      + (modelData.active ? "  ·  IN PROGRESS" : "")
                onClicked: if (!modelData.active) playHistoryMenu.beginDelete(modelData.sessionKey)
            }
        }
        MenuAction {
            objectName: "previousHistoryPage"
            Layout.fillWidth: true
            visible: !playHistoryMenu.confirming && root.historyPage > 0
            text: "NEWER SESSIONS"
            onClicked: { root.historyPage--; Qt.callLater(playHistoryMenu.doneControl.forceActiveFocus) }
        }
        MenuAction {
            objectName: "nextHistoryPage"
            Layout.fillWidth: true
            visible: !playHistoryMenu.confirming && root.recordedSessions.length > 8
            text: "OLDER SESSIONS"
            onClicked: { root.historyPage++; Qt.callLater(playHistoryMenu.doneControl.forceActiveFocus) }
        }
        MenuAction {
            objectName: "clearHistoryButton"
            Layout.fillWidth: true
            visible: !playHistoryMenu.confirming && (root.recordedSessions.length > 1 || root.historyPage > 0)
            text: "DELETE ALL RECORDED SESSIONS…"
            onClicked: playHistoryMenu.beginClearAll()
        }
    }

    SaveBackupMenu {
        id: saveBackupsMenu
        gameTitle: root.game.title || ""
        sourceLabel: root.selectedInstallation.source || ""
        host: root.Window.window
        anchorItem: detailManageButton
    }

    GameStopPanel {
        id: stopGamePanel
        namePrefix: "detail"
        host: root.Window.window
        anchorItem: stopButton
    }

}
