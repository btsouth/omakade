# The installed tree enables no service for every account, its units start the binaries from
# the configured prefix, OmaStore's services run binaries the package ships, and the bundled
# plugin's manifest carries the package's version and license. Every relative link in the
# installed docs opens. The package has no omakade-uitest, and omakade reads none of its options
# and links none of its code.
omakade_python_test(omakade_package_layout
  SCRIPT PackageLayoutTests.py
  ARGS ${CMAKE_COMMAND} ${CMAKE_BINARY_DIR} ${PROJECT_VERSION} ${CMAKE_INSTALL_LIBDIR} ${CMAKE_INSTALL_DATADIR}
    ${CMAKE_INSTALL_FULL_BINDIR} ${PROJECT_SOURCE_DIR} "${CMAKE_NM}"
    "$<JOIN:$<TARGET_OBJECTS:omakade-uitest>,|>" "${CMAKE_OBJDUMP}"
  TIMEOUT 120)
