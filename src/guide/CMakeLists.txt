# Files in this folder default to omakade_guide_runtime, the guard's library. Resident
# guide files go into omakade_guide_resident so omakade-sessiond links only the guide
# runtime and tracking libraries instead of the whole GUI core library.
omakade_add_directory_sources(omakade_guide_runtime
  TO omakade-guide-guard
    guard.cpp
  # The Guide button listener builds its own copy of the client.
  TO omakade-guide-button
    GuideClient.cpp GuideClient.h
  # Resident and shared in-game guide backend (used by omakade-sessiond and omakade).
  TO omakade_guide_resident
    GuideClient.cpp GuideClient.h
    GuideEnvironment.cpp GuideEnvironment.h
    GuidePlugin.cpp GuidePlugin.h
    InGameGuide.cpp InGameGuide.h
    PlayModes.cpp PlayModes.h
    ResidentGuide.cpp ResidentGuide.h
  # GUI-host adapter for InGameGuide (used only by the app and its tests).
  TO omakade_core
    InGameGuideHost.cpp)
