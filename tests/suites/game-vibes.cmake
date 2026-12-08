# Game Vibes: the scanner, the window session that follows its browser window, and the stop,
# guide and Game Mode paths that close that window and never signal a process.
qt_add_executable(omakade_game_vibes_tests GameVibesTests.cpp)
target_link_libraries(omakade_game_vibes_tests PRIVATE omakade_core Qt6::Test Qt6::Qml)
target_compile_definitions(omakade_game_vibes_tests PRIVATE OMAKADE_SOURCE_DIR="${PROJECT_SOURCE_DIR}")
add_test(NAME omakade_game_vibes_tests COMMAND omakade_game_vibes_tests)
set_tests_properties(omakade_game_vibes_tests PROPERTIES TIMEOUT 60)

# Game Vibes games are listed in both libraries, drawn from their small icons, and labelled
# Keyboard in couch views when they read no controller.
omakade_app_test(omakade_game_vibes_desktop_render
  TIMEOUT 20
  ARGS --render-overlay=game-vibes --render-size=1380x880
       --render-screenshot=${CMAKE_CURRENT_BINARY_DIR}/game-vibes-desktop.png)
omakade_app_test(omakade_game_vibes_couch_render
  TIMEOUT 20
  ARGS --couch --render-overlay=game-vibes --render-size=1380x880
       --render-screenshot=${CMAKE_CURRENT_BINARY_DIR}/game-vibes-couch.png)
