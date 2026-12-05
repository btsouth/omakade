import Quickshell.Wayland
import qs.Ui

// Omarchy's own overlay surface. Shells without OverlayWindow fail to load
// this file, and Guide.qml falls back to LayerOverlay.qml. Its placement API
// changed in 4.6; Guide.qml's placeSurface() drives both.
OverlayWindow {
  WlrLayershell.namespace: "omakade-guide"
}
