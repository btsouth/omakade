# Background daemon idle footprint, CPU quietness, and clean shutdown baseline guard.
omakade_python_test(omakade_sessiond_footprint
  SCRIPT SessiondFootprintTests.py
  ARGS $<TARGET_FILE:omakade-sessiond>
  TIMEOUT 30)
