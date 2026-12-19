import QtQuick
import Quickshell
import Quickshell.Io

// On-demand Omarchy system quick controls for the in-game guide: Power Profile,
// Night Light, and Display Brightness. Polls nothing while the guide is closed.
Item {
  id: root

  property bool active: false
  property string output: ""
  readonly property string helper: String(Qt.resolvedUrl("guide-files.py")).replace("file://", "")
  property var status: ({
    powerAvailable: false,
    powerProfile: "",
    holdActive: false,
    nightLightAvailable: false,
    nightLightEnabled: false,
    nightLightTemp: 4000,
    brightnessAvailable: false,
    brightness: -1
  })

  function run(command, done) {
    var process = runner.createObject(root, {command: command})
    process.result = done || function() {}
    process.running = true
  }

  Component {
    id: runner
    Process {
      id: process
      property var result: function() {}
      property string output: ""
      stdout: StdioCollector { onStreamFinished: process.output = text }
      onExited: function(code, status) { result(code === 0 && status === 0, process.output.trim()); destroy() }
    }
  }

  onActiveChanged: if (active) refresh()

  function refresh() {
    run(["python3", "-I", root.helper, "system-status", root.output], function(ok, text) {
      if (!ok || !text) return
      try { root.status = JSON.parse(text) } catch (e) {}
    })
  }

  function cyclePower(delta) {
    var order = ["power-saver", "balanced", "performance"]
    var idx = order.indexOf(root.status.powerProfile)
    var next = order[(Math.max(0, idx) + (delta < 0 ? -1 : 1) + order.length) % order.length]
    run(["python3", "-I", root.helper, "system-power", next], function() { root.refresh() })
  }

  function toggleNightLight() {
    var target = root.status.nightLightEnabled ? "off" : "on"
    run(["python3", "-I", root.helper, "system-nightlight", target], function() { root.refresh() })
  }

  function stepBrightness(delta) {
    if (!root.status.brightnessAvailable) return
    var current = Number(root.status.brightness)
    if (!isFinite(current) || current < 0) current = 50
    var next = Math.max(10, Math.min(100, Math.round((current + (delta < 0 ? -10 : 10)) / 10) * 10))
    run(["python3", "-I", root.helper, "system-brightness", root.output, String(next)], function() { root.refresh() })
  }
}
