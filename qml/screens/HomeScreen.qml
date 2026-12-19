import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import "../components"
import "../components/Counts.js" as Counts
import "../components/UserDates.js" as UserDates
import "../components/GameAccessibility.js" as GameAccessibility

FocusScope {
    id: root
    property bool couchMode: false
    readonly property real scaleFactor: couchMode ? 1.25 : 1
    // The library's own scale, so Game Mode's shared header sits in the same place on both.
    readonly property real headerScale: Math.max(0.68, Math.min(2.0, Math.min(width / 1920, height / 1080)))
    // The Now Playing panel is where a couch player acts on a running game, so it
    // gets a real couch scale rather than the desktop scale the rest of Home uses:
    // its text has to be readable from a sofa and its stop control has to be a
    // controller-sized target.
    readonly property real panelScale: couchMode
        ? Math.max(1.25, Math.min(2.4, Math.min(width / 1920, height / 1080) * 1.3))
        : 1
    // The running games the panel shows. One look at the session store can miss a game
    // that is still running, so an empty list replaces a non-empty one only once a fresh
    // look agrees. Until then the rows, the STOP question and focus stay as they are.
    property var nowPlaying: []
    function takeNowPlaying() {
        const running = typeof SessionRecorderStatus !== "undefined" && SessionRecorderStatus
                        ? SessionRecorderStatus.nowPlaying : []
        if (running.length === 0 && root.nowPlaying.length > 0) {
            if (!nowPlayingEmptyCheck.running) nowPlayingEmptyCheck.start()
            return
        }
        nowPlayingEmptyCheck.stop()
        root.nowPlaying = running
    }
    Timer {
        id: nowPlayingEmptyCheck
        objectName: "homeNowPlayingEmptyCheck"
        interval: 1500
        onTriggered: {
            if (typeof SessionRecorderStatus === "undefined" || !SessionRecorderStatus) {
                root.nowPlaying = []
                return
            }
            // Once the store has listed no games it waits longer before its next look, so
            // its list can still be the empty one. Ask it to look again now.
            SessionRecorderStatus.refreshNowPlaying()
            root.nowPlaying = SessionRecorderStatus.nowPlaying
        }
    }
    Connections {
        target: typeof SessionRecorderStatus !== "undefined" ? SessionRecorderStatus : null
        function onNowPlayingChanged() { root.takeNowPlaying() }
    }
    Component.onCompleted: root.takeNowPlaying()
    // The stop control of each running game, in panel order, so arrow-key
    // navigation can move into the panel and back out of it.
    readonly property var nowPlayingStops: {
        const stops = []
        for (let index = 0; index < root.nowPlaying.length; ++index) {
            if (root.nowPlaying[index].stoppable !== false) stops.push(index)
        }
        return stops
    }
    // Which running game's stop control holds focus, by session identity. The panel
    // model is replaced whenever a running session's elapsed time advances, which
    // destroys and recreates every delegate, so focus has to be restored by identity
    // rather than left on an item that no longer exists: without this the controller
    // loses its place about once a second while a game runs.
    property string focusedNowPlayingKey: ""
    function nowPlayingKeyAt(index) {
        const game = root.nowPlaying[index]
        return game ? String(game.pid) + ":" + String(game.path) : ""
    }
    // Moves focus to the stop control the player asked for. `step` is the direction they
    // pressed in, and `current` is the control they are standing on. Both matter: a
    // control that is mid-stop is disabled and cannot take focus, and falling back onto
    // the current one would consume the key with no visible movement, which reads as a
    // broken d-pad.
    function focusNowPlayingStop(index, step = 0, current = null) {
        if (!nowPlayingStops.length) return false
        const position = Math.max(0, Math.min(index, nowPlayingStops.length - 1))
        // The requested control first, then onward in the direction of travel, and only
        // then back the other way to find anything focusable at all.
        const candidates = step >= 0 ? [position, position + 1, position - 1]
                                     : [position, position - 1, position + 1]
        for (const candidate of candidates) {
            if (candidate < 0 || candidate >= nowPlayingStops.length) continue
            const row = nowPlayingList.itemAt(nowPlayingStops[candidate])
            const stop = row ? row.stopControl : null
            if (!stop || stop === current || !stop.visible || !stop.enabled) continue
            root.nowPlayingLeftPanel = false
            root.focusedNowPlayingKey = root.nowPlayingKeyAt(nowPlayingStops[candidate])
            stop.forceActiveFocus(Qt.TabFocusReason)
            reveal(stop)
            return true
        }
        return false
    }
    // Puts focus back on the same running game after the model was replaced. Called
    // once the delegates exist again, and a no-op unless focus was in the panel and
    // something has taken it away.
    function restoreNowPlayingFocus() {
        if (!root.visible || !root.focusedNowPlayingKey) return
        // Focus moved on purpose (the player went back to the toolbar or into the
        // content), so this is not a refresh having stolen it.
        if (root.nowPlayingLeftPanel) return
        // The question about stopping holds focus until it is answered, and any other
        // menu that is open holds it until it closes.
        if (stopConfirm.visible) return
        const win = root.Window.window
        const menu = win ? win.activeActionMenu : null
        if (menu && menu.opened) return
        const focused = win ? win.activeFocusItem : null
        if (root.nowPlayingPosition(focused) >= 0) return
        // On desktop, the player can click or Tab to another control without going
        // through couch navigation; leave focus there when a live control holds it.
        if (!root.couchMode && focused && focused !== root && focused !== win.contentItem
                && focused.visible && focused.enabled) {
            root.focusedNowPlayingKey = ""
            return
        }
        // The panel's list drops a game only once a fresh look at the store agrees, so
        // an empty panel means the game ended, as a list without it does.
        for (let position = 0; position < nowPlayingStops.length; ++position) {
            const index = nowPlayingStops[position]
            if (root.nowPlayingKeyAt(index) !== root.focusedNowPlayingKey) continue
            const row = nowPlayingList.itemAt(index)
            if (row && row.stopControl && row.stopControl.visible) {
                // A control that is mid-stop is disabled and cannot take focus, so the
                // place is held rather than given up: a later refresh focuses it the
                // moment it becomes the enabled FORCE STOP, which is what puts the
                // force-stop within one press of the pad.
                if (row.stopControl.enabled)
                    row.stopControl.forceActiveFocus(Qt.TabFocusReason)
                return
            }
            return
        }
        // The rows came back without that game, so the session ended. That is a
        // deliberate outcome of stopping it, so focus goes back to the toolbar.
        root.focusedNowPlayingKey = ""
        focusHome()
    }
    // Set while a deliberate move takes focus off the panel, so the next model
    // refresh does not pull it back.
    property bool nowPlayingLeftPanel: false
    function leaveNowPlayingPanel() {
        root.nowPlayingLeftPanel = true
        root.focusedNowPlayingKey = ""
    }
    property string focusedIdentity: ""
    property string focusedAction: ""
    property bool launchBusy: false
    property string launchBusyText: "OPENING..."
    property string notice: ""
    property var menuGame: ({})
    property bool allPlaces: false
    signal homeRequested()
    signal libraryRequested()
    signal statsRequested()
    signal settingsRequested()
    signal couchRequested()
    signal gameRequested(var game, string action)
    signal playRequested(var game)
    signal browseRequested(string kind, string value)
    signal sourcesRequested()
    signal guideRequested()
    readonly property var featured: Home.recent.length ? Home.recent[0] : ({})
    readonly property var nextGame: Home.queue.length ? Home.queue[0] : Home.suggestions.length ? Home.suggestions[0] : ({})
    // The toolbar sits above the page, so going back to it shows the top of the page too.
    function focusHome() {
        scroll.stopWheelScroll("focus-home")
        scroll.contentY = scroll.originY
        if (root.couchMode) gameModeHeader.homeButton.forceActiveFocus()
        else homeAppHeader.homeButton.forceActiveFocus()
    }
    function focusKey(game) { return game.queueKey ? "queue:" + game.queueKey : game.identity || "" }
    function focusIdentity(identity) { restoreIdentity(identity, "") }
    function restoreIdentity(identity, action) {
        if (identity && focusKey(featured) === identity) {
            const target = action === "details" || !featuredPlay.enabled ? featuredOpen : featuredPlay
            target.forceActiveFocus(); reveal(target); return
        }
        for (const repeater of [recentTiles, queueTiles, suggestionTiles]) {
            for (let i = 0; i < repeater.count; ++i) {
                const tile = repeater.itemAt(i)
                if (tile && focusKey(tile.game) === identity) {
                    if (action === "actions") tile.focusActions()
                    else tile.focusTile()
                    return
                }
            }
        }
        focusHome()
    }
    function focusQueueActions(identity) {
        for (let i = 0; i < queueTiles.count; ++i) {
            const tile = queueTiles.itemAt(i)
            if (tile && focusKey(tile.game) === identity) { tile.focusActions(); return }
        }
    }
    function queueAction(game, operation) {
        let identity = focusKey(game)
        if (operation === "remove") {
            const queued = Home.queue
            const index = queued.findIndex(item => item.queueKey === game.queueKey)
            const neighbor = queued[index + 1] || queued[index - 1]
            identity = neighbor ? focusKey(neighbor) : ""
        }
        let okay = false
        if (operation === "add") okay = Home.enqueue(game.source, game.runner || "", game.appId)
        else if (operation === "remove") okay = Home.remove(game.queueKey)
        else okay = Home.move(game.queueKey, operation === "up" ? -1 : 1)
        notice = okay ? (operation === "add" ? "Added to Up next" : "") : (Home.error || "Could not update Up next.")
        Qt.callLater(function() { root.focusIdentity(identity) })
    }
    Connections {
        target: Home
        function onChanged() {
            if (root.visible && root.activeFocus && root.focusedIdentity !== "") {
                const identity = root.focusedIdentity
                const action = root.focusedAction
                Qt.callLater(function() {
                    const current = root.Window.window.activeFocusItem
                    if (root.visible && root.activeFocus && (!current || current.homeIdentity !== identity)) root.restoreIdentity(identity, action)
                })
            }
        }
    }
    function stopWheelScroll() { scroll.stopWheelScroll() }
    function reveal(item) {
        if (!item || !root.Window.window.isWithin(item, content)) return
        scroll.stopWheelScroll("focus-reveal")
        const y = item.mapToItem(content, 0, 0).y
        if (y < scroll.contentY + 16) scroll.contentY = Math.max(0, y - 16)
        else if (y + item.height > scroll.contentY + scroll.height - 16)
            scroll.contentY = Math.min(Math.max(0, scroll.contentHeight - scroll.height), y + item.height - scroll.height + 16)
    }
    // The position of a focused stop control within the panel, or -1 when focus is
    // somewhere else. Arrow handling uses it to move between running games.
    function nowPlayingPosition(current) {
        for (let position = 0; position < nowPlayingStops.length; ++position) {
            const row = nowPlayingList.itemAt(nowPlayingStops[position])
            if (row && row.stopControl && row.stopControl === current) return position
        }
        return -1
    }
    // Moves focus into the Home content below the panel, in the order the page
    // reads. Shared so Down out of the panel behaves like Down out of the toolbar.
    function focusContent() {
        if (Home.recent.length) focusIdentity(focusKey(featured))
        else if (Home.queue.length) focusIdentity(focusKey(Home.queue[0]))
        else if (Home.suggestions.length) focusIdentity(focusKey(Home.suggestions[0]))
        else if (Home.gameCount === 0) setupSources.forceActiveFocus()
        else browseAll.forceActiveFocus()
        return true
    }
    function actionBelow(current) {
        for (let index = 0; index < featuredActions.children.length; ++index) {
            const item = featuredActions.children[index]
            if (item.visible && item.y >= current.y + current.height) return true
        }
        return false
    }
    function focusSetupBanner() {
        if (!homeGamingSetupBanner.visible) return false
        homeOpenGamingSetupButton.forceActiveFocus(Qt.TabFocusReason)
        reveal(homeOpenGamingSetupButton)
        return true
    }
    function navigate(current, key) {
        if (current && homeGamingSetupBanner.visible &&
            root.Window.window.isWithin(current, homeGamingSetupBanner)) {
            if (key === Qt.Key_Up) {
                focusHome()
                return true
            }
            if (key === Qt.Key_Down) {
                if (root.couchMode && root.focusNowPlayingStop(0)) return true
                return root.focusContent()
            }
        }
        if (current && key === Qt.Key_Up && root.Window.window.isWithin(current, featureRow)) {
            if (root.couchMode && root.nowPlayingStops.length > 0 &&
                root.focusNowPlayingStop(root.nowPlayingStops.length - 1, -1, current)) {
                return true
            }
            if (root.focusSetupBanner()) return true
            focusHome()
            return true
        }
        // Down from Play and its neighbours starts the shelves at their first card, not
        // whichever card happens to sit nearest the button. A narrow window wraps the
        // buttons, and Down then reaches the wrapped row first.
        if (current && key === Qt.Key_Down && current.parent === featuredActions
                && !root.actionBelow(current)) {
            for (const shelf of [recentTiles, queueTiles, suggestionTiles]) {
                if (shelf.visible && shelf.count > 0) {
                    shelf.itemAt(0).focusTile()
                    return true
                }
            }
        }
        // The Now Playing panel sits above everything else on Home, so in Game Mode it
        // is the first stop below the toolbar and the way back up out of the content.
        // Desktop keeps the arrow order it had, where Down goes straight to the games,
        // and its stop control stays reachable by Tab.
        const position = root.nowPlayingPosition(current)
        if (position >= 0 && root.couchMode &&
            (key === Qt.Key_Up || key === Qt.Key_Down)) {
            const step = key === Qt.Key_Down ? 1 : -1
            const next = position + step
            // Only a control in the direction of travel counts as movement, and never the
            // one already focused: falling back onto it would swallow the key.
            if (next >= 0 && next < root.nowPlayingStops.length &&
                root.focusNowPlayingStop(next, step, current)) {
                return true
            }
            root.leaveNowPlayingPanel()
            // Up out of the first running game returns to the toolbar, which is the
            // only thing above the panel. Down out of the last one moves into the
            // content, so the pad never lands on something that does nothing.
            if (key === Qt.Key_Up) {
                if (root.focusSetupBanner()) return true
                focusHome()
                return true
            }
            return root.focusContent()
        }
        const inGameModeHeader = root.couchMode && current && root.Window.window.isWithin(current, gameModeHeader)
        if (key === Qt.Key_Down &&
            (inGameModeHeader || (!root.couchMode && current === homeAppHeader.homeButton))) {
            if (root.focusSetupBanner()) return true
            if (root.couchMode && root.focusNowPlayingStop(0)) return true
            return root.focusContent()
        }
        return false
    }
    function openGame(game, action = "tile") {
        if (game.available) gameRequested(game, action)
        else notice = "Reconnect the drive or enable this game's source in Settings."
    }
    function gameCaption(game) {
        const parts = [game.system ? game.subtitle || game.source : game.source]
        if (game.playtimeSeconds > 0) parts.push(game.playtimeText + " played")
        return parts.filter(value => !!value).join(" · ")
    }

    function elapsedText(seconds) {
        const total = Math.max(0, Math.floor(seconds || 0))
        if (total < 60) return "<1m"
        const minutes = Math.floor(total / 60)
        if (minutes < 60) return minutes + "m"
        const hours = Math.floor(minutes / 60)
        return (minutes % 60) ? hours + "h " + (minutes % 60) + "m" : hours + "h"
    }
    property string stopFailure: ""
    // STOP ends a running game along with anything it has not saved, and in Game Mode it
    // is the first thing Down from the toolbar lands on. It asks first, and the question
    // opens on the answer that changes nothing, so a reflex press cannot end a game.
    // FORCE STOP only appears after that question was answered with a stop.
    function requestStop(game) {
        if (game.forceReady) {
            stopRunningGame(game)
            return
        }
        stopConfirm.game = { pid: game.pid, procStart: game.procStart, name: game.name || "",
                             key: String(game.pid) + ":" + String(game.path) }
        stopConfirm.open()
    }
    // Puts focus back on a running game's stop control once the question has closed.
    function focusNowPlayingKey(key) {
        for (let position = 0; position < nowPlayingStops.length; ++position) {
            const index = nowPlayingStops[position]
            if (root.nowPlayingKeyAt(index) !== key) continue
            // A control that is mid-stop cannot take focus. Its place is kept, and the
            // next refresh focuses it when it can.
            root.nowPlayingLeftPanel = false
            root.focusedNowPlayingKey = key
            const row = nowPlayingList.itemAt(index)
            const stop = row ? row.stopControl : null
            if (stop && stop.visible && stop.enabled) stop.forceActiveFocus(Qt.TabFocusReason)
            return
        }
        focusHome()
    }
    // The game can end by itself while the question is open, and then there is nothing to ask.
    function dropStaleStopQuestion() {
        if (!stopConfirm.visible) return
        for (let index = 0; index < root.nowPlaying.length; ++index)
            if (root.nowPlayingKeyAt(index) === stopConfirm.game.key) return
        stopConfirm.close()
    }
    function stopRunningGame(game) {
        if (!SessionRecorderStatus) return
        const stopped = game.forceReady ? SessionRecorderStatus.forceStopSession(game.pid, game.procStart)
                                        : SessionRecorderStatus.stopSession(game.pid, game.procStart)
        stopFailure = stopped ? "" : "The stop request could not be sent. Refresh Now Playing and try again."
    }

    component SectionTitle: RowLayout {
        property string title
        property string caption: ""
        property string actionText: ""
        signal actionRequested()
        Layout.fillWidth: true
        Layout.topMargin: 12
        spacing: 12
        Text { textFormat: Text.PlainText; text: title; color: Theme.brightForeground; font.family: Theme.fontFamily; font.pixelSize: UiMetrics.scaled(19) * root.scaleFactor; font.bold: true }
        Text { textFormat: Text.PlainText; Layout.fillWidth: true; text: caption; color: Theme.mutedText; font.family: Theme.fontFamily; elide: Text.ElideRight; horizontalAlignment: Text.AlignRight; font.pixelSize: UiMetrics.supporting * root.scaleFactor }
        GlassButton { visible: actionText !== ""; text: actionText; compact: true; onClicked: actionRequested() }
    }
    component GameShelf: Flickable {
        id: shelf
        property var games: []
        property bool queued: false
        property bool suggested: false
        property var nextShelf: null
        readonly property int columns: Math.max(2, Math.min(6, Math.floor(width / (175 * root.scaleFactor))))
        readonly property real gap: 16
        readonly property real tileWidth: Math.max(1, (width - (columns - 1) * gap) / columns)
        readonly property real buttonScale: root.couchMode ? Math.max(1, Math.min(2.4, root.Window.window.height / 900)) : 1
        // The caption grows with the text size; 69 at 100%.
        readonly property real tileHeight: tileWidth * 1.5 + (UiMetrics.scaled(57) + 12) * root.scaleFactor
        readonly property int count: tiles.count
        readonly property int firstVisibleIndex: Math.min(count, Math.floor(contentX / (tileWidth + gap)) + 1)
        readonly property int lastVisibleIndex: Math.min(count, firstVisibleIndex + columns - 1)
        Layout.fillWidth: true
        Layout.preferredHeight: games.length ? tileHeight : 0
        implicitHeight: games.length ? tileHeight : 0
        clip: true
        flickableDirection: Flickable.HorizontalFlick
        boundsBehavior: Flickable.StopAtBounds
        acceptedButtons: Qt.LeftButton
        contentWidth: Math.max(width, tiles.count * (tileWidth + gap) - gap)
        contentHeight: tileHeight
        function itemAt(index) { return tiles.itemAt(index) }
        function page(direction) {
            contentX = Math.max(0, Math.min(contentWidth - width, contentX + direction * width * 0.85))
        }
        function revealItem(item) {
            if (!item) return
            const left = item.mapToItem(contentItem, 0, 0).x
            const margin = 8
            if (left < contentX + margin) contentX = Math.max(0, left - margin)
            else if (left + item.width > contentX + width - margin)
                contentX = Math.min(Math.max(0, contentWidth - width), left + item.width - width + margin)
        }
        WheelHandler {
            target: null
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            blocking: false
            orientation: Qt.Horizontal
            onWheel: function(event) {
                const horizontal = event.pixelDelta.x !== 0
                                   ? event.pixelDelta.x : event.angleDelta.x / 2
                if (horizontal !== 0) {
                    const previous = shelf.contentX
                    shelf.contentX = Math.max(0, Math.min(shelf.contentWidth - shelf.width,
                                                         shelf.contentX - horizontal))
                    event.accepted = shelf.contentX !== previous
                    return
                }
                event.accepted = false
            }
        }
        WheelHandler {
            target: null
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            blocking: false
            orientation: Qt.Vertical
            onWheel: function(event) {
                if (!(event.modifiers & Qt.ShiftModifier)) {
                    event.accepted = false
                    return
                }
                const vertical = event.pixelDelta.y !== 0
                                 ? event.pixelDelta.y : event.angleDelta.y / 2
                if (vertical !== 0) {
                    const previous = shelf.contentX
                    shelf.contentX = Math.max(0, Math.min(shelf.contentWidth - shelf.width,
                                                         shelf.contentX - vertical))
                    event.accepted = shelf.contentX !== previous
                    return
                }
                event.accepted = false
            }
        }
        Repeater {
            id: tiles
            model: shelf.games.length
            delegate: Item {
                id: tileDelegate
                required property int index
                property var game: shelf.games[index] || ({})
                property var shelfRef: shelf
                property bool queued: shelf.queued
                property bool suggested: shelf.suggested
                property Item openControl: tile.openControl
                property Item actionControl: tile.actionControl
                x: index * (shelf.tileWidth + shelf.gap)
                y: 0
                width: shelf.tileWidth
                height: shelf.tileHeight
                function focusTile() { tile.focusTile() }
                function focusActions() { tile.focusActions() }
                GameTile {
                    id: tile
                    anchors.fill: parent
                    game: tileDelegate.game
                    shelf: tileDelegate.shelfRef
                    queued: tileDelegate.queued
                    suggested: tileDelegate.suggested
                }
            }
        }
    }
    component ShelfPager: RowLayout {
        id: pager
        property var shelf: null
        Layout.fillWidth: true
        visible: shelf && shelf.count > shelf.columns
        spacing: 8
        Text {
            textFormat: Text.PlainText
            Layout.fillWidth: true
            text: pager.shelf ? "Showing " + pager.shelf.firstVisibleIndex + "–"
                                + pager.shelf.lastVisibleIndex + " of " + pager.shelf.count : ""
            color: Theme.mutedText
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.supporting * root.scaleFactor
        }
        // Paging to the end disables the button just pressed; focus moves to the other one
        // rather than disappearing with it.
        function pageBy(direction, pressed, other) {
            pager.shelf.page(direction)
            if (!pressed.enabled && other.enabled) other.forceActiveFocus(Qt.TabFocusReason)
        }
        GlassButton {
            id: previousPage
            compact: true
            text: "PREVIOUS"
            enabled: pager.shelf && pager.shelf.contentX > 1
            Accessible.name: "Previous games in shelf"
            onClicked: pager.pageBy(-1, previousPage, nextPage)
            onActiveFocusChanged: if (activeFocus) root.reveal(this)
        }
        GlassButton {
            id: nextPage
            compact: true
            text: "NEXT"
            enabled: pager.shelf && pager.shelf.contentX < pager.shelf.contentWidth - pager.shelf.width - 1
            Accessible.name: "Next games in shelf"
            onClicked: pager.pageBy(1, nextPage, previousPage)
            onActiveFocusChanged: if (activeFocus) root.reveal(this)
        }
    }
    component GameTile: Item {
        id: tile
        required property var game
        property var shelf
        property bool queued: false
        property bool suggested: false
        property alias openControl: openButton
        property alias actionControl: tileAction
        readonly property real buttonScale: shelf ? shelf.buttonScale : 1
        function focusTile() {
            openButton.forceActiveFocus()
            root.reveal(openButton)
            if (shelf) shelf.revealItem(openButton)
        }
        function focusActions() {
            tileAction.forceActiveFocus()
            root.reveal(tileAction)
            if (shelf) shelf.revealItem(tileAction)
        }
        Button {
            id: openButton
            objectName: "homeTile-" + root.focusKey(tile.game)
            property string homeIdentity: root.focusKey(tile.game)
            // X runs the card's action, so Down and Up stay free to move between shelves.
            function secondaryAction() { tileAction.clicked() }
            anchors.fill: parent
            focusPolicy: Qt.StrongFocus
            Accessible.name: tile.game.title + (tile.game.available ? "" : ", unavailable")
            Accessible.description: (tile.suggested && tile.game.suggestionReason
                                     ? tile.game.suggestionReason + ", " : "")
                                    + GameAccessibility.cardDescription({
                source: tile.game.system ? tile.game.subtitle || tile.game.source : tile.game.source,
                playtime: tile.game.playtimeSeconds > 0 ? tile.game.playtimeText : "",
                favorite: tile.game.favorite, completionStatus: tile.game.completionStatus
            })
            onActiveFocusChanged: if (activeFocus) {
                root.focusedIdentity = root.focusKey(tile.game)
                root.focusedAction = "tile"
                if (tile.shelf) tile.shelf.revealItem(openButton)
            }
            onClicked: root.openGame(tile.game)

            function acceptInput(event) { clicked() }
            function controllerAccept() { acceptInput({ modifiers: Qt.NoModifier, accepted: false }) }
            Keys.onReturnPressed: event => acceptInput(event)
            Keys.onEnterPressed: clicked()
            padding: 0
            background: Rectangle { color: Theme.background; radius: 7; border.width: openButton.activeFocus ? 3 : 1; border.color: openButton.activeFocus ? Theme.accent : Qt.alpha(Theme.foreground, 0.15) }
            contentItem: Item {
                id: cardContent
                Column {
                    anchors.fill: parent
                    spacing: 6
                    Item {
                        width: parent.width
                        height: width * 1.5
                        Rectangle {
                            anchors.fill: parent
                            anchors.margins: 3
                            color: tile.game.accentStart || Theme.background
                            Text {
                                textFormat: Text.PlainText
                                anchors.centerIn: parent
                                text: (tile.game.title || "?").substring(0, 1)
                                color: Theme.brightForeground
                                font.family: Theme.fontFamily
                                font.pixelSize: 48
                                visible: !art.ready
                            }
                        }
                        CoverArtwork {
                            id: art
                            anchors.fill: parent
                            anchors.margins: 3
                            source: tile.game.coverPath || ""
                        }
                        // The same heart badge the library cards use, so a favorite looks
                        // like one on Home too.
                        Rectangle {
                            objectName: "homeFavoriteBadge"
                            visible: !!tile.game.favorite
                            width: 28 * root.scaleFactor
                            height: width
                            radius: width / 2
                            anchors.top: parent.top
                            anchors.right: parent.right
                            anchors.margins: 9 * root.scaleFactor
                            color: Theme.accent
                            border.color: Qt.alpha(Theme.brightForeground, 0.20)

                            // Only favorites build the heart, as on the library cards.
                            Loader {
                                active: !!tile.game.favorite
                                anchors.centerIn: parent
                                sourceComponent: HeartIcon {
                                    filled: true
                                    size: 14 * root.scaleFactor
                                    // readableOn reads theme colors the binding cannot see,
                                    // so name them here.
                                    color: {
                                        Theme.brightForeground
                                        Theme.darkerBackground
                                        return Theme.readableOn(Theme.accent)
                                    }
                                }
                            }
                        }
                        Rectangle {
                            visible: !tile.game.available
                            anchors.bottom: parent.bottom
                            width: parent.width
                            height: 30
                            color: Theme.darkerBackground
                            Text {
                                font.pixelSize: UiMetrics.caption
                                anchors.centerIn: parent
                                text: "UNAVAILABLE"
                                color: Theme.mutedText
                                font.family: Theme.fontFamily
                            }
                        }
                    }
                    Text {
                        textFormat: Text.PlainText
                        x: 10
                        width: parent.width - 20
                        text: tile.game.title || "Unavailable game"
                        color: Theme.brightForeground
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.body * root.scaleFactor
                        font.bold: true
                        maximumLineCount: 2
                        wrapMode: Text.Wrap
                        elide: Text.ElideRight
                        height: UiMetrics.scaled(39) * root.scaleFactor
                    }
                    Text {
                        textFormat: Text.PlainText
                        x: 10
                        width: Math.max(1, parent.width - 20 - (tileAction.visible ? tileAction.width + 8 : 0))
                        text: tile.suggested ? tile.game.suggestionReason : root.gameCaption(tile.game)
                        color: Theme.mutedText
                        font.family: Theme.fontFamily
                        font.pixelSize: UiMetrics.caption * root.scaleFactor
                        elide: Text.ElideRight
                        maximumLineCount: 1
                        wrapMode: Text.NoWrap
                        height: UiMetrics.scaled(18) * root.scaleFactor
                        visible: !tileAction.visible
                    }
                }
                GlassButton {
                    id: tileAction
                    property string homeIdentity: root.focusKey(tile.game)
                    objectName: "homeTileAction-" + root.focusKey(tile.game)
                    property Item controllerUpTarget: openButton
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    anchors.margins: 6
                    width: Math.max(1, Math.min(parent.width - 12, 130 * tile.buttonScale))
                    height: 24 * tile.buttonScale
                    visible: openButton.hovered || openButton.activeFocus || activeFocus
                    compact: true
                    displayScale: tile.buttonScale
                    maximumLabelWidth: Math.max(30, width - 24)
                    text: (Controller.connected ? Controller.favoriteGlyph + "  " : "")
                          + (tile.queued ? "QUEUE ACTIONS" : "+ UP NEXT")
                    Accessible.name: text + " for " + tile.game.title
                    onActiveFocusChanged: if (activeFocus) {
                        root.focusedIdentity = root.focusKey(tile.game)
                        root.focusedAction = "actions"
                        if (tile.shelf) tile.shelf.revealItem(tileAction)
                    }
                    onClicked: {
                        if (tile.queued) { root.menuGame = tile.game; queueMenu.anchorItem = tileAction; queueMenu.open() }
                        else root.queueAction(tile.game, "add")
                    }
                }
            }
        }
    }

    Rectangle { anchors.fill: parent; color: Theme.darkerBackground }
    AppHeader {
        id: homeAppHeader
        objectName: "homeAppHeader"
        objectNamePrefix: "home"
        current: "home"
        contentFocusTarget: Home.recent.length > 0 ? featuredPlay : Home.gameCount === 0 ? setupSources : browseAll
        visible: !root.couchMode
        anchors.top: parent.top
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.topMargin: 24
        anchors.leftMargin: Math.max(22, root.width * 0.032)
        anchors.rightMargin: Math.max(22, root.width * 0.032)
        height: implicitHeight
        onHomeRequested: root.homeRequested()
        onLibraryRequested: root.libraryRequested()
        onStatsRequested: root.statsRequested()
        onSettingsRequested: root.settingsRequested()
        onCouchRequested: root.couchRequested()
    }
    ColumnLayout {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.top: root.couchMode ? parent.top : homeAppHeader.bottom
        anchors.leftMargin: root.couchMode ? Math.round(54 * root.headerScale) : Math.max(22, root.width * 0.032)
        anchors.rightMargin: root.couchMode ? Math.round(54 * root.headerScale) : Math.max(22, root.width * 0.032)
        anchors.topMargin: root.couchMode ? Math.round(32 * root.headerScale) : 18
        anchors.bottomMargin: root.couchMode ? 32 : 16
        spacing: 18
        // Game Mode's header, the same one the library shows.
        GameModeHeader {
            id: gameModeHeader
            objectName: "homeGameModeHeader"
            current: "home"
            uiScale: root.headerScale
            Layout.preferredHeight: root.couchMode ? implicitHeight : 0
            visible: root.couchMode
            buttonChanged: function(button) { if (button.activeFocus) root.focusedIdentity = "" }
            homeName: "homeCouchHomeButton"
            libraryName: "homeLibraryButton"
            statsName: "homeCouchStatsButton"
            settingsName: "homeCouchSettingsButton"
            leaveName: "homeCouchDesktopButton"
            onHomeRequested: root.focusHome()
            onLibraryRequested: root.libraryRequested()
            onStatsRequested: root.statsRequested()
            onSettingsRequested: root.settingsRequested()
            // Goes the way the library's Leave does: straight out with no game running,
            // or to the Game Mode controls with one.
            onLeaveRequested: root.Window.window.setCouchMode(false)
        }
        Flickable {
            id: scroll
            objectName: "homeList"
            Layout.fillWidth: true; Layout.fillHeight: true
            contentWidth: width
            contentHeight: content.implicitHeight + 24
            clip: true
            boundsBehavior: Flickable.StopAtBounds
            property real wheelTargetY: contentY
            property real wheelDirection: 0
            property bool wheelActive: false
            property real wheelPosition: 0
            onWheelPositionChanged: if (wheelActive) contentY = wheelPosition
            readonly property real maximumScrollY: originY + Math.max(0, contentHeight - height)
            function traceScroll(reason) {
                if (ScrollTraceEnabled) console.info("scroll-trace", Date.now(), reason,
                    "y", contentY, "target", wheelTargetY, "running", wheelAnimation.running)
            }
            onContentYChanged: traceScroll("position")
            function stopWheelScroll(reason) {
                traceScroll("stop:" + (reason || "explicit"))
                wheelActive = false
                wheelPosition = contentY
                wheelTargetY = contentY
                wheelDirection = 0
            }
            function handleWheel(event) {
                traceScroll("wheel:" + event.angleDelta.y + ":" + event.pixelDelta.y)
                const pixels = event.pixelDelta.y !== 0
                const travel = pixels ? event.pixelDelta.y : event.angleDelta.y / 120 * 100 * root.scaleFactor
                if (travel === 0) {
                    event.accepted = false
                    return
                }
                const direction = Math.sign(travel)
                const start = wheelAnimation.running && direction === scroll.wheelDirection
                            ? scroll.wheelTargetY : scroll.contentY
                const destination = Math.max(scroll.originY, Math.min(scroll.maximumScrollY, start - travel))
                scroll.wheelDirection = direction
                if (pixels || Preferences.reducedMotion) {
                    scroll.stopWheelScroll()
                    scroll.wheelTargetY = destination
                    scroll.contentY = destination
                } else {
                    if (!scroll.wheelActive) scroll.wheelPosition = scroll.contentY
                    scroll.wheelActive = true
                    scroll.wheelTargetY = destination
                    scroll.wheelPosition = destination
                }
                event.accepted = true
            }
            onMovementStarted: stopWheelScroll("movement-started")
            onContentHeightChanged: stopWheelScroll("content-height")
            onHeightChanged: stopWheelScroll("viewport-height")
            onVisibleChanged: stopWheelScroll("visibility")
            Behavior on wheelPosition {
                enabled: scroll.wheelActive
                SmoothedAnimation {
                    id: wheelAnimation
                    velocity: 1000 * root.scaleFactor
                    maximumEasingTime: 80
                    reversingMode: SmoothedAnimation.Immediate
                }
            }
            WheelHandler {
                target: null
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                blocking: true
                onWheel: function(event) { scroll.handleWheel(event) }
            }
            ScrollBar.vertical: ScrollBar {
                onPressedChanged: if (pressed) scroll.stopWheelScroll()
            }
            ColumnLayout {
                id: content
                width: Math.min(scroll.width - 12, 1480 * root.scaleFactor)
                x: (scroll.width - width) / 2
                spacing: 18
                Text { textFormat: Text.PlainText; text: Counts.text(Home.gameCount, "game") + " ready to explore"; color: Theme.mutedText; font.family: Theme.fontFamily; font.pixelSize: UiMetrics.supporting * root.scaleFactor }
                Text { textFormat: Text.PlainText; Layout.fillWidth: true; visible: Home.error !== "" || root.notice !== ""; text: Home.error || root.notice; color: Theme.brightForeground; font.family: Theme.fontFamily; wrapMode: Text.Wrap; font.pixelSize: UiMetrics.body * root.scaleFactor }
                Text {
                    font.pixelSize: UiMetrics.body * root.scaleFactor
                    textFormat: Text.PlainText
                    Layout.fillWidth: true
                    visible: root.stopFailure.length > 0
                    text: root.stopFailure
                    wrapMode: Text.Wrap
                    color: Theme.red
                    font.family: Theme.fontFamily
                }
                Rectangle {
                    id: homeGamingSetupBanner
                    objectName: "homeGamingSetupBanner"
                    Layout.fillWidth: true
                    visible: typeof GamingSetup !== "undefined" && GamingSetup !== null && GamingSetup.showBanner
                    Layout.preferredHeight: homeSetupRow.implicitHeight + (root.couchMode ? 32 : 22)
                    radius: root.couchMode ? 14 : 10
                    color: Qt.alpha(Theme.accent, 0.10)
                    border.color: Qt.alpha(Theme.accent, root.couchMode ? 0.5 : 0.35)
                    border.width: root.couchMode ? 2 : 1
                    RowLayout {
                        id: homeSetupRow
                        anchors.left: parent.left; anchors.right: parent.right; anchors.verticalCenter: parent.verticalCenter
                        anchors.margins: root.couchMode ? 16 : 12
                        spacing: root.couchMode ? 16 : 10
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 2
                            Text {
                                textFormat: Text.PlainText
                                text: "FINISH GAMING SETUP"
                                color: Theme.accent
                                font.family: Theme.fontFamily
                                font.pixelSize: (root.couchMode ? 16 : UiMetrics.label) * root.panelScale
                                font.bold: true
                            }
                            Text {
                                textFormat: Text.PlainText
                                Layout.fillWidth: true
                                wrapMode: Text.Wrap
                                text: "Set up Game Mode shortcuts, the controller Home button, Highlights, and gaming tools."
                                color: Theme.foreground
                                font.family: Theme.fontFamily
                                font.pixelSize: UiMetrics.supporting * root.panelScale
                            }
                        }
                        GlassButton {
                            id: homeOpenGamingSetupButton
                            objectName: "homeOpenGamingSetupButton"
                            compact: true
                            primary: true
                            text: "SET UP GAMING"
                            onClicked: if (GamingSetup) GamingSetup.openPanel()
                        }
                        GlassButton {
                            objectName: "homeDismissGamingSetupButton"
                            compact: true
                            text: "DISMISS"
                            onClicked: if (GamingSetup) GamingSetup.dismissBanner()
                        }
                    }
                }
                Rectangle {
                    objectName: "homeNowPlayingSection"
                    Layout.fillWidth: true
                    visible: root.nowPlaying.length > 0
                    Layout.preferredHeight: nowPlayingColumn.implicitHeight + (root.couchMode ? 40 : 28)
                    radius: root.couchMode ? 16 : 10
                    color: Qt.alpha(Theme.accent, 0.10)
                    border.color: Qt.alpha(Theme.accent, root.couchMode ? 0.5 : 0.35)
                    border.width: root.couchMode ? 2 : 1
                    ColumnLayout {
                        id: nowPlayingColumn
                        anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top
                        anchors.margins: root.couchMode ? 20 : 14
                        spacing: root.couchMode ? 14 : 10
                        Text {
                            text: "NOW PLAYING"
                            color: Theme.accent
                            font.family: Theme.fontFamily
                            font.pixelSize: (root.couchMode ? 16 : UiMetrics.label) * root.panelScale
                            font.bold: root.couchMode
                            font.letterSpacing: root.couchMode ? 1.5 : 0
                        }
                        Repeater {
                            id: nowPlayingList
                            objectName: "homeNowPlayingList"
                            model: root.nowPlaying
                            // The model is replaced whenever a running session's
                            // elapsed time advances, which recreates these delegates.
                            // Focus is put back on the same game once they exist again,
                            // so a controller does not lose its place mid-session.
                            onModelChanged: {
                                root.dropStaleStopQuestion()
                                Qt.callLater(root.restoreNowPlayingFocus)
                            }
                            RowLayout {
                                id: nowPlayingRow
                                required property var modelData
                                required property int index
                                Layout.fillWidth: true
                                spacing: root.couchMode ? 18 : 10
                                // The row exposes its stop control so navigation can
                                // reach it without searching the whole scene.
                                readonly property Item stopControl: nowPlayingStop
                                ColumnLayout {
                                    Layout.fillWidth: true
                                    spacing: root.couchMode ? 4 : 2
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: modelData.name || "Running game"
                                        color: Theme.brightForeground
                                        font.family: Theme.fontFamily
                                        font.bold: true
                                        font.pixelSize: (root.couchMode ? 24 : 14) * root.panelScale
                                        elide: Text.ElideRight
                                    }
                                    Text {
                                        textFormat: Text.PlainText
                                        Layout.fillWidth: true
                                        text: (modelData.source ? modelData.source + " · " : "")
                                              + root.elapsedText(modelData.elapsedSeconds)
                                              + (modelData.stopping ? " · closing" : "")
                                              + (modelData.fromWindowTitle === true ? " · from window title" : "")
                                        color: Theme.mutedText
                                        font.family: Theme.fontFamily
                                        font.pixelSize: (root.couchMode ? 17 : UiMetrics.supporting) * root.panelScale
                                        elide: Text.ElideRight
                                    }
                                }
                                GlassButton {
                                    id: nowPlayingStop
                                    objectName: "nowPlayingStop_" + modelData.pid
                                    compact: !root.couchMode
                                    // A couch player confirms with A, so the control the
                                    // controller lands on has to be the stop itself.
                                    displayScale: root.couchMode ? Math.max(1.25, root.panelScale) : 1
                                    // A session recorded from a window title has no verified
                                    // process identity, so it is listed without a stop control
                                    // rather than offering to signal a process we cannot prove.
                                    visible: modelData.stoppable !== false
                                    text: modelData.forceReady ? "FORCE STOP" : modelData.stopping ? "STOPPING…" : "STOP"
                                    enabled: !modelData.stopping || modelData.forceReady
                                    Accessible.name: text + " " + (modelData.name || "")
                                    Accessible.description: modelData.stopping && !modelData.forceReady
                                                            ? "Waiting for the game to close"
                                                            : ""
                                    onActiveFocusChanged: {
                                        if (activeFocus) {
                                            root.nowPlayingLeftPanel = false
                                            root.focusedNowPlayingKey = root.nowPlayingKeyAt(index)
                                        }
                                    }
                                    onClicked: root.requestStop(modelData)
                                }
                            }
                        }
                        Text {
                            objectName: "nowPlayingHint"
                            textFormat: Text.PlainText
                            Layout.fillWidth: true
                            visible: root.couchMode && nowPlayingStops.length > 0
                            // The button is drawn as the pad's own glyph everywhere else
                            // in Couch Mode, so naming a letter here would tell a
                            // PlayStation player to press a button they do not have.
                            text: nowPlayingStops.length > 1
                                  ? "Choose a game with up and down, then press "
                                    + Controller.primaryGlyph + " to stop it."
                                  : "Press " + Controller.primaryGlyph + " to stop this game."
                            color: Theme.mutedText
                            font.family: Theme.fontFamily
                            font.pixelSize: (root.couchMode ? 15 : UiMetrics.supporting) * root.panelScale
                            wrapMode: Text.Wrap
                        }
                    }
                }
                Rectangle {
                    objectName: "homeFeaturedSection"
                    Layout.fillWidth: true
                    Layout.preferredHeight: featureRow.implicitHeight + 32
                    visible: Home.recent.length > 0
                    radius: 10
                    gradient: Gradient { orientation: Gradient.Horizontal; GradientStop { position: 0; color: Qt.alpha(root.featured.accentStart || Theme.accent, 0.24) } GradientStop { position: 1; color: Theme.background } }
                    border.color: Qt.alpha(Theme.foreground, 0.14)
                    RowLayout {
                        id: featureRow
                        anchors.left: parent.left; anchors.right: parent.right; anchors.top: parent.top; anchors.margins: 16
                        spacing: content.width < 650 ? 16 : 28
                        Rectangle {
                            Layout.preferredWidth: content.width < 650 ? 105 : 154 * root.scaleFactor
                            Layout.preferredHeight: width * 1.5
                            color: root.featured.accentStart || Theme.background
                            Text { textFormat: Text.PlainText; anchors.centerIn: parent; text: (root.featured.title || "?").substring(0, 1); font.family: Theme.fontFamily; font.pixelSize: 48; color: Theme.brightForeground; visible: !featuredCover.ready }
                            CoverArtwork { id: featuredCover; anchors.fill: parent; source: root.featured.coverPath || "" }
                        }
                        ColumnLayout {
                            Layout.fillWidth: true; spacing: 12
                            Text { text: "JUMP BACK IN"; color: Theme.accent; font.family: Theme.fontFamily; font.pixelSize: UiMetrics.label * root.scaleFactor }
                            Text { textFormat: Text.PlainText; Layout.fillWidth: true; text: root.featured.title || ""; color: Theme.brightForeground; font.family: Theme.fontFamily; font.bold: true; font.pixelSize: (content.width < 650 ? 22 : 32) * root.scaleFactor; wrapMode: Text.Wrap; maximumLineCount: 3; elide: Text.ElideRight }
                            Text { textFormat: Text.PlainText; Layout.fillWidth: true; text: root.gameCaption(root.featured); color: Theme.mutedText; font.family: Theme.fontFamily; wrapMode: Text.Wrap; font.pixelSize: UiMetrics.body * root.scaleFactor }
                            Text { textFormat: Text.PlainText; visible: root.featured.lastPlayed > 0; text: root.featured.lastPlayed > 0 ? "Last played " + UserDates.format(new Date(root.featured.lastPlayed * 1000), "day") : ""; color: Theme.mutedText; font.family: Theme.fontFamily; font.pixelSize: UiMetrics.body * root.scaleFactor }
                            Flow {
                                id: featuredActions
                                Layout.fillWidth: true; Layout.preferredHeight: implicitHeight; spacing: 8
                                GlassButton {
                                    id: featuredPlay
                                    property string homeIdentity: root.focusKey(root.featured)
                                    objectName: "homeFeaturedPlay"
                                    text: root.launchBusy ? root.launchBusyText : "PLAY"
                                    primary: true
                                    enabled: !!root.featured.available
                                    Accessible.description: root.launchBusy ? "Launch request in progress" : ""
                                    onActiveFocusChanged: if (activeFocus) {
                                        root.focusedIdentity = root.focusKey(root.featured)
                                        root.focusedAction = "play"
                                    }
                                    onClicked: if (!root.launchBusy) root.playRequested(root.featured)
                                }
                                GlassButton {
                                    id: featuredOpen
                                    property string homeIdentity: root.focusKey(root.featured)
                                    objectName: "homeFeaturedOpen"
                                    text: "DETAILS"
                                    onActiveFocusChanged: if (activeFocus) {
                                        root.focusedIdentity = root.focusKey(root.featured)
                                        root.focusedAction = "details"
                                    }
                                    onClicked: root.openGame(root.featured, "details")
                                }
                                GlassButton { text: "+ UP NEXT"; onClicked: root.queueAction(root.featured, "add") }
                            }
                        }
                        Rectangle { visible: content.width > 1000 && !!root.nextGame.identity; Layout.preferredWidth: 1; Layout.preferredHeight: 160; color: Qt.alpha(Theme.foreground, 0.15) }
                        ColumnLayout {
                            visible: content.width > 1000 && !!root.nextGame.identity
                            Layout.preferredWidth: 280 * root.scaleFactor
                            Layout.maximumWidth: 280 * root.scaleFactor
                            spacing: 12
                            Text { textFormat: Text.PlainText; text: Home.queue.length ? "NEXT IN YOUR QUEUE" : "ON YOUR RADAR"; color: Theme.accent; font.family: Theme.fontFamily; font.pixelSize: UiMetrics.label * root.scaleFactor }
                            Text { textFormat: Text.PlainText; Layout.fillWidth: true; text: root.nextGame.title || ""; color: Theme.brightForeground; font.family: Theme.fontFamily; font.pixelSize: 22 * root.scaleFactor; font.bold: true; maximumLineCount: 2; wrapMode: Text.Wrap; elide: Text.ElideRight }
                            Text { textFormat: Text.PlainText; Layout.fillWidth: true; text: Home.queue.length ? "Picked by you. Ready when you are." : root.nextGame.suggestionReason || ""; color: Theme.mutedText; font.family: Theme.fontFamily; wrapMode: Text.Wrap; font.pixelSize: UiMetrics.body * root.scaleFactor }
                            GlassButton { text: "EXPLORE GAME"; onClicked: root.openGame(root.nextGame) }
                        }
                    }
                }
                SectionTitle { title: "Set up your library"; visible: Home.gameCount === 0 }
                Text { Layout.fillWidth: true; visible: Home.gameCount === 0; text: "Your Home starts with your games. Omakade finds them in your launchers, emulators and ROM folders. Choose your sources, then play something to make this space yours."; color: Theme.mutedText; font.family: Theme.fontFamily; wrapMode: Text.Wrap; font.pixelSize: UiMetrics.body * root.scaleFactor }
                Flow {
                    Layout.fillWidth: true; Layout.preferredHeight: implicitHeight; spacing: 8
                    visible: Home.gameCount === 0
                    GlassButton { id: setupSources; objectName: "homeSetupSources"; text: "SET UP SOURCES"; primary: true; onClicked: root.sourcesRequested() }
                    GlassButton { objectName: "homeReadGuide"; text: "READ THE GUIDE"; onClicked: root.guideRequested() }
                }
                SectionTitle { title: "Continue playing"; caption: "Recently played"; actionText: "VIEW ALL"; onActionRequested: root.browseRequested("recent", ""); visible: Home.recent.length > 1 }
                GameShelf {
                    id: recentTiles
                    objectName: "homeRecentShelf"
                    games: Home.recent.slice(1, 7)
                    nextShelf: queueTiles
                    visible: games.length > 0
                }
                ShelfPager { shelf: recentTiles }
                SectionTitle { title: "Up next"; caption: Home.queue.length ? Home.queue.length + " in your queue" : "Your own shortlist" }
                Text { Layout.fillWidth: true; visible: !Home.queue.length; text: "Something catch your eye? Add it to Up next and keep your next session ready."; color: Theme.mutedText; font.family: Theme.fontFamily; wrapMode: Text.Wrap; font.pixelSize: UiMetrics.body * root.scaleFactor }
                GameShelf {
                    id: queueTiles
                    objectName: "homeQueueShelf"
                    games: Home.queue
                    queued: true
                    nextShelf: suggestionTiles
                    visible: games.length > 0
                }
                ShelfPager { shelf: queueTiles }
                SectionTitle { title: "Find your next game"; caption: "From your library"; visible: Home.suggestions.length > 0 }
                GameShelf {
                    id: suggestionTiles
                    objectName: "homeSuggestionShelf"
                    games: Home.suggestions
                    suggested: true
                    visible: games.length > 0
                }
                ShelfPager { shelf: suggestionTiles }
                SectionTitle { title: "Quick access"; caption: "" }
                Flow {
                    Layout.fillWidth: true; Layout.preferredHeight: implicitHeight; spacing: 8
                    GlassButton { id: browseAll; objectName: "homeBrowseAll"; text: "ALL GAMES"; onClicked: root.browseRequested("all", "") }
                    GlassButton { text: "FAVORITES"; onClicked: root.browseRequested("favorites", "") }
                    GlassButton { text: "BACKLOG"; onClicked: root.browseRequested("backlog", "") }
                    Repeater {
                        model: root.allPlaces ? Home.shortcuts : Home.shortcuts.slice(0, 5)
                        GlassButton {
                            required property var modelData
                            text: modelData.title + " · " + modelData.count
                            maximumLabelWidth: Math.min(220, content.width - 40)
                            onClicked: root.browseRequested(modelData.kind, modelData.value)
                        }
                    }
                    Repeater {
                        model: root.allPlaces ? Library.savedFilters : Library.savedFilters.slice(0, 3)
                        GlassButton {
                            required property var modelData
                            text: modelData.name
                            Accessible.name: "Saved view: " + modelData.name
                            maximumLabelWidth: Math.min(220, content.width - 40)
                            onClicked: root.browseRequested("saved", modelData.id)
                        }
                    }
                    GlassButton { visible: Home.shortcuts.length > 5 || Library.savedFilters.length > 3; text: root.allPlaces ? "FEWER PLACES" : "ALL PLACES"; onClicked: root.allPlaces = !root.allPlaces }
                }
            }
        }
    }
    ActionMenu {
        id: queueMenu
        objectName: "homeQueueMenu"
        host: root.Window.window
        anchorItem: gameModeHeader.libraryButton
        title: root.menuGame.title || "UP NEXT"
        MenuAction { Layout.fillWidth: true; text: "MOVE EARLIER"; enabled: Home.queue.findIndex(game => game.queueKey === root.menuGame.queueKey) > 0; onClicked: queueMenu.invoke(function() { root.queueAction(root.menuGame, "up") }) }
        MenuAction { Layout.fillWidth: true; text: "MOVE LATER"; enabled: Home.queue.findIndex(game => game.queueKey === root.menuGame.queueKey) < Home.queue.length - 1; onClicked: queueMenu.invoke(function() { root.queueAction(root.menuGame, "down") }) }
        MenuAction { Layout.fillWidth: true; text: "REMOVE"; onClicked: queueMenu.invoke(function() { root.queueAction(root.menuGame, "remove") }) }
    }
    // The running game's row is rebuilt every second, so the question is anchored to
    // nothing and puts focus back by the game's identity when it closes.
    Item { id: stopConfirmAnchor; visible: false }
    ActionMenu {
        id: stopConfirm
        objectName: "homeStopConfirm"
        property var game: ({})
        readonly property real textScale: root.couchMode ? Math.max(1, Math.min(2, root.height / 900)) : 1
        host: root.Window.window
        anchorItem: stopConfirmAnchor
        title: "STOP GAME"
        fixedHeader: true
        showHeaderCloseButton: false
        showCloseButton: false
        headerTextScale: textScale
        preferredWidth: 420
        // The answer that changes nothing.
        initialFocus: stopConfirmKeep
        onClosed: {
            const key = stopConfirm.game.key || ""
            const host = stopConfirm.host
            Qt.callLater(function() {
                // A menu that opened over the question, such as the Game Mode controls,
                // closed it and keeps focus.
                const current = host ? host.activeActionMenu : null
                if (current && current !== stopConfirm && current.opened) return
                root.focusNowPlayingKey(key)
            })
        }
        Text {
            objectName: "homeStopConfirmText"
            textFormat: Text.PlainText
            Layout.fillWidth: true
            wrapMode: Text.Wrap
            text: "Stop " + (stopConfirm.game.name || "this game") + "? Anything it has not saved is lost."
            color: Theme.foreground
            font.family: Theme.fontFamily
            font.pixelSize: UiMetrics.body * stopConfirm.textScale
        }
        MenuAction {
            id: stopConfirmKeep
            objectName: "homeStopConfirmKeep"
            text: "KEEP PLAYING"
            onClicked: stopConfirm.close()
        }
        MenuAction {
            id: stopConfirmStop
            objectName: "homeStopConfirmStop"
            text: "STOP GAME"
            onClicked: {
                const game = stopConfirm.game
                stopConfirm.close()
                root.stopRunningGame(game)
            }
        }
    }
}
