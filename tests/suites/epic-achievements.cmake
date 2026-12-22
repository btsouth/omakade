# Epic Games achievements: the sign-in, token refresh, achievement replies and their cache,
# all from fixtures with a fake network and an in-memory keyring.
omakade_test_executable(omakade_epic_achievements_tests
  SOURCES EpicAchievementsTests.cpp
  DEFINITIONS OMAKADE_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/fixtures"
  TIMEOUT 30)
