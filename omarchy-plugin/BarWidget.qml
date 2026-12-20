import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Opt-in Omarchy bar status widget for Omakade. Completely invisible (zero width)
// when no game is running; shows a compact theme-matched pill while playing.
// Watches $XDG_RUNTIME_DIR/omakade/live-sessions.json directly via FileView so idle
// desktops spawn zero helper processes. Left-click opens the in-game guide.
BarWidget {
  id: root
  moduleName: "omakade.guide"

  readonly property string runtimeDir: Quickshell.env("XDG_RUNTIME_DIR") || ""
  readonly property string sessionsPath: runtimeDir ? (runtimeDir + "/omakade/live-sessions.json") : ""
  readonly property string helper: String(Qt.resolvedUrl("guide-files.py")).replace("file://", "")
  property var live: ({running: false, title: "", source: "", recording: false})
  readonly property bool active: !!live.running
  readonly property color fg: root.bar ? root.bar.barForeground : Commons.Color.menu.text
  readonly property string fontFamily: root.bar ? root.bar.fontFamily : Style.font.menuFamily

  visible: active
  implicitWidth: active ? row.implicitWidth + Style.space(12) : 0
  implicitHeight: barSize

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
          recording: !!root.live.recording
        }
        return
      }
    } catch (e) {}
    if (root.live.recording) {
      // Keep recording pill up until recPoller confirms the clip stopped.
      root.live = {running: true, title: "Recording", source: "", recording: true}
      if (!recPoller.running) recPoller.running = true
    } else {
      root.live = {running: false, title: "", source: "", recording: false}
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
        root.live = {running: true, title: "Recording", source: "", recording: true}
        if (!recPoller.running) recPoller.running = true
      } else {
        root.live = {running: false, title: "", source: "", recording: false}
      }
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
            recording: !!s.recording
          }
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
    visible: root.active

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
      visible: !root.bar || !root.bar.vertical
      text: (root.live.recording ? "REC · " : "") + (root.live.title || "Playing")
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
    cursorShape: root.active ? Qt.PointingHandCursor : Qt.ArrowCursor
    onClicked: if (root.active) Quickshell.execDetached(["omakade", "--guide-toggle"])
  }
}
