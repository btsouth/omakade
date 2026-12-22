import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Opt-in Omarchy bar widget for Omakade.
// Shows a compact gamepad icon when idle and expands to show the active game or
// recording pill while playing. Clicking opens a native Omarchy KeyboardPanel menu
// with quick-launch recent games, Game Mode, and active-game controls.
// Zero background subprocesses when idle: FileView reads live-sessions.json in-process,
// and recent games are queried read-only only when the popup opens.
BarWidget {
  id: root
  moduleName: "omakade.guide"

  readonly property string runtimeDir: Quickshell.env("XDG_RUNTIME_DIR") || ""
  readonly property string stateDir: Quickshell.env("XDG_STATE_HOME") || (Quickshell.env("HOME") ? (Quickshell.env("HOME") + "/.local/state") : "")
  readonly property string sessionsPath: runtimeDir ? (runtimeDir + "/omakade/live-sessions.json") : ""
  readonly property string recordingPath: stateDir ? (stateDir + "/omarchy/guide/recording.json") : ""
  readonly property string helper: String(Qt.resolvedUrl("guide-files.py")).replace("file://", "")
  property var live: ({running: false, title: "", source: "", elapsedSeconds: 0, recording: false, highlightsAvailable: false})
  property var recentGames: []
  property string recentLabel: "RECENT GAMES"
  property bool popupOpen: false
  property string selectedAction: ""
  readonly property var popupActions: {
    var list = []
    if (root.active) {
      list.push("guide")
      if (root.live.highlightsAvailable) list.push("clip")
    }
    for (var i = 0; i < root.recentGames.length; i++) list.push("game:" + i)
    list.push("gamemode")
    list.push("open")
    return list
  }
  readonly property bool active: !!live.running
  readonly property color fg: root.bar ? root.bar.barForeground : Commons.Color.menu.text
  readonly property color popupFg: root.bar ? root.bar.foreground : Commons.Color.popups.text
  readonly property string fontFamily: root.bar ? root.bar.fontFamily : Style.font.menuFamily

  function close() { popupOpen = false }

  function plainTooltip(value) {
    return String(value || "").replace(/[&<>]/g, " ").trim()
  }

  function formatElapsed(seconds) {
    var secs = Math.max(0, Math.floor(Number(seconds || 0)))
    if (secs < 60) return ""
    var mins = Math.floor(secs / 60)
    if (mins < 60) return mins + "m"
    return Math.floor(mins / 60) + "h " + (mins % 60) + "m"
  }

  visible: true
  implicitWidth: row.implicitWidth + Style.space(12)
  implicitHeight: barSize

  onPopupOpenChanged: {
    selectedAction = ""
    if (popupOpen) {
      if (!menuLoader.running) menuLoader.running = true
      Qt.callLater(function() { if (popupOpen) popupKeys.forceActiveFocus() })
    }
  }

  function applySessionsJson(raw) {
    try {
      var parsed = JSON.parse((raw || "").trim() || "{}")
      var entries = Array.isArray(parsed.sessions) ? parsed.sessions : []
      var updated = Number(parsed.updatedAt || 0)
      var nowSec = Math.floor(Date.now() / 1000)
      if (entries.length > 0 && (updated === 0 || nowSec - updated <= 30)) {
        var first = entries[0] || {}
        var title = String(first.name || "").trim()
        if (!title && first.path) {
          var parts = String(first.path).split("/")
          title = parts[parts.length - 1] || "Playing"
        }
        root.live = {
          running: true,
          title: title || "Playing",
          source: String(first.source || ""),
          elapsedSeconds: Math.max(0, Number(first.elapsedSeconds || 0)),
          recording: !!root.live.recording,
          highlightsAvailable: !!root.live.highlightsAvailable
        }
        return
      }
    } catch (e) {}
    if (root.live.recording) {
      root.live = {
        running: true, title: "Recording", source: "", elapsedSeconds: 0,
        recording: true, highlightsAvailable: false
      }
      if (!recPoller.running) recPoller.running = true
    } else {
      root.live = {
        running: false, title: "", source: "", elapsedSeconds: 0,
        recording: false, highlightsAvailable: false
      }
    }
  }

  FileView {
    id: sessionsFile
    path: root.sessionsPath
    printErrors: false
    watchChanges: root.sessionsPath !== "" && (!root.bar || (!root.bar.barHidden && !root.bar.sessionLocked))
    onLoaded: root.applySessionsJson(text())
    onFileChanged: reload()
    onLoadFailed: {
      if (root.live.recording) {
        root.live = {
          running: true, title: "Recording", source: "", elapsedSeconds: 0,
          recording: true, highlightsAvailable: false
        }
        if (!recPoller.running) recPoller.running = true
      } else {
        root.live = {
          running: false, title: "", source: "", elapsedSeconds: 0,
          recording: false, highlightsAvailable: false
        }
      }
    }
  }

  // Watches the guide recorder state file in-process so recording-only state
  // (without a detected game, or across shell restarts) is always discovered.
  FileView {
    id: recordingFile
    path: root.recordingPath
    printErrors: false
    watchChanges: root.recordingPath !== "" && (!root.bar || (!root.bar.barHidden && !root.bar.sessionLocked))
    onLoaded: {
      if (text().trim() !== "" && !recPoller.running) recPoller.running = true
    }
    onFileChanged: reload()
    onLoadFailed: {
      if (root.live.recording && !recPoller.running) recPoller.running = true
    }
  }

  // Re-reads live-sessions.json and recording.json in-process every 4 s (no subprocess
  // while idle) so creation, atomic QSaveFile replacement, and removal are always noticed.
  Timer {
    id: sessionsSync
    interval: 4000
    repeat: true
    running: (root.sessionsPath !== "" || root.recordingPath !== "") && (!root.bar || (!root.bar.barHidden && !root.bar.sessionLocked))
    onTriggered: {
      if (root.sessionsPath !== "") sessionsFile.reload()
      if (root.recordingPath !== "") recordingFile.reload()
    }
  }

  Process {
    id: recPoller
    command: ["python3", "-I", root.helper, "bar-status"]
    running: false
    stdout: StdioCollector {
      onStreamFinished: {
        try {
          var s = JSON.parse(text.trim() || "{}")
          root.live = {
            running: !!s.running,
            title: String(s.title || ""),
            source: String(s.source || ""),
            elapsedSeconds: Math.max(0, Number(s.elapsedSeconds || 0)),
            recording: !!s.recording,
            highlightsAvailable: !!s.highlightsAvailable
          }
        } catch (e) {}
      }
    }
  }

  Process {
    id: menuLoader
    command: ["python3", "-I", root.helper, "bar-menu"]
    running: false
    stdout: StdioCollector {
      onStreamFinished: {
        try {
          var m = JSON.parse(text.trim() || "{}")
          root.live = {
            running: !!m.running,
            title: String(m.title || ""),
            source: String(m.source || ""),
            elapsedSeconds: Math.max(0, Number(m.elapsedSeconds || 0)),
            recording: !!m.recording,
            highlightsAvailable: !!m.highlightsAvailable
          }
          var games = Array.isArray(m.recentGames) ? m.recentGames : []
          // The selection is a row number, so move it with its game when the list changes.
          if (root.selectedAction.indexOf("game:") === 0) {
            var old = root.recentGames[parseInt(root.selectedAction.slice(5), 10)]
            var at = games.findIndex(function(g) { return !!old && !!g && g.playKey === old.playKey })
            root.selectedAction = at >= 0 ? "game:" + at : ""
          }
          root.recentGames = games
          root.recentLabel = String(m.recentLabel || "RECENT GAMES")
        } catch (e) {}
      }
    }
  }

  // Only poll recorder status while a game session is active; zero subprocesses when idle.
  Timer {
    interval: 4000
    running: root.active && (!root.bar || (!root.bar.barHidden && !root.bar.sessionLocked))
    repeat: true
    onTriggered: if (!recPoller.running) recPoller.running = true
  }

  Row {
    id: row
    anchors.centerIn: parent
    spacing: Style.space(6)

    Text {
      textFormat: Text.PlainText
      anchors.verticalCenter: parent.verticalCenter
      text: root.live.recording ? "\u{f043e}" : "\u{f0297}"
      color: root.live.recording ? Commons.Color.urgent : root.fg
      font.family: root.fontFamily
      font.pixelSize: Style.font.body
    }

    Text {
      textFormat: Text.PlainText
      anchors.verticalCenter: parent.verticalCenter
      visible: root.active && (!root.bar || !root.bar.vertical)
      text: (root.live.recording ? "REC \u00b7 " : "") + (root.live.title || "Playing")
      color: root.fg
      font.family: root.fontFamily
      font.pixelSize: Style.font.body
      elide: Text.ElideRight
      maximumLineCount: 1
      width: Math.min(implicitWidth, 180)
    }
  }

  MouseArea {
    anchors.fill: parent
    hoverEnabled: true
    cursorShape: Qt.PointingHandCursor
    acceptedButtons: Qt.LeftButton | Qt.RightButton
    onClicked: root.popupOpen = !root.popupOpen
    onEntered: if (root.bar) root.bar.showTooltip(root, root.active ? root.plainTooltip("Omakade: " + root.live.title) : "Omakade")
    onExited: if (root.bar) root.bar.hideTooltip(root)
  }

  KeyboardPanel {
    id: popup
    anchorItem: root
    bar: root.bar
    owner: root
    open: root.popupOpen
    focusTarget: popupKeys
    contentWidth: popup.fittedContentWidth(Style.space(300))
    contentHeight: popup.fittedContentHeight(column.implicitHeight)

    Item {
      id: popupKeys
      anchors.fill: parent
      focus: root.popupOpen
      Keys.onEscapePressed: root.close()
      Keys.onUpPressed: moveSelection(-1)
      Keys.onDownPressed: moveSelection(1)
      Keys.onReturnPressed: activateSelected()
      Keys.onEnterPressed: activateSelected()
      Keys.onSpacePressed: activateSelected()

      function moveSelection(delta) {
        var list = root.popupActions
        if (!list.length) return
        var idx = list.indexOf(root.selectedAction)
        if (idx < 0) idx = delta > 0 ? 0 : (list.length - 1)
        else idx = (idx + delta + list.length) % list.length
        root.selectedAction = list[idx]
        ensureVisible(root.selectedAction)
      }

      function ensureVisible(action) {
        var maxY = Math.max(0, popupScroll.contentHeight - popupScroll.height)
        if (maxY <= 0) return
        if (action === "guide" || action === "clip") {
          popupScroll.contentY = 0
        } else if (action === "gamemode" || action === "open") {
          popupScroll.contentY = maxY
        } else if (action.indexOf("game:") === 0) {
          var gi = parseInt(action.slice(5), 10)
          var item = recentRepeater.itemAt(gi)
          if (!item) return
          var pos = item.mapToItem(column, 0, 0)
          var top = pos.y
          var bottom = top + item.height
          if (top < popupScroll.contentY) popupScroll.contentY = Math.max(0, top)
          else if (bottom > popupScroll.contentY + popupScroll.height)
            popupScroll.contentY = Math.min(maxY, bottom - popupScroll.height)
        }
      }

      function activateSelected() {
        var a = root.selectedAction
        if (!a) return
        if (a === "guide") {
          root.close()
          Quickshell.execDetached(["omakade", "--guide-toggle"])
        } else if (a === "clip") {
          root.close()
          Quickshell.execDetached(["omakade", "--clip"])
        } else if (a === "gamemode") {
          root.close()
          Quickshell.execDetached(["omakade", "--game-mode"])
        } else if (a === "open") {
          root.close()
          Quickshell.execDetached(["omakade"])
        } else if (a.indexOf("game:") === 0) {
          var gi = parseInt(a.slice(5), 10)
          if (gi < 0 || gi >= root.recentGames.length) return
          var item = root.recentGames[gi]
          var key = item && item.playKey ? String(item.playKey) : ""
          if (!key) return
          root.close()
          Quickshell.execDetached(["omakade", "--play", key])
        }
      }

      Flickable {
        id: popupScroll
        anchors.fill: parent
        contentWidth: width
        contentHeight: column.implicitHeight
        boundsBehavior: Flickable.StopAtBounds
        clip: true

        Column {
          id: column
          width: popupScroll.width
          spacing: Style.space(10)

      // Active game section when a game is running.
      BorderSurface {
        visible: root.active
        width: parent.width
        height: activeCol.implicitHeight + Style.space(16)
        radius: Style.spacing.labelGap
        color: Style.normalFillFor(root.popupFg, Commons.Color.accent)
        borderSpec: Border.controlSpec("normal", root.popupFg, Commons.Color.accent)

        Column {
          id: activeCol
          anchors.left: parent.left
          anchors.right: parent.right
          anchors.verticalCenter: parent.verticalCenter
          anchors.margins: Style.space(10)
          spacing: Style.space(8)

          Column {
            width: parent.width
            spacing: Style.space(2)

            Text {
              textFormat: Text.PlainText
              text: root.live.recording ? "RECORDING" : "NOW PLAYING"
              color: root.live.recording ? Commons.Color.urgent : Qt.darker(root.popupFg, 1.45)
              font.family: root.fontFamily
              font.pixelSize: Style.font.caption
              font.bold: true
            }

            Text {
              textFormat: Text.PlainText
              text: root.live.title || "Playing"
              color: root.popupFg
              font.family: root.fontFamily
              font.pixelSize: Style.font.subtitle
              font.bold: true
              elide: Text.ElideRight
              width: parent.width
            }

            Text {
              textFormat: Text.PlainText
              readonly property string elapsedText: root.formatElapsed(root.live.elapsedSeconds)
              text: [root.live.source, elapsedText].filter(function(v) { return !!v }).join(" \u00b7 ")
              visible: text !== ""
              color: Qt.darker(root.popupFg, 1.4)
              font.family: root.fontFamily
              font.pixelSize: Style.font.caption
              elide: Text.ElideRight
              width: parent.width
            }
          }

          Row {
            width: parent.width
            spacing: Style.space(6)

            Button {
              text: "Open Guide"
              iconText: "\u{f0297}"
              foreground: root.popupFg
              hasCursor: root.selectedAction === "guide"
              width: root.live.highlightsAvailable ? Math.floor((parent.width - Style.space(6)) * 0.58) : parent.width
              onClicked: {
                root.close()
                Quickshell.execDetached(["omakade", "--guide-toggle"])
              }
            }

            Button {
              visible: root.live.highlightsAvailable
              text: "Save Clip"
              iconText: "\u{f043e}"
              foreground: root.popupFg
              hasCursor: root.selectedAction === "clip"
              width: Math.floor((parent.width - Style.space(6)) * 0.42)
              onClicked: {
                root.close()
                Quickshell.execDetached(["omakade", "--clip"])
              }
            }
          }
        }
      }

      // Recent games / quick launch list.
      Column {
        width: parent.width
        spacing: Style.space(4)

        Text {
          textFormat: Text.PlainText
          text: root.recentLabel
          color: Qt.darker(root.popupFg, 1.5)
          font.family: root.fontFamily
          font.pixelSize: Style.font.caption
          font.bold: true
        }

        Text {
          visible: root.recentGames.length === 0
          textFormat: Text.PlainText
          text: "Open Omakade to browse your library"
          color: Qt.darker(root.popupFg, 1.4)
          font.family: root.fontFamily
          font.pixelSize: Style.font.bodySmall
          wrapMode: Text.Wrap
          width: parent.width
        }

        Repeater {
          id: recentRepeater
          model: root.recentGames

          BorderSurface {
            id: gameRow
            required property var modelData
            required property int index
            property bool hovered: false
            readonly property bool highlighted: hovered || root.selectedAction === ("game:" + index)

            width: column.width
            height: gameInner.implicitHeight + Style.space(10)
            radius: Style.spacing.labelGap
            color: highlighted ? Style.selectedFillFor(root.popupFg, Commons.Color.accent) : "transparent"
            borderSpec: highlighted ? Border.controlSpec("normal", root.popupFg, Commons.Color.accent) : Border.none()

            Row {
              id: gameInner
              anchors.left: parent.left
              anchors.right: parent.right
              anchors.verticalCenter: parent.verticalCenter
              anchors.leftMargin: gameRow.borderLeft + Style.space(8)
              anchors.rightMargin: gameRow.borderRight + Style.space(8)
              spacing: Style.space(8)

              Text {
                textFormat: Text.PlainText
                text: "\u{f040a}"
                color: gameRow.highlighted ? Commons.Color.accent : Qt.darker(root.popupFg, 1.3)
                font.family: root.fontFamily
                font.pixelSize: Style.font.bodySmall
                anchors.verticalCenter: parent.verticalCenter
              }

              Column {
                width: parent.width - Style.space(22)
                spacing: Style.space(1)
                anchors.verticalCenter: parent.verticalCenter

                Text {
                  textFormat: Text.PlainText
                  text: String(gameRow.modelData.title || "")
                  color: root.popupFg
                  font.family: root.fontFamily
                  font.pixelSize: Style.font.bodySmall
                  font.bold: gameRow.highlighted
                  elide: Text.ElideRight
                  width: parent.width
                }

                Text {
                  textFormat: Text.PlainText
                  text: String(gameRow.modelData.subtitle || gameRow.modelData.source || "")
                  visible: text !== ""
                  color: Qt.darker(root.popupFg, 1.5)
                  font.family: root.fontFamily
                  font.pixelSize: Style.font.caption
                  elide: Text.ElideRight
                  width: parent.width
                }
              }
            }

            MouseArea {
              anchors.fill: parent
              hoverEnabled: true
              cursorShape: Qt.PointingHandCursor
              onEntered: { gameRow.hovered = true; root.selectedAction = "game:" + gameRow.index }
              onExited: {
                gameRow.hovered = false
                if (root.selectedAction === ("game:" + gameRow.index)) root.selectedAction = ""
              }
              onClicked: {
                var key = String(gameRow.modelData.playKey || "")
                if (!key) return
                root.close()
                Quickshell.execDetached(["omakade", "--play", key])
              }
            }
          }
        }
      }

      PanelSeparator {
        foreground: root.popupFg
      }

      Row {
        width: parent.width
        spacing: Style.space(6)

        Button {
          text: "Game Mode"
          foreground: root.popupFg
          hasCursor: root.selectedAction === "gamemode"
          width: Math.floor((parent.width - Style.space(6)) / 2)
          onClicked: {
            root.close()
            Quickshell.execDetached(["omakade", "--game-mode"])
          }
        }

        Button {
          text: "Open Omakade"
          foreground: root.popupFg
          hasCursor: root.selectedAction === "open"
          width: parent.width - Math.floor((parent.width - Style.space(6)) / 2) - Style.space(6)
          onClicked: {
            root.close()
            Quickshell.execDetached(["omakade"])
          }
        }
      }
        }
      }
    }
  }
}
