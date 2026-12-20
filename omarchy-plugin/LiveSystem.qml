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
    powerProfiles: [],
    holdActive: false,
    nightLightAvailable: false,
    nightLightEnabled: false,
    nightLightTemp: 4000,
    brightnessAvailable: false,
    brightness: -1
  })
  property int revision: 0
  property int pendingWrites: 0
  property var writeQueue: []
  property bool writeRunning: false

  function run(command, done) {
    var process = runner.createObject(root, {command: command})
    process.result = done || function() {}
    process.running = true
  }

  function enqueueWrite(command) {
    root.pendingWrites += 1
    root.writeQueue.push(command)
    drainWrites()
  }

  function drainWrites() {
    if (root.writeRunning || root.writeQueue.length === 0) return
    root.writeRunning = true
    var cmd = root.writeQueue.shift()
    run(cmd, function() {
      root.writeRunning = false
      root.pendingWrites = Math.max(0, root.pendingWrites - 1)
      if (root.writeQueue.length > 0) drainWrites()
      else root.refresh()
    })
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
    var expectedRev = root.revision
    run(["python3", "-I", root.helper, "system-status", root.output], function(ok, text) {
      if (!ok || !text || root.revision !== expectedRev || root.pendingWrites > 0) return
      try { root.status = JSON.parse(text) } catch (e) {}
    })
  }

  function cyclePower(delta) {
    var available = root.status.powerProfiles
    var order = (available && available.length > 0)
        ? available
        : ["power-saver", "balanced", "performance"]
    if (order.length <= 1) return
    var idx = order.indexOf(root.status.powerProfile)
    var next = order[(Math.max(0, idx) + (delta < 0 ? -1 : 1) + order.length) % order.length]
    root.revision += 1
    root.status = Object.assign({}, root.status, {powerProfile: next})
    enqueueWrite(["python3", "-I", root.helper, "system-power", next])
  }

  function toggleNightLight() {
    if (!root.status.nightLightAvailable) return
    var nextEnabled = !root.status.nightLightEnabled
    root.revision += 1
    root.status = Object.assign({}, root.status, {nightLightEnabled: nextEnabled})
    enqueueWrite(["python3", "-I", root.helper, "system-nightlight", nextEnabled ? "on" : "off"])
  }

  function stepBrightness(delta) {
    if (!root.status.brightnessAvailable) return
    var current = Number(root.status.brightness)
    if (!isFinite(current) || current < 0) current = 50
    var next = Math.max(10, Math.min(100, Math.round((current + (delta < 0 ? -10 : 10)) / 10) * 10))
    if (next === current) return
    root.revision += 1
    root.status = Object.assign({}, root.status, {brightness: next})
    enqueueWrite(["python3", "-I", root.helper, "system-brightness", root.output, String(next)])
  }
}
