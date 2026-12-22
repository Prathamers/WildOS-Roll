cmake_minimum_required(VERSION 3.25)
project(wildos-overlays VERSION 0.1.0 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(GNUInstallDirs)

find_package(ECM REQUIRED NO_MODULE)
list(APPEND CMAKE_MODULE_PATH ${ECM_MODULE_PATH})

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Widgets DBus Qml Quick QuickControls2 Sql WaylandClient)
find_package(KF6WindowSystem REQUIRED)
find_package(KF6GuiAddons REQUIRED)
find_package(KF6DBusAddons REQUIRED)
find_package(KF6Config REQUIRED)
find_package(LayerShellQt REQUIRED)
find_package(PlasmaWaylandProtocols REQUIRED)
find_package(WaylandScanner REQUIRED)
find_package(Wayland REQUIRED COMPONENTS Client)
find_package(Python3 REQUIRED COMPONENTS Interpreter)

qt_standard_project_setup(REQUIRES 6.8)

# The pieces both the shell (toasts, on-screen displays) and the apps below
# need: placing a window on a screen edge above everything, and the state of
# Caps Lock and Num Lock.
qt_add_qml_module(wildosoverlays
    URI org.wildos.overlays
    VERSION 1.0
    PLUGIN_TARGET wildosoverlays
    NO_PLUGIN_OPTIONAL
    OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml/org/wildos/overlays
    SOURCES
        plugin/overlayplacement.cpp plugin/overlayplacement.h
        plugin/maindisplay.cpp plugin/maindisplay.h
        plugin/keystate.cpp plugin/keystate.h
        plugin/mediakeys.cpp plugin/mediakeys.h
        plugin/shellwindow.cpp plugin/shellwindow.h
)
qt6_generate_wayland_protocol_client_sources(wildosoverlays FILES
    ${PLASMA_WAYLAND_PROTOCOLS_DIR}/kde-output-order-v1.xml
    ${PLASMA_WAYLAND_PROTOCOLS_DIR}/keystate.xml
)
target_include_directories(wildosoverlays PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/plugin ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(wildosoverlays PRIVATE
    Qt6::Gui Qt6::DBus Qt6::Qml Qt6::Quick Qt6::WaylandClient Wayland::Client
    KF6::WindowSystem KF6::GuiAddons KF6::ConfigCore LayerShellQt::Interface
)
set(OVERLAYS_QML_DIR ${QT6_INSTALL_QML}/org/wildos/overlays)
install(TARGETS wildosoverlays LIBRARY DESTINATION ${OVERLAYS_QML_DIR})
install(FILES
    ${CMAKE_BINARY_DIR}/qml/org/wildos/overlays/qmldir
    ${CMAKE_BINARY_DIR}/qml/org/wildos/overlays/wildosoverlays.qmltypes
    DESTINATION ${OVERLAYS_QML_DIR})

# Ctrl+V on behalf of the clipboard and emoji panel, through KWin's fake
# input.
add_library(wildosoverlays-wayland STATIC common/fakekeyboard.cpp common/fakekeyboard.h)
qt6_generate_wayland_protocol_client_sources(wildosoverlays-wayland FILES
    ${PLASMA_WAYLAND_PROTOCOLS_DIR}/fake-input.xml
)
target_include_directories(wildosoverlays-wayland PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/common ${CMAKE_CURRENT_BINARY_DIR})
target_link_libraries(wildosoverlays-wayland PUBLIC Qt6::Gui Qt6::WaylandClient Wayland::Client)
set_target_properties(wildosoverlays-wayland PROPERTIES POSITION_INDEPENDENT_CODE ON)

# Win+V and Win+full stop.
add_custom_command(
    OUTPUT ${CMAKE_CURRENT_BINARY_DIR}/emoji.json
    COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tools/make-emoji.py
        /usr/share/unicode/emoji/emoji-test.txt
        /usr/share/unicode/cldr/common/annotations/en.xml
        /usr/share/unicode/cldr/common/annotationsDerived/en.xml
        ${CMAKE_CURRENT_BINARY_DIR}/emoji.json
    DEPENDS tools/make-emoji.py
    COMMENT "Building the emoji list from Unicode and CLDR data")

# The clipboard panel is a library: wildos-clipboard runs it on its own,
# and wildos-session loads it as a part beside the other helpers, so the
# two share one Qt Quick engine and its memory.
qt_add_library(wildos-clipboard-core SHARED clipboard/clipboardcore.cpp clipboard/clipboardcore.h)
file(GLOB CLIPBOARD_QML RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} clipboard/qml/*.qml)
foreach(file ${CLIPBOARD_QML})
    get_filename_component(name ${file} NAME)
    set_source_files_properties(${file} PROPERTIES QT_RESOURCE_ALIAS ${name})
endforeach()
qt_add_qml_module(wildos-clipboard-core
    URI WildOS.Clipboard
    NO_PLUGIN
    QML_FILES ${CLIPBOARD_QML}
    SOURCES
        clipboard/panelapp.cpp clipboard/panelapp.h
        clipboard/secretwiper.cpp clipboard/secretwiper.h
        clipboard/linkedclipboard.cpp clipboard/linkedclipboard.h
        clipboard/pins.cpp clipboard/pins.h
        clipboard/history.cpp clipboard/history.h
        clipboard/filethumbs.cpp clipboard/filethumbs.h
        clipboard/emojimodel.cpp clipboard/emojimodel.h
)
set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/emoji.json PROPERTIES QT_RESOURCE_ALIAS emoji.json)
qt_add_resources(wildos-clipboard-core emojidata PREFIX /wildos FILES ${CMAKE_CURRENT_BINARY_DIR}/emoji.json)
target_include_directories(wildos-clipboard-core PUBLIC ${CMAKE_CURRENT_SOURCE_DIR}/clipboard)
target_link_libraries(wildos-clipboard-core PUBLIC
    Qt6::Widgets Qt6::DBus Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::Sql
    KF6::DBusAddons KF6::GuiAddons KF6::ConfigCore KF6::WindowSystem
    wildosoverlays-wayland
)
# A private library, beside its two users only.
set(WILDOS_PRIVATE_LIBDIR ${CMAKE_INSTALL_LIBDIR}/wildos)
set(WILDOS_SESSION_PARTS_DIR ${CMAKE_INSTALL_LIBDIR}/wildos-session)
install(TARGETS wildos-clipboard-core LIBRARY DESTINATION ${WILDOS_PRIVATE_LIBDIR} NAMELINK_SKIP)

qt_add_executable(wildos-clipboard clipboard/main.cpp)
target_link_libraries(wildos-clipboard PRIVATE wildos-clipboard-core)
set_target_properties(wildos-clipboard PROPERTIES INSTALL_RPATH ${CMAKE_INSTALL_FULL_LIBDIR}/wildos)

add_library(wildos-session-clipboard MODULE clipboard/part.cpp)
target_link_libraries(wildos-session-clipboard PRIVATE wildos-clipboard-core)
set_target_properties(wildos-session-clipboard PROPERTIES
    OUTPUT_NAME clipboard PREFIX "" AUTOMOC ON
    INSTALL_RPATH ${CMAKE_INSTALL_FULL_LIBDIR}/wildos)
install(TARGETS wildos-session-clipboard LIBRARY DESTINATION ${WILDOS_SESSION_PARTS_DIR})

install(TARGETS wildos-clipboard RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES
    data/org.wildos.clipboard.desktop
    DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/klipperrc DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/xdg)
# Plasma reads the on-screen display from its shell package only; this shim
# there loads the Wild OS one from the look-and-feel package.
install(FILES shell-osd/Osd.qml DESTINATION ${CMAKE_INSTALL_DATADIR}/plasma/shells/org.kde.plasma.desktop/contents/osd)

# cmake -DWILDOS_OVERLAYS_TESTS=ON, then ctest. The history test loads
# Klipper's model from plasma-workspace, WildOS.UI and the shell's module, so
# it runs where Wild OS is installed.
option(WILDOS_OVERLAYS_TESTS "Build the unit tests" OFF)
if(WILDOS_OVERLAYS_TESTS)
    find_package(Qt6 6.8 REQUIRED COMPONENTS Test)
    enable_testing()
    foreach(name filethumbs history)
        qt_add_executable(${name}-test tests/${name}_test.cpp)
        target_link_libraries(${name}-test PRIVATE wildos-clipboard-core Qt6::Test)
        add_test(NAME ${name} COMMAND ${name}-test)
    endforeach()
    set_tests_properties(history PROPERTIES SKIP_RETURN_CODE 77)
    # For wildos-link's tests/linked-clipboard.sh.
    qt_add_executable(copier tests/copier.cpp)
    target_link_libraries(copier PRIVATE Qt6::Gui KF6::GuiAddons)
endif()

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
