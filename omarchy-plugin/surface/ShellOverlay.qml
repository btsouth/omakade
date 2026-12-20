import Quickshell
import Quickshell.Wayland
import qs.Ui

// Omarchy's own overlay surface. Shells without OverlayWindow fail to load
// this file, and Guide.qml falls back to LayerOverlay.qml. Its placement API
// changed in 4.6; Guide.qml's placeSurface() drives both.
OverlayWindow {
  property bool focusPrimed: false
  WlrLayershell.namespace: "omakade-guide"
  // Keep Exclusive on single-monitor setups; on multi-monitor desktops, prime with Exclusive
  // briefly on open then settle on OnDemand so other monitors remain clickable and typeable.
  shownKeyboardFocus: shown
    ? ((focusPrimed && Quickshell.screens.length > 1) ? WlrKeyboardFocus.OnDemand : WlrKeyboardFocus.Exclusive)
    : WlrKeyboardFocus.None
}
