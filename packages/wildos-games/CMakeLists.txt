cmake_minimum_required(VERSION 3.25)
project(wildos-games VERSION 0.1.6 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
include(GNUInstallDirs)

find_package(PkgConfig REQUIRED)
find_package(OpenSSL REQUIRED COMPONENTS Crypto)
# Omakade's Game Mode controls sit on a layer-shell surface above a full screen game.
find_package(LayerShellQt REQUIRED)
pkg_check_modules(SDL3 REQUIRED IMPORTED_TARGET sdl3)
pkg_check_modules(LIBZSTD REQUIRED IMPORTED_TARGET libzstd)
pkg_check_modules(LIBSECRET REQUIRED IMPORTED_TARGET libsecret-1)
pkg_check_modules(LIBZIP REQUIRED IMPORTED_TARGET libzip)
pkg_check_modules(WAYLAND_CLIENT REQUIRED IMPORTED_TARGET wayland-client)
pkg_check_modules(WAYLAND_PROTOCOLS REQUIRED wayland-protocols)

# Keeps the screen on while a game runs, since a controller alone does not. The rules that
# use these names are in engine/src/CMakeLists.txt.
find_program(WAYLAND_SCANNER wayland-scanner REQUIRED)
pkg_get_variable(WAYLAND_PROTOCOLS_DIR wayland-protocols pkgdatadir)
set(OMAKADE_IDLE_INHIBIT ON)
set(OMAKADE_IDLE_INHIBIT_XML "${WAYLAND_PROTOCOLS_DIR}/unstable/idle-inhibit/idle-inhibit-unstable-v1.xml")
set(OMAKADE_PROTOCOL_DIR "${CMAKE_CURRENT_BINARY_DIR}/wayland-protocols")
file(MAKE_DIRECTORY "${OMAKADE_PROTOCOL_DIR}")
set(OMAKADE_IDLE_INHIBIT_HEADER "${OMAKADE_PROTOCOL_DIR}/idle-inhibit-unstable-v1-client-protocol.h")
set(OMAKADE_IDLE_INHIBIT_SOURCE "${OMAKADE_PROTOCOL_DIR}/idle-inhibit-unstable-v1-protocol.c")

find_package(Qt6 6.8 REQUIRED COMPONENTS Concurrent Core DBus Gui Network Qml Quick QuickControls2 Sql Widgets)
qt_standard_project_setup(REQUIRES 6.8)

include(CTest)
if(BUILD_TESTING)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
endif()

# Omakade's engine, and through it app/CMakeLists.txt, the interface.
add_subdirectory(engine/src)
if(BUILD_TESTING)
    add_subdirectory(engine/tests)
    add_subdirectory(tests)
endif()

install(TARGETS omakade omakade-sessiond omakade-guide-button omakade-guide-guard
    RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES engine/resources/sessiond-profiles.json DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos-games)
foreach(unit wildos-games-sessiond wildos-games-guide-button)
    configure_file(engine/packaging/${unit}.service.in packaging/${unit}.service @ONLY)
    install(FILES "${CMAKE_CURRENT_BINARY_DIR}/packaging/${unit}.service" DESTINATION lib/systemd/user)
endforeach()

install(FILES data/org.wildos.games.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/org.wildos.games.metainfo.xml DESTINATION ${CMAKE_INSTALL_DATADIR}/metainfo)
install(FILES data/wildos-games.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
install(FILES engine/COPYRIGHT engine/resources/consoles/ARTWORK.md engine/resources/consoles/GENERATION.json
    DESTINATION ${CMAKE_INSTALL_DATADIR}/doc/wildos-games)

# Translations: i18n/<package>_<lang>.ts, compiled to .qm and loaded by
# WildOS.UI for the language chosen in Settings.
find_package(Qt6 REQUIRED COMPONENTS LinguistTools)
file(GLOB TS_FILES ${CMAKE_CURRENT_SOURCE_DIR}/i18n/*.ts)
set(QM_FILES)
foreach(ts ${TS_FILES})
    get_filename_component(name ${ts} NAME_WE)
    set(qm ${CMAKE_CURRENT_BINARY_DIR}/i18n/${name}.qm)
    add_custom_command(OUTPUT ${qm}
        COMMAND ${CMAKE_COMMAND} -E make_directory ${CMAKE_CURRENT_BINARY_DIR}/i18n
        COMMAND Qt6::lrelease -silent ${ts} -qm ${qm}
        DEPENDS ${ts} VERBATIM)
    list(APPEND QM_FILES ${qm})
endforeach()
add_custom_target(translations ALL DEPENDS ${QM_FILES})
install(FILES ${QM_FILES} DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos/translations)
