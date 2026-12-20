import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Opt-in Omarchy bar status widget for Omakade. Completely invisible (zero width)
// when no game is running; shows a compact theme-matched pill while playing.
// Left-click opens the in-game guide. Never signals unrelated recorders.
BarWidget {
  id: root
  moduleName: "omakade.guide"

  readonly property string helper: String(Qt.resolvedUrl("guide-files.py")).replace("file://", "")
  property var live: ({running: false, title: "", source: "", recording: false})
  readonly property bool active: !!live.running
  readonly property color fg: root.bar ? root.bar.barForeground : Commons.Color.menu.text
  readonly property string fontFamily: root.bar ? root.bar.fontFamily : Style.font.menuFamily

  visible: active
  implicitWidth: active ? row.implicitWidth + Style.space(12) : 0
  implicitHeight: barSize

  Process {
    id: poller
    command: ["python3", "-I", root.helper, "bar-status"]
    running: false
    stdout: StdioCollector {
      onStreamFinished: {
        try { root.live = JSON.parse(text.trim() || "{}") } catch (e) {}
      }
    }
  }

  // Lightweight polling of owner-only runtime status JSON; skips when bar is hidden or locked.
  Timer {
    interval: 4000
    running: !root.bar || (!root.bar.barHidden && !root.bar.sessionLocked)
    repeat: true
    triggeredOnStart: true
    onTriggered: if (!poller.running) poller.running = true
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
    onClicked: if (root.active) Quickshell.execDetached(["omakade", "--guide"])
  }
}
