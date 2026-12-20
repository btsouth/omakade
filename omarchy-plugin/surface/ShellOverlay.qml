import Quickshell.Wayland
import qs.Ui

// Omarchy's own overlay surface. Shells without OverlayWindow fail to load
// this file, and Guide.qml falls back to LayerOverlay.qml. Its placement API
// changed in 4.6; Guide.qml's placeSurface() drives both.
OverlayWindow {
  property bool focusPrimed: false
  WlrLayershell.namespace: "omakade-guide"
  // Prime with Exclusive on open so the guide grabs focus even from pointer-locked
  // fullscreen games, then settle on OnDemand so other monitors remain clickable and typeable.
  shownKeyboardFocus: shown
    ? (focusPrimed ? WlrKeyboardFocus.OnDemand : WlrKeyboardFocus.Exclusive)
    : WlrKeyboardFocus.None
}
