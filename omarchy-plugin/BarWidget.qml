import QtQuick
import Quickshell
import Quickshell.Io
import qs.Commons
import qs.Commons as Commons
import qs.Ui

// Opt-in Omarchy bar status widget for Omakade. Completely invisible (zero width)
// when no game is running; shows a compact theme-matched pill while playing.
// Left-click opens the in-game guide. Never signals unrelated recorders.
Item {
  id: barWidget

  readonly property string helper: String(Qt.resolvedUrl("guide-files.py")).replace("file://", "")
  property var live: ({running: false, title: "", source: "", recording: false})
  readonly property bool active: !!live.running
  visible: active
  implicitWidth: active ? pill.implicitWidth : 0
  implicitHeight: active ? pill.implicitHeight : 0

  Process {
    id: poller
    command: ["python3", "-I", barWidget.helper, "bar-status"]
    running: false
    stdout: StdioCollector {
      onStreamFinished: {
        try { barWidget.live = JSON.parse(text.trim() || "{}") } catch (e) {}
      }
    }
  }

  // Event-driven check on file/interval with low overhead (only reads tiny JSON in XDG_RUNTIME_DIR).
  Timer {
    interval: 4000
    running: true
    repeat: true
    triggeredOnStart: true
    onTriggered: if (!poller.running) poller.running = true
  }

  Rectangle {
    id: pill
    visible: barWidget.active
    implicitWidth: row.implicitWidth + 14
    implicitHeight: Math.max(22, row.implicitHeight + 4)
    anchors.verticalCenter: parent.verticalCenter
    radius: Style.radiusSmall
    color: barWidget.live.recording ? Util.alpha(Commons.Color.urgent, 0.2)
                                    : Util.alpha(Commons.Color.menu.selectedText, 0.16)
    border.width: 1
    border.color: barWidget.live.recording ? Commons.Color.urgent : Util.alpha(Commons.Color.menu.text, 0.2)

    Row {
      id: row
      anchors.centerIn: parent
      spacing: 6
      Text {
        textFormat: Text.PlainText
        text: barWidget.live.recording ? "\u{f043e}" : "\u{f0297}"
        color: barWidget.live.recording ? Commons.Color.urgent : Commons.Color.menu.selectedText
        font.family: Style.font.menuFamily
        font.pixelSize: Style.font.small
      }
      Text {
        textFormat: Text.PlainText
        text: (barWidget.live.recording ? "REC · " : "") + (barWidget.live.title || "Playing")
        color: Commons.Color.menu.text
        font.family: Style.font.menuFamily
        font.pixelSize: Style.font.small
        elide: Text.ElideRight
        maximumLineCount: 1
        width: Math.min(implicitWidth, 180)
      }
    }

    MouseArea {
      anchors.fill: parent
      cursorShape: Qt.PointingHandCursor
      onClicked: Quickshell.execDetached(["omakade", "--guide"])
    }
  }
}
