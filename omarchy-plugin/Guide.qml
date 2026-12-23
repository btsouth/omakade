import QtQuick
import QtQuick.Window
import Quickshell
import Quickshell.Hyprland
import Quickshell.Io
import Quickshell.Wayland
import qs.Commons
import qs.Commons as Commons
import qs.Ui
import "components"
import "GuideProtocol.js" as Protocol
import "GuideFocus.js" as Focus
import "Legibility.js" as Legibility

// The in-game guide: one panel at the right edge over the paused game, built
// from Omarchy's kit. The status and the game, Resume, capture, sound,
// performance, then Quit (components/GuideCard.qml).
// Input arrives as actions (up, down, left, right, a, b, y, guide) from the
// keyboard or, for controllers, from Omakade's service over the guide socket;
// input() maps them to cursor moves and to actions.
Item {
  id: root

  property bool opened: false
  // The surface has its real size and the card is on screen.
  property bool presented: false
  property bool fixtureMode: false
  // A preview's own pad family, which wins over the fixture's.
  property string fixturePad: ""
  property string outputName: ""
  property var backend: null
  property var backendQueue: []
  property var model: ({})
  property string family: "keyboard"
  property string cursor: ""
  // "main", "confirm" (quit question), "achievements", or "system".
  property string view: "main"
  readonly property bool onMain: root.view === "main" || root.view === "confirm"
  readonly property bool confirming: root.view === "confirm"
  property int confirmChoice: 0
  property int achievementsIndex: 0
  property string systemCursor: ""
  property string askCursor: "input"
  property bool askTyping: false
  property string pendingAskQuestion: ""
  signal askScrollRequested(int delta)
  signal askActionTriggered(string key)
  signal askFocusInputRequested(string initialText)
  signal askExitTypingRequested()
  function focusKeys() { keys.forceActiveFocus() }
  // Quit was confirmed and Omakade is waiting for the game to exit.
  property bool quitting: false
  // A second B straight after backing out of a view must not also close.
  property double backAt: 0
  // The card steps aside while a screenshot is taken.
  property bool capturing: false
  property string captureKind: ""
  property bool hiddenFrame: false
  property bool captureDelayPassed: false
  property date now: new Date()
  // Couch scale from the payload (`scale`, set by Omakade in couch mode): one
  // multiplier on every size and gap of the card. 1 is exactly the Omarchy
  // menu. `zoom` is what is drawn: the requested scale, lowered in integer
  // twentieths only as far as the card needs to fit the screen without scrolling.
  property real couchScale: 1
  property int zoomSteps: 20
  readonly property real zoom: root.zoomSteps / 20
  // Lowest step count that overflowed during the current fit pass; capping below
  // it keeps rounding or line-wrap jumps from bouncing zoom back up in a loop.
  property int fitMaxSteps: 20
  function sized(v) { return v > 0 ? Math.max(1, Math.round(v * root.zoom)) : 0 }

  readonly property var game: root.model.game || null
  readonly property bool forceReady: !!(root.game && root.game.forceReady)
  readonly property var performance: root.model.performance || ({})
  readonly property var stats: root.fixtureMode ? (root.model.stats || {}) : capture.status
  readonly property var recording: root.fixtureMode ? ((root.model.capture || {}).recording || null) : capture.recording
  readonly property var replay: root.fixtureMode ? ((root.model.capture || {}).replay || null) : capture.replay
  // Omakade's own replay buffer for this game: {seconds, saving, saved, failed, error}. It
  // takes the place of any outside buffer's tile.
  readonly property var highlights: root.model.highlights || null
  // Ask AI helper status from AskService: {agent, state, mode, text, started, at, lookup, shots}.
  readonly property var ask: root.model.ask || null
  readonly property bool showAsk: !!root.game && !!root.ask && !!root.ask.agent
  readonly property bool asking: root.showAsk && root.ask.state === "thinking"
  readonly property bool showLookup: root.showAsk && !root.asking && !!root.ask.lookup
  readonly property bool askHasThread: root.showAsk && (
    (root.ask.turns && root.ask.turns.length > 0) ||
    root.ask.state === "answer" || root.ask.state === "failed" || root.asking)
  readonly property string askAge: {
    if (!root.showAsk || !root.ask.at) return ""
    var secs = Math.max(0, Math.floor(root.now.getTime() / 1000 - Number(root.ask.at)))
    return secs < 60 ? "just now" : Math.floor(secs / 60) + "m ago"
  }
  readonly property var achievementsData: (root.game && root.game.achievements) || null
  readonly property int achievementsTotal: root.achievementsData ? Number(root.achievementsData.total || 0) : 0
  readonly property int achievementsUnlocked: root.achievementsData ? Number(root.achievementsData.unlocked || 0) : 0
  readonly property bool showAchievements: !!root.game && root.achievementsTotal > 0
  readonly property bool showNotes: !!root.game && !!root.game.note && String(root.game.note).trim().length > 0
  signal notesScrollRequested(int delta)
  readonly property var system: root.fixtureMode ? (root.model.system || ({})) : liveSystem.status
  readonly property var systemRows: [].concat(
    root.system.powerAvailable ? ["power"] : [],
    root.system.nightLightAvailable ? ["nightlight"] : [],
    root.system.brightnessAvailable ? ["brightness"] : [],
    (root.game && root.game.canPause === true) ? ["pause"] : []
  )
  readonly property bool showSystem: root.systemRows.length > 0
  // "saved" or "failed" for a moment after a clip from this card finishes.
  property string clipOutcome: ""
  property int clipsSeen: -1
  property int clipFailuresSeen: -1
  readonly property bool volumeAvailable: root.fixtureMode ? (root.model.audio || {}).volume !== undefined : audio.available
  readonly property real volume: root.fixtureMode ? Number((root.model.audio || {}).volume || 0) : audio.volume
  readonly property bool muted: root.fixtureMode ? !!(root.model.audio || {}).muted : audio.muted
  readonly property var outputs: root.fixtureMode ? ((root.model.audio || {}).outputs || []) : audio.outputs
  readonly property var currentOutput: root.outputs.filter(function(o) { return o.current })[0] || root.outputs[0] || null
  readonly property var padLevels: root.fixtureMode ? (root.model.pads || []) : pads.levels

  // The card's controls as rows of keys, top to bottom (GuideFocus.js):
  // Resume, Desktop and the RetroArch menu, the capture tiles, volume, sound
  // output, then Quit. Every control shown takes the cursor; `rows` is all of
  // them.
  readonly property bool showDesktop: !!root.game && !!root.model.desktop
  // RetroArch's menu has no tile: Omakade gives it a controller combo, shown as a hint.
  readonly property bool showRetroarch: false
  readonly property string retroarchCombo: root.game && typeof root.game.retroarchMenu === "string"
                                           ? root.game.retroarchMenu : ""
  readonly property var grid: Focus.grid({game: !!root.game, replay: !!root.replay || !!root.highlights,
                                          desktop: root.showDesktop, retroarch: root.showRetroarch,
                                          ask: root.showAsk, lookup: root.showLookup,
                                          achievements: root.showAchievements, notes: root.showNotes,
                                          system: root.showSystem,
                                          volume: root.volumeAvailable, outputs: root.outputs.length})
  readonly property var rows: [].concat.apply([], root.grid)
  // Where across the card the cursor is (0..1), kept through one-item rows.
  property real focusAnchor: Focus.homeAnchor
  // The panel's width in Omarchy units at scale 1.
  readonly property int cardWidth: 480
  readonly property bool threeTiles: !!root.replay || !!root.highlights
  readonly property int replaySeconds: (root.highlights && root.highlights.seconds) || (root.replay && root.replay.seconds) || 30

  // ------------------------------------------------------------ colours and type

  readonly property string fontFamily: Style.font.menuFamily
  readonly property color text: Commons.Color.menu.text
  readonly property color background: Commons.Color.menu.background
  // The menu's colours, held to the release bar: 4.5:1 for text and 3:1 for
  // the focus edge and the recording mark, over a dark and a light frame.
  // Secondary text is Omarchy's 0.52, raised only where a theme needs it.
  readonly property var cardGrounds: Legibility.grounds(Commons.Color.menu.background)
  readonly property color quiet: root.solid(Legibility.fade(root.text, root.background, root.cardGrounds, 0.52, 4.6))
  // Second-rank text (the pad, times, the output, small figures): between
  // the text colour and quiet.
  readonly property color dim: root.solid(Legibility.fade(root.text, root.background, root.cardGrounds, 0.75, 4.6))
  // The theme's selected colour: the PAUSED mark, the volume level and the
  // focus ring. A grey one (Solitude's accent) reads as dimmed, not chosen;
  // there it takes the text colour.
  readonly property color selectedTone: Commons.Color.menu.selectedText.hslSaturation < 0.15 ? root.text : Commons.Color.menu.selectedText
  // Each is held legible on the card and on its own tint (the PAUSED and REC
  // marks, a focused control, the quit question).
  readonly property color accentInk: root.solid(Legibility.legibleInk(root.selectedTone, root.text,
    Legibility.grounds(Util.alpha(root.selectedTone, 0.14), root.cardGrounds).concat(root.cardGrounds), 4.6))
  readonly property color urgentInk: root.solid(Legibility.legibleInk(Commons.Color.urgent, root.text,
    Legibility.grounds(Util.alpha(Commons.Color.urgent, 0.14), root.cardGrounds).concat(root.cardGrounds), 4.6))
  // Resting controls: a faint fill and edge in the text colour.
  readonly property color fill: Util.alpha(root.text, Style.normalFillAlpha)
  readonly property color edge: Util.alpha(root.text, 0.14)
  // The performance boxes sit a step below the card: a shade darker on a
  // dark card, a touch on a light one. A black card has no darker step, so
  // there they take a faint fill instead.
  readonly property real cardLightness: Commons.Color.menu.background.hslLightness
  readonly property color well: root.cardLightness < 0.08 ? Util.alpha(root.text, 0.06)
    : Util.alpha(Qt.darker(root.solid(Commons.Color.menu.background), root.cardLightness > 0.5 ? 1.06 : 1.35), 0.9)

  function solid(c) { return Qt.rgba(c.r, c.g, c.b, 1) }

  // Material Design glyphs from the Nerd Font: one set, one weight.
  readonly property var icons: ({
    resume: "\u{f040a}", pause: "\u{f03e4}", desktop: "\u{f0379}", retroarch: "\u{f035c}",
    screenshot: "\u{f0d5d}", record: "\u{f043e}", stop: "\u{f0666}", replay: "\u{f02da}",
    ask: "\u{f02d6}", lookup: "\u{f0349}", achievements: "\u{f0538}", notes: "\u{f039a}", system: "\u{f0493}",
    power: "\u{f0210}", nightlight: "\u{f0594}", brightness: "\u{f00e0}",
    volume: "\u{f057e}", volumeOff: "\u{f0581}", speaker: "\u{f04c3}", headphones: "\u{f02cb}",
    chevron: "\u{f0142}", quit: "\u{f0425}", gamepad: "\u{f0297}", keyboard: "\u{f030c}"
  })

  // The performance readings, one box each; missing ones are left out.
  function known(v) { return v !== undefined && v !== null && isFinite(Number(v)) }
  function loadReadout(label, load, temp) {
    if (!root.known(load) && !root.known(temp)) return null
    if (!root.known(load)) return {label: label, value: Math.round(temp) + "°C", unit: ""}
    return {label: label, value: Math.round(load) + "%", unit: root.known(temp) ? Math.round(temp) + "°C" : ""}
  }
  readonly property var readouts: [
    root.known(root.performance.fps) ? {label: "FPS", value: String(Math.round(root.performance.fps)), unit: ""} : null,
    root.known(root.performance.frametime) ? {label: "FRAME", value: Number(root.performance.frametime).toFixed(1), unit: "ms"} : null,
    root.loadReadout("CPU", root.stats.cpu, root.stats.cpuTemp),
    root.loadReadout("GPU", root.stats.gpu, root.stats.gpuTemp)
  ].filter(function(r) { return r !== null })

  // ------------------------------------------------------------ backend socket

  Socket {
    id: service
    parser: SplitParser {
      onRead: function(line) {
        try {
          var m = JSON.parse(line)
          if (m.type === "input") {
            root.input(m.action)
            root.notify("input-ack", {receivedNs: m.receivedNs, cursor: root.cursor})
          } else if (m.type === "update") root.update(JSON.stringify(m.payload))
          else if (m.type === "toast") root.notice(m.title || "", m.detail || "")
        } catch (e) { console.warn("omakade.guide: socket message:", e) }
      }
    }
    path: root.backend ? root.backend.socket : ""
    connected: !!root.backend
    onConnectedChanged: {
      if (connected) {
        root.backendQueue.forEach(function(message) { service.write(message) })
        service.flush()
        root.backendQueue = []
      } else if (root.backend) {
        root.backend = null
        root.backendQueue = []
        root.model = ({})
        if (root.opened) root.close()
      }
    }
  }

  function notify(name, value) {
    if (!root.backend) return
    var message = JSON.stringify({version: 1, token: root.backend.token, action: name, value: value}) + "\n"
    if (service.connected) { service.write(message); service.flush() }
    else root.backendQueue.push(message)
  }

  // Omakade's messages for the player go to Omarchy's notifications.
  function notice(title, detail) {
    if (!title) return
    Quickshell.execDetached(["omarchy-notification-send", title].concat(detail ? [detail] : []))
  }

  function update(json) {
    var p = Protocol.update(json, root.model)
    if (!p) return "invalid"
    if (root.backend && p.backend && root.backend.token !== p.backend.token) return "stale"
    root.fixtureMode = false
    fixtureFile.path = ""
    root.model = p.data
    root.family = p.pad
    root.outputName = p.output
    if (p.scale !== undefined) root.setCouchScale(p.scale)
    return "ok"
  }

  // Ready means seen and usable: the surface has its real size and the card
  // has finished fading in.
  function ready() {
    return root.presented && root.overlayWidth > 1 && root.overlayHeight > 1 && card.opacity === 1 && !fadeIn.running ? "ready" : "waiting"
  }

  function state(unused) {
    return JSON.stringify({scale: root.couchScale, zoom: root.zoom, opened: root.opened, opening: root.opened && !root.presented, presented: root.presented, ready: root.ready(),
      token: root.backend ? root.backend.token : "", socket: root.backend ? root.backend.socket : "",
      output: root.overlay && root.overlay.screen ? root.overlay.screen.name : "", surface: [root.overlayWidth, root.overlayHeight],
      cursor: root.cursor, rows: root.rows, view: root.view, confirming: root.confirming, confirmChoice: root.confirmChoice, pad: root.family, data: root.model,
      geometry: root.geometry(), palette: {text: String(Commons.Color.menu.text), quiet: String(root.quiet), dim: String(root.dim),
        background: String(Commons.Color.menu.background), border: String(Commons.Color.menu.border),
        accent: String(root.selectedTone), urgent: String(Commons.Color.urgent),
        accentInk: String(root.accentInk), urgentInk: String(root.urgentInk)}})
  }

  // Where the card and its rows are on the surface, for layout checks.
  function geometry() {
    var box = function(item) {
      if (!item || !item.visible) return null
      var p = item.mapToItem(surface, 0, 0)
      return [p.x, p.y, item.width, item.height]
    }
    var rowBoxes = {}, iconBoxes = {}, truncated = []
    Object.keys(root.controls).forEach(function(key) {
      var item = root.controls[key]
      if (!item || !item.visible) return
      rowBoxes[key] = box(item)
      iconBoxes[key] = box(item.iconItem)
      if (item.truncated) truncated.push(item.label || key)
    })
    if (content.titleTruncated) truncated.push("title")
    return {card: box(card), rows: rowBoxes, icons: iconBoxes,
      fits: root.cardFits(),
      truncated: truncated, readouts: content.readoutCount, lastAct: root.lastAct}
  }

  // The card's controls by key, as they register themselves (Focusable.qml).
  property var controls: ({})
  function register(key, item) { root.controls[key] = item }
  function unregister(key, item) { if (root.controls[key] === item) delete root.controls[key] }

  // ------------------------------------------------------------ lifecycle

  function open(payloadJson) {
    var p = {}
    try { p = JSON.parse(payloadJson || "{}") || {} } catch (e) { p = {} }
    if (p.version !== undefined) {
      if (!Protocol.parse(payloadJson)) { console.warn("omakade.guide: invalid payload"); return }
      root.backend = p.backend || null
      root.update(payloadJson)
    } else if (p.fixture) {
      root.backend = null
      root.fixtureMode = true
      root.fixturePad = p.pad || ""
      fixtureFile.path = ""
      fixtureFile.path = p.fixture
    } else if (!root.opened) {
      root.backend = null
      root.fixtureMode = false
      root.model = ({})
      root.outputName = ""
      root.family = "keyboard"
    }
    if (p.pad) root.family = p.pad
    if (p.version === undefined) root.setCouchScale(p.scale)
    if (root.opened) return
    root.now = new Date()
    root.cursor = Focus.home(root.grid)
    root.focusAnchor = Focus.homeAnchor
    root.view = p.confirm ? "confirm" : "main"
    root.confirmChoice = 0
    root.achievementsIndex = 0
    root.systemCursor = root.systemRows.length > 0 ? root.systemRows[0] : ""
    root.askCursor = root.family === "keyboard" ? "input" : "newshot"
    root.askTyping = false
    root.pendingAskQuestion = ""
    root.quitting = false
    root.capturing = false
    root.lastAct = ""
    root.backAt = 0
    focusPrimeTimer.stop()
    root.focusPrimed = false
    pointerGate.reset()
    root.resetFitZoom()
    root.placeSurface()
    root.opened = true
    root.sizeAttempts = 0
    root.showSurface()
  }

  function close() {
    var was = root.opened
    root.opened = false
    root.presented = false
    root.view = "main"
    root.askTyping = false
    root.pendingAskQuestion = ""
    root.quitting = false
    root.capturing = false
    root.captureKind = ""
    shutter.stop()
    focusPrimeTimer.stop()
    root.focusPrimed = false
    root.surfaceShown = false
    card.opacity = 0
    fadeIn.stop()
    if (was) root.notify("closed", null)
  }

  function cardMetrics() {
    var availH = root.overlayHeight - Style.gapsOut * 2
    var availW = root.overlayWidth - Style.gapsOut * 2
    var neededH = card.contentTopInset + content.implicitHeight + card.contentBottomInset
    var neededW = root.sized(Style.space(root.cardWidth))
    return {availH: availH, availW: availW, neededH: neededH, neededW: neededW}
  }

  function cardFits() {
    if (root.overlayHeight <= 1 || root.overlayWidth <= 1) return false
    var m = root.cardMetrics()
    return m.neededH <= m.availH && m.neededW <= m.availW
      && card.y >= 0 && card.y + card.height <= root.overlayHeight
  }

  Timer {
    id: fitTimer
    interval: 40
    repeat: false
    onTriggered: root.fitZoom()
  }

  function resetFitZoom() {
    var target = Math.max(10, Math.round(root.couchScale * 20))
    root.fitMaxSteps = target
    root.zoomSteps = target
    fitTimer.restart()
  }

  function setCouchScale(value) {
    var n = Number(value)
    var clamped = isFinite(n) && n > 0 ? Math.max(1, Math.min(3, n)) : 1
    if (Math.abs(clamped - root.couchScale) < 0.001) return
    root.couchScale = clamped
    root.resetFitZoom()
  }

  // Lower the zoom in integer twentieths until the card fits. Within a single
  // open, live updates stay at the settled zoom instead of jumping up and down;
  // fresh opens, leaving confirm, scale changes and surface resizes reset it.
  function fitZoom() {
    if (root.overlayHeight <= 1 || root.overlayWidth <= 1) return
    var m = root.cardMetrics()
    if (m.neededH <= m.availH && m.neededW <= m.availW) return
    if (root.zoomSteps <= 10) return
    var cap = root.zoomSteps - 1
    if (cap < root.fitMaxSteps) root.fitMaxSteps = cap
    var roomH = m.neededH > 0 ? m.availH / (m.neededH / root.zoom) : root.couchScale
    var roomW = m.neededW > 0 ? m.availW / (m.neededW / root.zoom) : root.couchScale
    var est = Math.floor(Math.min(roomH, roomW) * 20)
    var next = Math.max(10, Math.min(root.fitMaxSteps, est))
    if (next < root.zoomSteps) {
      root.zoomSteps = next
      // Wait one frame so nested Columns/Rows polish their implicitHeight before re-checking.
      fitTimer.restart()
    }
  }

  // The output the guide is on: the game's, as the payload names it, else the
  // one the overlay landed on, else the focused one.
  function gameScreen() {
    var named = root.namedScreen()
    if (named) return named
    if (root.overlay && root.overlay.targetScreen) return root.overlay.targetScreen
    var monitor = Hyprland.focusedMonitor
    var name = monitor ? String(monitor.name || "") : ""
    for (var i = 0; i < Quickshell.screens.length; i++)
      if (Quickshell.screens[i].name === name) return Quickshell.screens[i]
    return Quickshell.screens[0] || null
  }

  function namedScreen() {
    if (!root.outputName) return null
    for (var i = 0; i < Quickshell.screens.length; i++) {
      var screen = Quickshell.screens[i]
      if (screen.name === root.outputName && screen.width > 0 && screen.height > 0) return screen
    }
    return null
  }

  // Omarchy 4.5's OverlayWindow and the guide's own layer place the surface on
  // their writable targetScreen. From Omarchy 4.6 Hyprland places the overlay on
  // the focused output, its targetScreen is read-only and focusedScreen() is
  // gone, so the guide pins the game's output through the window's screen and
  // leaves it unset (the compositor's choice) when the payload names none.
  property bool placesByTarget: false

  function placeSurface() {
    var overlay = root.overlay
    if (!overlay) return
    if (root.placesByTarget) overlay.targetScreen = root.gameScreen()
    // Always written: the screen it reports may be where Qt left it, not the pin.
    else overlay.screen = root.namedScreen()
  }

  // The game's output was unplugged while the guide was up: unpinned, the next
  // surface goes where Hyprland puts it rather than on Qt's primary screen.
  function unpinLostScreen() {
    if (root.opened && root.overlay && !root.placesByTarget && !root.namedScreen()) root.overlay.screen = null
  }

  Connections {
    target: Quickshell
    function onScreensChanged() { root.unpinLostScreen() }
  }

  FileView {
    id: fixtureFile
    path: ""
    onLoaded: {
      if (!root.fixtureMode) return
      // "@/" in a fixture is the preview folder, where its pictures live.
      var base = String(path).replace(/\/[^\/]*\/[^\/]*$/, "/")
      try { root.model = JSON.parse(text().replace(/"@\//g, '"file://' + base)) } catch (e) { console.warn("omakade.guide: bad fixture", e) }
      root.family = root.fixturePad || root.model.pad || "keyboard"
      // A fixture stands for a fresh open: the cursor starts on the first row.
      // A fixture opens on Resume too, unless it names a control to show focused.
      root.cursor = root.rows.indexOf(root.model.cursor) >= 0 ? root.model.cursor : Focus.home(root.grid)
      root.focusAnchor = Focus.homeAnchor
      root.view = root.model.view || (root.model.confirm ? "confirm" : "main")
      root.achievementsIndex = 0
      root.systemCursor = root.systemRows.length > 0 ? root.systemRows[0] : ""
      root.resetFitZoom()
    }
  }

  // ------------------------------------------------------------ surface sizing
  //
  // Hiding parks the overlay at 1x1 asynchronously. A summon that lands before
  // that resize raced the two and could leave an open guide at 1x1, so the
  // surface is only shown again once it has parked, and an open surface that
  // still has no size is asked again.

  property bool surfaceShown: false
  property bool focusPrimed: false
  property int sizeAttempts: 0

  Timer {
    id: focusPrimeTimer
    interval: 75
    onTriggered: if (root.opened) root.focusPrimed = true
  }

  function showSurface() {
    if (!root.overlay) { root.notify("surface-failed", null); root.close(); return }
    // Newer Omarchy maps a fresh window and exposes contentReady. Older shells
    // park at 1x1, so keep their configure handoff without delaying a fresh map.
    if (root.overlay.contentReady !== undefined || (root.overlayWidth <= 1 && root.overlayHeight <= 1)) { root.surfaceShown = true; return }
    parkWait.restart()
  }

  Timer {
    id: parkWait
    interval: 150
    onTriggered: if (root.opened) root.surfaceShown = true
  }

  Connections {
    target: root.overlay
    ignoreUnknownSignals: true
    // The payload names the game's output; follow it rather than the focus.
    // Older overlays reset targetScreen to the focused output as they show.
    function onShownChanged() { if (root.overlay.shown && root.placesByTarget) root.placeSurface() }
    // Omarchy 4.6 remaps a surface whose output went away.
    function onClosed() { root.unpinLostScreen() }
    function onContentReadyChanged() { root.surfaceSized() }
    function onWidthChanged() { root.surfaceSized() }
    function onHeightChanged() { root.surfaceSized() }
  }

  function surfaceSized() {
    if (!root.overlay) return
    root.syncSize()
    var sized = root.overlayWidth > 1 && root.overlayHeight > 1 && (root.overlay.contentReady === undefined || root.overlay.contentReady)
    // Not from inside the resize itself: a show requested while the 1x1
    // configure is being applied is never answered with a full-size one.
    if (root.opened && !root.surfaceShown && !sized) { parkWait.stop(); Qt.callLater(root.showParked) }
    else if (root.opened && root.surfaceShown && sized && !root.presented) root.present()
  }

  function showParked() {
    if (root.opened && !root.surfaceShown) root.surfaceShown = true
  }

  function present() {
    root.presented = true
    sizeWatch.stop()
    keys.forceActiveFocus()
    focusPrimeTimer.restart()
    card.opacity = 0
    fadeIn.restart()
    root.notify("opened", null)
  }

  onSurfaceShownChanged: {
    if (!surfaceShown || !root.overlay) return
    root.syncSize()
    if (root.overlayWidth > 1 && root.overlayHeight > 1 && (root.overlay.contentReady === undefined || root.overlay.contentReady)) root.present()
    else sizeWatch.restart()
  }

  Timer {
    id: sizeWatch
    interval: 250
    onTriggered: {
      if (!root.opened || root.presented) return
      if (++root.sizeAttempts >= 8) {
        root.notify("surface-failed", null)
        root.close()
        return
      }
      // Omarchy 4.6 reveals a configured surface itself within 250 ms, even on
      // an output that is not focused. Remapping it would restart that wait.
      if (root.overlay.surfaceReady === true) { sizeWatch.restart(); return }
      root.surfaceShown = false
      Qt.callLater(function() { if (root.opened) root.surfaceShown = true })
    }
  }

  // ------------------------------------------------------------ navigation

  // One D-pad step over the card's grid (GuideFocus.js). False where left or
  // right belong to the control under the cursor (volume, sound output).
  function move(action) {
    var step = Focus.move(root.grid, root.cursor, action, root.focusAnchor)
    if (!step) return false
    root.cursor = step.key
    root.focusAnchor = step.anchor
    return true
  }

  function input(action) {
    if (action.charAt(0) === "{") {
      try { var event = JSON.parse(action); root.input(event.action); root.notify("input-ack", {receivedNs: event.receivedNs}); return "ok" } catch (e) { return "invalid" }
    }
    if (!root.opened) {
      if (action === "guide") root.open("{}")
      return "closed"
    }
    if (root.rows.indexOf(root.cursor) < 0) root.cursor = Focus.home(root.grid)
    pointerGate.reset()
    if (root.view === "confirm") {
      if (["up", "down", "left", "right"].indexOf(action) >= 0) root.confirmChoice = root.confirmChoice === 0 ? 1 : 0
      else if (action === "a") { if (root.confirmChoice === 0) root.cancelQuit(); else root.quitGame() }
      else if (action === "b") root.cancelQuit()
      else if (action === "guide" || action === "start") root.close()
      else if (action === "y") root.activate("screenshot")
      return "ok"
    }
    if (root.view === "achievements") {
      var count = (root.achievementsData && root.achievementsData.items) ? root.achievementsData.items.length : 0
      if (action === "up" && count > 0) root.achievementsIndex = Math.max(0, root.achievementsIndex - 1)
      else if (action === "down" && count > 0) root.achievementsIndex = Math.min(count - 1, root.achievementsIndex + 1)
      else if (action === "b") { root.cursor = "achievements"; root.back() }
      else if (action === "guide" || action === "start") root.close()
      else if (action === "y") root.activate("screenshot")
      return "ok"
    }
    if (root.view === "notes") {
      if (action === "up") root.notesScrollRequested(-1)
      else if (action === "down") root.notesScrollRequested(1)
      else if (action === "b") { root.cursor = "notes"; root.back() }
      else if (action === "guide" || action === "start") root.close()
      else if (action === "y") root.activate("screenshot")
      return "ok"
    }
    if (root.view === "ask") {
      if (root.askTyping) {
        if (action === "b") root.askExitTypingRequested()
        else if (action === "guide" || action === "start") root.close()
        return "ok"
      }
      var askActions = ["input", "newshot"]
      if (root.showLookup) askActions.push("lookup")
      var hasAnswer = false
      var turns = (root.ask && root.ask.turns) ? root.ask.turns : []
      for (var ti = turns.length - 1; ti >= 0; ti--) {
        if (turns[ti] && turns[ti].role === "assistant" && turns[ti].text) { hasAnswer = true; break }
      }
      if (!hasAnswer && root.ask && root.ask.state === "answer" && root.ask.text) hasAnswer = true
      if (!root.asking && hasAnswer) askActions.push("savenote")
      if (turns.length > 0 || (root.ask && root.ask.state === "failed") || root.asking) askActions.push("clear")
      var aidx = askActions.indexOf(root.askCursor)
      if (aidx < 0) { root.askCursor = askActions[0]; aidx = 0 }
      if (action === "up") root.askScrollRequested(-1)
      else if (action === "down") root.askScrollRequested(1)
      else if (action === "left") root.askCursor = askActions[(aidx - 1 + askActions.length) % askActions.length]
      else if (action === "right") root.askCursor = askActions[(aidx + 1) % askActions.length]
      else if (action === "a") root.askActionTriggered(root.askCursor)
      else if (action === "b") { root.cursor = "ask"; root.back() }
      else if (action === "guide" || action === "start") root.close()
      else if (action === "y") root.activate("screenshot")
      return "ok"
    }
    if (root.view === "system") {
      var srows = root.systemRows
      var idx = srows.indexOf(root.systemCursor)
      if (idx < 0 && srows.length > 0) { root.systemCursor = srows[0]; idx = 0 }
      if (action === "up" && srows.length > 0) root.systemCursor = srows[(idx - 1 + srows.length) % srows.length]
      else if (action === "down" && srows.length > 0) root.systemCursor = srows[(idx + 1) % srows.length]
      else if (action === "left" && idx >= 0) root.systemAct(root.systemCursor, -1)
      else if ((action === "right" || action === "a") && idx >= 0) root.systemAct(root.systemCursor, 1)
      else if (action === "b") { root.cursor = "system"; root.back() }
      else if (action === "guide" || action === "start") root.close()
      else if (action === "y") root.activate("screenshot")
      return "ok"
    }
    switch (action) {
    case "up": case "down": root.move(action); break
    case "left": case "right":
      if (root.move(action)) break
      var step = action === "left" ? -1 : 1
      if (root.cursor === "volume") root.act("volume", root.volume + step * 0.05)
      else if (root.cursor === "output") root.act("output", step)
      break
    case "a": root.activate(root.cursor); break
    case "b": if (Date.now() - root.backAt > 300) root.close(); break
    case "guide": case "start": root.close(); break
    case "y": root.activate("screenshot"); break
    case "x": if (root.showAsk && !root.asking) root.activate("ask"); break
    }
    return "ok"
  }

  function systemSpec(key) {
    switch (key) {
    case "power":
      var p = root.system.powerProfile || "balanced"
      return {icon: root.icons.power, label: "Power profile",
              value: p === "power-saver" ? "Power saver" : p === "performance" ? "Performance" : "Balanced"}
    case "nightlight":
      return {icon: root.icons.nightlight, label: "Night light",
              value: root.system.nightLightEnabled ? ("On · " + (root.system.nightLightTemp || 4000) + "K") : "Off"}
    case "brightness":
      return {icon: root.icons.brightness, label: "Brightness",
              value: root.system.brightness >= 0 ? (root.system.brightness + "%") : "—"}
    case "pause":
      return {icon: root.icons.pause, label: "Pause while open",
              value: (root.game && root.game.pauseWhileOpen) ? "On"
                     : (root.game && root.game.onlineNow) ? "Off · may be online" : "Off"}
    }
    return {icon: "", label: key, value: ""}
  }

  function systemAct(key, delta) {
    if (root.fixtureMode) {
      root.lastAct = "system-" + key
      if (key === "pause" && root.game) {
        var gameCopy = Object.assign({}, root.game)
        gameCopy.pauseWhileOpen = !gameCopy.pauseWhileOpen
        gameCopy.paused = gameCopy.pauseWhileOpen
        gameCopy.onlineNow = false
        root.setFixture("game", gameCopy)
        return
      }
      var copy = Object.assign({}, root.system)
      if (key === "power") {
        var order = ["power-saver", "balanced", "performance"]
        var idx = order.indexOf(copy.powerProfile)
        copy.powerProfile = order[(Math.max(0, idx) + (delta < 0 ? -1 : 1) + order.length) % order.length]
      } else if (key === "nightlight") {
        copy.nightLightEnabled = !copy.nightLightEnabled
      } else if (key === "brightness") {
        copy.brightness = Math.max(10, Math.min(100, Number(copy.brightness || 50) + (delta < 0 ? -10 : 10)))
      }
      root.setFixture("system", copy)
      return
    }
    if (key === "power") liveSystem.cyclePower(delta)
    else if (key === "nightlight") liveSystem.toggleNightLight()
    else if (key === "brightness") liveSystem.stepBrightness(delta)
    else if (key === "pause" && root.game && root.game.canPause === true)
      root.notify("toggle-pause", !root.game.pauseWhileOpen)
  }

  // What each row shows.
  function rowSpec(key) {
    switch (key) {
    // The play triangle draws a third less ink than its neighbours.
    case "resume": return {icon: root.icons.resume, label: "Resume"}
    case "screenshot": return {icon: root.icons.screenshot, label: "Screenshot"}
    case "desktop": return {icon: root.icons.desktop, label: "Desktop"}
    case "retroarch": return {icon: root.icons.retroarch, label: "RetroArch menu"}
    case "ask":
      if (root.asking) return {icon: root.icons.ask, label: "Thinking\u2026", value: root.ask.agent || ""}
      if (root.askHasThread)
        return {icon: root.icons.ask, label: "Open Ask"}
      return {icon: root.icons.ask, label: "What now?", value: root.ask ? (root.ask.agent || "") : ""}
    case "lookup": return {icon: root.icons.lookup, label: "Look it up"}
    case "achievements":
      return {icon: root.icons.achievements, label: "Achievements",
              value: root.achievementsUnlocked + "/" + root.achievementsTotal}
    case "notes":
      return {icon: root.icons.notes, label: "Notes"}
    case "system":
      // Points from "Not paused" to the switch for it.
      return {icon: root.icons.system, label: "System",
              value: root.game && root.game.canPause === true && !root.game.pauseWhileOpen ? "Pause off" : ""}
    // The urgent colour and the clip's time while a clip runs.
    // Three tiles share the row with a replay buffer, so their labels are shorter.
    case "record": return root.recording ? {icon: root.icons.stop, urgent: true, label: (root.threeTiles ? "Stop" : "Stop clip") + " \u00b7 " + root.recordingTime}
                                         : {icon: root.icons.record, label: root.threeTiles ? "Record" : "Record clip"}
    case "replay":
      if (!root.highlights) return {icon: root.icons.replay, label: "Save " + root.replaySeconds + " s"}
      if (root.highlights.saving) return {icon: root.icons.replay, label: "Saving\u2026"}
      if (root.clipOutcome === "saved") return {icon: root.icons.replay, label: "Saved"}
      if (root.clipOutcome === "failed") return {icon: root.icons.replay, urgent: true, label: "Not saved"}
      return {icon: root.icons.replay, label: "Clip " + root.replaySeconds + " s"}
    case "volume": return {icon: root.muted ? root.icons.volumeOff : root.icons.volume, label: "Volume",
                           value: root.muted ? "Muted" : Math.round(root.volume * 100) + "%"}
    case "output":
      var name = root.currentOutput ? root.currentOutput.name : "Output"
      // Which of how many: says the row cycles.
      return {icon: /head|ear|bud|airpod/i.test(name) ? root.icons.headphones : root.icons.speaker,
              label: name, value: (root.outputs.indexOf(root.currentOutput) + 1) + " / " + root.outputs.length}
    case "quit": return {icon: root.icons.quit, urgent: true,
                         label: root.forceReady ? "Force quit" : root.quitting ? "Closing game\u2026" : "Quit game"}
    }
    return {icon: "", label: key}
  }

  // Out of the quit question and back to the rows, on Quit.
  function back() {
    root.view = "main"
    root.backAt = Date.now()
    root.resetFitZoom()
  }

  function keyAction(event) {
    switch (event.key) {
    case Qt.Key_Up: return "up"
    case Qt.Key_Down: return "down"
    case Qt.Key_Left: return "left"
    case Qt.Key_Right: return "right"
    case Qt.Key_Return: case Qt.Key_Enter: case Qt.Key_Space: return "a"
    case Qt.Key_Escape: return "b"
    case Qt.Key_Y: return "y"
    case Qt.Key_X: return "x"
    case Qt.Key_G: case Qt.Key_Home: return "guide"
    }
    return ""
  }

  // ------------------------------------------------------------ actions

  function activate(key) {
    switch (key) {
    case "resume": root.close(); break
    case "desktop": root.act("desktop"); break
    case "ask":
      if (!root.showAsk) break
      root.askCursor = root.family === "keyboard" ? "input" : "newshot"
      root.view = "ask"
      root.resetFitZoom()
      if (!root.askHasThread && !root.asking) root.act("ask", {mode: "next", question: ""})
      break
    case "lookup":
      if (root.showLookup) {
        root.askCursor = root.family === "keyboard" ? "input" : "newshot"
        root.view = "ask"
        root.resetFitZoom()
        root.act("ask", "lookup")
      }
      break
    case "achievements":
      if (!root.showAchievements) break
      root.achievementsIndex = 0
      root.view = "achievements"
      root.resetFitZoom()
      break
    case "notes":
      if (!root.showNotes) break
      root.view = "notes"
      root.resetFitZoom()
      break
    case "system":
      if (!root.showSystem) break
      root.systemCursor = root.systemRows.length > 0 ? root.systemRows[0] : ""
      if (!root.fixtureMode) liveSystem.refresh()
      root.view = "system"
      root.resetFitZoom()
      break
    case "output": root.act("output", 1); break
    case "screenshot": root.act("screenshot"); break
    case "record": root.act("record"); break
    case "replay": root.act(root.highlights ? "save-highlight" : "save-replay"); break
    case "volume": root.act("mute"); break
    case "quit":
      if (root.quitting && !root.forceReady) break
      root.confirmChoice = 0
      root.view = "confirm"
      break
    }
  }

  // The last action a fixture asked for, for checks (fixture mode only).
  property string lastAct: ""

  function act(name, value) {
    if (root.fixtureMode) {
      console.log("GUIDE_ACT " + name + " " + JSON.stringify(value === undefined ? null : value))
      root.lastAct = name
      if (name === "volume") root.setFixture("audio", Object.assign({}, root.model.audio, {volume: Math.max(0, Math.min(1, value)), muted: root.muted}))
      else if (name === "mute") root.setFixture("audio", Object.assign({}, root.model.audio, {volume: root.volume, muted: !root.muted}))
      else if (name === "output" && root.outputs.length > 1) {
        var list = root.outputs, at = Math.max(0, list.indexOf(root.currentOutput))
        var next = (at + value + list.length) % list.length
        root.setFixture("audio", Object.assign({}, root.model.audio, {outputs: list.map(function(o, i) { return {name: o.name, current: i === next} })}))
      } else if (name === "record" || name === "desktop") root.close()
      return
    }
    switch (name) {
    case "screenshot":
      root.beginCapture("screenshot")
      break
    case "record":
      if (!root.recording) root.beginCapture("record")
      else capture.toggleRecording()
      break
    case "save-replay": capture.saveReplay(); break
    // Omakade saves it, trimmed to end where the game was when the card was summoned.
    case "save-highlight": if (root.highlights && !root.highlights.saving) root.notify(name, null); break
    case "ask": {
      var reqMode = (value && typeof value === "object") ? String(value.mode || "next") : String(value || "next")
      var reqQuestion = (value && typeof value === "object" && value.question) ? String(value.question) : ""
      if (reqMode === "lookup") {
        if (root.showLookup) root.notify("ask", {mode: "lookup", image: "", question: reqQuestion})
      } else if (reqMode === "followup") {
        if (root.showAsk && !root.asking && reqQuestion.trim().length > 0)
          root.notify("ask", {mode: "followup", image: "", question: reqQuestion})
      } else if (root.showAsk && !root.asking && !root.capturing) {
        root.pendingAskQuestion = reqQuestion
        root.beginCapture("ask")
      }
      break
    }
    case "ask-clear":
      if (root.showAsk) root.notify("ask-clear", null)
      break
    case "ask-save-note":
      if (root.showAsk) root.notify("ask-save-note", value && typeof value === "object" ? value : {})
      break
    // Omakade closes the guide itself: Desktop once Game Mode has parked the game,
    // the RetroArch menu once the game is running again to receive its key.
    case "desktop":
      if (root.backend) root.notify(name, null)
      else root.close()
      break
    case "output": audio.cycleOutput(Number(value) < 0 ? -1 : 1); break
    case "volume": audio.setVolume(Number(value)); break
    case "mute": audio.toggleMute(); break
    }
  }

  function setFixture(key, value) {
    var copy = JSON.parse(JSON.stringify(root.model))
    copy[key] = value
    root.model = copy
  }

  function beginCapture(kind) {
    if (root.capturing) return
    root.captureKind = kind
    root.hiddenFrame = false
    root.captureDelayPassed = false
    root.capturing = true
    shutter.restart()
  }

  function captureAfterFrame() {
    if (!root.capturing || !root.hiddenFrame || !root.captureDelayPassed || !root.opened) return
    var kind = root.captureKind
    root.captureKind = ""
    if (kind === "record") {
      // The mapped surface has already submitted a frame without card or scrim.
      root.close()
      capture.toggleRecording()
    } else if (kind === "ask") {
      // Ask strictly requires the game's verified monitor and window address with ZERO display
      // fallbacks so unrelated monitors or desktop windows can never be captured or transmitted.
      var screen = root.namedScreen()
      var winAddr = root.game && root.game.windowAddress ? String(root.game.windowAddress) : ""
      var gamePid = root.game && root.game.pid ? Number(root.game.pid) : 0
      var winPid = root.game && root.game.windowPid ? Number(root.game.windowPid) : gamePid
      var gameStart = root.game && root.game.procStart !== undefined ? Number(root.game.procStart) : -1
      var folder = root.ask ? (root.ask.shots || "") : ""
      if (!screen || !root.outputName || !winAddr || gamePid <= 0 || winPid <= 0 || !folder) {
        if (root.captureKind === "") root.capturing = false
        root.notice("Could not capture game window", "Switch back to the game window before asking")
        return
      }
      // Pass scale 1 and let guide-files.py cap the longest verified game-window dimension at
      // 1600px so windowed games on large monitors keep crisp resolution while 4K/portrait
      // captures never exceed 1600px.
      var targetScale = 1
      var askToken = root.backend ? String(root.backend.token || "") : ""
      capture.askShot(root.outputName, targetScale, folder, winAddr, winPid, function(ok, shotPath) {
        if (root.captureKind === "") root.capturing = false
        var currentToken = root.backend ? String(root.backend.token || "") : ""
        if (ok && shotPath) {
          var sameGame = root.opened && askToken !== "" && currentToken === askToken && root.backend
                         && root.game && Number(root.game.pid || 0) === gamePid
                         && String(root.game.windowAddress || "") === winAddr
          if (!sameGame) {
            capture.dropAskShot(shotPath, folder)
            return
          }
          var askQuestion = root.pendingAskQuestion
          root.pendingAskQuestion = ""
          root.notify("ask", {
            mode: "next",
            image: shotPath,
            question: askQuestion,
            pid: gamePid,
            procStart: gameStart,
            windowAddress: winAddr
          })
        } else if (root.opened && askToken !== "" && currentToken === askToken) {
          root.pendingAskQuestion = ""
          root.notice("Could not capture game window", "Switch back to the game window before asking")
        }
      })
    } else capture.screenshot(function(ok, shotPath) {
      if (root.captureKind === "") root.capturing = false
      if (ok && shotPath && root.backend) root.notify("screenshot-saved", {path: shotPath})
    })
  }

  Connections {
    target: surface.Window.window
    function onFrameSwapped() {
      if (root.capturing && root.captureKind !== "") {
        root.hiddenFrame = true
        root.captureAfterFrame()
      }
    }
  }

  Timer {
    id: shutter
    interval: 80
    onTriggered: { root.captureDelayPassed = true; root.captureAfterFrame() }
  }

  function cancelQuit() {
    root.back()
    root.confirmChoice = 0
  }

  function quitGame() {
    root.view = "main"
    if (root.fixtureMode || !root.backend) { root.lastAct = "quit-confirmed"; root.close(); return }
    root.resetFitZoom()
    if (root.forceReady) { root.notify("force-quit", null); return }
    root.quitting = true
    root.notify("quit-confirmed", null)
  }

  // ------------------------------------------------------------ text

  // m:ss, or h:mm:ss past the hour.
  function duration(seconds) {
    seconds = Math.max(0, Math.floor(seconds))
    var h = Math.floor(seconds / 3600), m = Math.floor(seconds % 3600 / 60), s = seconds % 60
    var two = function(n) { return (n < 10 ? "0" : "") + n }
    return h > 0 ? h + ":" + two(m) + ":" + two(s) : m + ":" + two(s)
  }

  function minutesText(minutes) {
    return minutes >= 60 ? Math.floor(minutes / 60) + " h " + (minutes % 60) + " min" : minutes + " min"
  }

  // The game's times: [figure, words] pairs for what Omakade knows.
  readonly property var times: {
    var list = [], g = root.game
    if (!g) return list
    if (root.known(g.sessionMinutes)) list.push([root.minutesText(Math.max(0, Math.floor(g.sessionMinutes))), "this session"])
    if (root.known(g.totalMinutes) && g.totalMinutes > 0)
      list.push([g.totalMinutes >= 60 ? Math.floor(g.totalMinutes / 60) + " h" : Math.floor(g.totalMinutes) + " min", "total"])
    // The game can still hurt you while you read this.
    if (!g.pauseWhileOpen) list.push(["Not paused", ""])
    return list
  }

  // The platform and where the game comes from, when the payload says.
  readonly property string subline: root.game ? [root.game.platform, root.game.source]
    .filter(function(v) { return typeof v === "string" && v !== "" }).join(" \u00b7 ") : ""

  // The connected pad by family, with its battery when UPower reports one.
  readonly property string padName: ({xbox: "Xbox controller", playstation: "PlayStation controller",
                                       nintendo: "Nintendo controller", deck: "Steam Deck",
                                       keyboard: "Keyboard"})[root.family] || "Controller"
  readonly property string padBattery: root.family !== "keyboard" && root.padLevels.length
    ? " " + root.padLevels.map(function(p) { return p + "%" }).join(" ") : ""
  readonly property string padText: root.padName + root.padBattery
  // For a status line too narrow for the brand, as with REC and two pads' batteries.
  readonly property string padShortText: (root.family === "deck" || root.family === "keyboard"
    ? root.padName : "Controller") + root.padBattery

  // A clip's outcome shows on its tile for a moment; counts from before this card opened do not.
  onHighlightsChanged: {
    var h = root.highlights
    if (!h) { root.clipsSeen = -1; root.clipFailuresSeen = -1; return }
    if (root.clipsSeen >= 0 && h.saved > root.clipsSeen) { root.clipOutcome = "saved"; clipOutcomeTimer.restart() }
    else if (root.clipFailuresSeen >= 0 && h.failed > root.clipFailuresSeen) { root.clipOutcome = "failed"; clipOutcomeTimer.restart() }
    root.clipsSeen = h.saved || 0
    root.clipFailuresSeen = h.failed || 0
  }
  onOpenedChanged: if (!root.opened) { root.clipOutcome = ""; clipOutcomeTimer.stop() }
  Timer { id: clipOutcomeTimer; interval: 2500; onTriggered: root.clipOutcome = "" }

  readonly property string recordingTime: {
    var r = root.recording
    if (!r) return ""
    if (r.seconds !== undefined) return root.duration(r.seconds)
    return r.started ? root.duration(root.now.getTime() / 1000 - r.started) : ""
  }

  // The bar's clock says whether this desk reads 12 or 24 hours.
  property bool twelveHour: false
  FileView {
    path: Quickshell.env("HOME") + "/.config/omarchy/shell.json"
    printErrors: false
    onLoaded: {
      try {
        var sections = (JSON.parse(text()).bar || {}).layout || {}
        for (var key in sections) (sections[key] || []).forEach(function(entry) {
          if (entry && entry.id === "omarchy.clock" && entry.format)
            root.twelveHour = /h/.test(entry.format) && !/H/.test(entry.format)
        })
      } catch (e) {}
    }
  }
  readonly property string clock: root.model.clock || Qt.formatTime(root.now, root.twelveHour ? "h:mm AP" : "HH:mm")

  Timer {
    interval: 1000
    running: root.opened
    repeat: true
    onTriggered: root.now = new Date()
  }

  // Printed button names for the connected pad: select, back, screenshot, ask.
  readonly property var buttons: ({
    keyboard: ["Enter", "Esc", "Y", "X"],
    playstation: ["✕", "○", "△", "□"],
    nintendo: ["A", "B", "X", "Y"]
  })[root.family] || ["A", "B", "Y", "X"]

  // What the buttons do, under the card: the button's glyph, then its action.
  readonly property var hint: [[root.buttons[0], "Select"],
    [root.buttons[1], root.view === "confirm" ? "Back" : root.game ? "Resume" : "Close"],
    [root.buttons[2], "Screenshot"]]

  // ------------------------------------------------------------ IPC

  IpcHandler {
    target: "omakade.guide"
    function open(payload: string): void { root.open(payload) }
    function close(): void { root.close() }
    function input(action: string): string { return root.input(action) }
    function act(name: string, value: string): void { root.act(name, JSON.parse(value || "null")) }
    function ready(): string { return root.ready() }
  }

  LiveCapture {
    id: capture
    active: root.opened && !root.fixtureMode
    output: root.gameScreen() ? root.gameScreen().name : ""
  }

  LiveAudio {
    id: audio
    active: root.opened && !root.fixtureMode
  }

  LiveSystem {
    id: liveSystem
    active: root.opened && !root.fixtureMode
    output: root.gameScreen() ? root.gameScreen().name : ""
  }

  LivePads { id: pads }

  // Measured against the full-screen layer, which never moves: a card that
  // grows under a resting pointer is not the pointer moving.
  PointerMoveGate {
    id: pointerGate
    referenceItem: surface
  }

  // ------------------------------------------------------------ surface

  // Omarchy's OverlayWindow where the shell has it (4.5 and later); shells
  // without it, such as the 4.0 stable releases, get the guide's own layer
  // (surface/).
  property var overlay: null
  // Copied from the window on each of its signals: a binding through a var
  // misses some of its size changes.
  property real overlayWidth: 0
  property real overlayHeight: 0
  function syncSize() {
    var w = root.overlay ? root.overlay.width : 0
    var h = root.overlay ? root.overlay.height : 0
    var changed = w !== root.overlayWidth || h !== root.overlayHeight
    root.overlayWidth = w
    root.overlayHeight = h
    if (changed && w > 1 && h > 1) root.resetFitZoom()
  }

  Component.onCompleted: {
    var shell = Qt.createComponent("surface/ShellOverlay.qml")
    var component = shell.status === Component.Ready ? shell : Qt.createComponent("surface/LayerOverlay.qml")
    if (component !== shell) console.log("omakade.guide: no OverlayWindow in this shell, using its own layer")
    root.overlay = component.createObject(root)
    root.placesByTarget = !!root.overlay && typeof root.overlay.focusedScreen === "function"
    root.syncSize()
    if (!root.overlay) console.warn("omakade.guide: no overlay surface", component.errorString())
  }

  Binding {
    target: root.overlay
    property: "shown"
    value: root.surfaceShown
    when: !!root.overlay
  }

  Binding {
    target: root.overlay
    property: "focusPrimed"
    value: root.focusPrimed
    when: !!root.overlay && root.overlay.focusPrimed !== undefined
  }

  Item {
    id: surface
    parent: root.overlay ? root.overlay.contentItem : root
    anchors.fill: parent
    visible: !root.capturing

    // The surface covers the screen: the theme's scrim over the game, a
    // little lighter far from the panel and stronger beside it.
    Rectangle {
      id: scrimLayer
      readonly property color scrim: Commons.Color.menu.scrim
      anchors.fill: parent
      gradient: Gradient {
        orientation: Gradient.Horizontal
        GradientStop { position: 0; color: Util.alpha(scrimLayer.scrim, scrimLayer.scrim.a * 0.6) }
        GradientStop { position: 0.6; color: Util.alpha(scrimLayer.scrim, Math.min(1, scrimLayer.scrim.a * 1.1)) }
        GradientStop { position: 1; color: Util.alpha(scrimLayer.scrim, Math.min(1, scrimLayer.scrim.a * 1.4)) }
      }
    }

    MouseArea {
      anchors.fill: parent
      onClicked: root.close()
    }

    Item {
      id: keys
      focus: true
      Keys.onPressed: function(event) {
        if (root.askTyping) return
        // In Ask view, typing any printable letter/digit/punctuation immediately focuses
        // the follow-up box instead of misfiring single-letter shortcuts (G, Y, X).
        if (root.view === "ask" && !(event.modifiers & (Qt.ControlModifier | Qt.AltModifier | Qt.MetaModifier)) &&
            event.text && event.text.length === 1 && event.text.charCodeAt(0) >= 0x21 && event.text.charCodeAt(0) !== 0x7f) {
          if (root.family !== "keyboard") { root.family = "keyboard"; root.notify("input-family", "keyboard") }
          root.askFocusInputRequested(event.text)
          event.accepted = true
          return
        }
        var a = root.keyAction(event)
        if (a === "") return
        if (root.family !== "keyboard") { root.family = "keyboard"; root.notify("input-family", "keyboard") }
        root.input(a)
        event.accepted = true
      }
    }

    // At the right edge, the window gaps plus a margin in from it, centred
    // down the screen.
    BorderSurface {
      id: card
      readonly property int pad: root.sized(Style.space(24))
      readonly property int edge: Style.gapsOut + root.sized(Style.space(24))
      width: Math.min(root.sized(Style.space(root.cardWidth)), root.overlayWidth - Style.gapsOut * 2)
      height: Math.min(card.contentTopInset + content.implicitHeight + card.contentBottomInset, root.overlayHeight - Style.gapsOut * 2)
      x: Math.max(Style.gapsOut, root.overlayWidth - card.width - card.edge)
      y: Math.max(Style.gapsOut, Math.round((root.overlayHeight - card.height) / 2))
      radius: root.sized(Style.cornerRadius)
      color: Commons.Color.menu.background
      borderSpec: Border.surfaceSpec("menu", "border", Commons.Color.menu.border, Math.max(1, Style.space(2)))
      padding: card.pad
      opacity: 0

      NumberAnimation on opacity {
        id: fadeIn
        running: false
        from: 0
        to: 1
        // Style.duration() honours reduced motion; Omarchy 4.0 stable predates it.
        duration: typeof Style.duration === "function" ? Style.duration(140) : 140
        easing.type: Easing.OutCubic
      }

      MouseArea { anchors.fill: parent }

      GuideCard {
        id: content
        g: root
        bleed: card.contentLeftInset
        onImplicitHeightChanged: fitTimer.restart()
        x: card.contentLeftInset
        y: card.contentTopInset
        width: card.width - card.contentLeftInset - card.contentRightInset
      }
    }
  }

  function hover(key, source, mouse) {
    if (root.view !== "main" || !pointerGate.moved(source, mouse)) return
    root.cursor = key
  }

  function hoverConfirm(choice, source, mouse) {
    if (root.view === "confirm" && pointerGate.moved(source, mouse)) root.confirmChoice = choice
  }

}
