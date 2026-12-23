cmake_minimum_required(VERSION 3.25)
project(wildos-ui VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(GNUInstallDirs)

option(WILDOS_UI_GALLERY "Build the gallery that shows every control in every state" ON)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Qml Quick QuickControls2 DBus ShaderTools)
find_package(KF6Config REQUIRED)
find_package(KF6WindowSystem REQUIRED)

qt_standard_project_setup(REQUIRES 6.8)

# The module is laid out in the build tree exactly as it is installed, so
# the gallery (and any app built next to it) can import it before install.
set(QT_QML_OUTPUT_DIRECTORY ${CMAKE_BINARY_DIR}/qml)

file(GLOB QML_SOURCES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} qml/*.qml qml/*.js)
set_source_files_properties(qml/Style.qml qml/Icons.qml qml/SelectionTrail.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
# Files in qml/ are listed by their bare names in the module.
foreach(file ${QML_SOURCES})
    get_filename_component(name ${file} NAME)
    set_source_files_properties(${file} PROPERTIES QT_RESOURCE_ALIAS ${name})
endforeach()

qt_add_qml_module(wildosui
    URI WildOS.UI
    VERSION 1.0
    PLUGIN_TARGET wildosui
    NO_PLUGIN_OPTIONAL
    QML_FILES ${QML_SOURCES}
    RESOURCES data/wildos-mark.svg
    SOURCES
        src/theme.cpp src/theme.h
        src/windowframe.cpp src/windowframe.h
        src/windowmemory.cpp src/windowmemory.h
        src/themeicon.cpp src/themeicon.h
        src/system.cpp src/system.h
        src/accessshortcuts.cpp src/accessshortcuts.h
        src/accesskeys.cpp src/accesskeys.h
        src/messagelog.cpp src/messagelog.h
        src/historyswipe.cpp src/historyswipe.h
        src/nopaste.cpp src/nopaste.h
        src/nopopupresize.cpp src/nopopupresize.h
        src/secretcopy.cpp src/secretcopy.h
        src/timeformat.cpp src/timeformat.h src/clockformat.h src/longdate.h
        src/regionformat.cpp src/regionformat.h src/regionlocale.h
        src/networkaddress.cpp src/networkaddress.h
        src/networktrust.cpp src/networktrust.h
        src/wiredports.cpp src/wiredports.h
        src/translations.cpp src/translations.h
        src/crashtrace.cpp
        src/smoothwheel.cpp src/itemsunder.h
        src/middleclick.cpp src/middleclick.h
)

# BoxShadow's shader, built into the plugin beside the QML that loads it.
# 120 and 150 cover the compatibility and core profiles KWin and the apps
# get, 100es and 300es the GLES drivers.
qt_add_shaders(wildosui "wildosui-shaders"
    PREFIX /qt/qml/WildOS/UI
    GLSL "100es,120,150,300es"
    NOHLSL
    NOMSL
    FILES
        shaders/boxshadow.frag
)

target_include_directories(wildosui PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
target_link_libraries(wildosui PRIVATE
    Qt6::Gui Qt6::Qml Qt6::Quick Qt6::QuickControls2 Qt6::DBus
    KF6::ConfigCore KF6::WindowSystem
)

set(WILDOS_UI_QML_DIR ${QT6_INSTALL_QML}/WildOS/UI)
install(TARGETS wildosui LIBRARY DESTINATION ${WILDOS_UI_QML_DIR})
install(FILES
    ${CMAKE_BINARY_DIR}/qml/WildOS/UI/qmldir
    ${CMAKE_BINARY_DIR}/qml/WildOS/UI/wildosui.qmltypes
    DESTINATION ${WILDOS_UI_QML_DIR})
# The installed qmldir names each script by file, and Qt reads a script it
# names from beside the qmldir, not from the copy built into the plugin, so
# one missing there fails every import of WildOS.UI: the sign-in screen,
# the taskbar and every Wild OS app.
file(GLOB QML_SCRIPTS ${CMAKE_CURRENT_SOURCE_DIR}/qml/*.js)
install(FILES ${QML_SCRIPTS} DESTINATION ${WILDOS_UI_QML_DIR})
install(FILES gallery/Gallery.qml DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos-ui)

# The same translations for scripts and services (wildos-text), and for the
# start-up screen, whose words are pictures (boot-words).
add_executable(wildos-text src/text/main.cpp src/uilanguage.h)
target_include_directories(wildos-text PRIVATE src)
target_link_libraries(wildos-text PRIVATE Qt6::Core)
install(TARGETS wildos-text RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
add_executable(boot-words src/bootwords/main.cpp src/uilanguage.h)
target_include_directories(boot-words PRIVATE src)
target_link_libraries(boot-words PRIVATE Qt6::Gui)
install(TARGETS boot-words RUNTIME DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)

if(WILDOS_UI_GALLERY)
    add_executable(wildos-ui-gallery gallery/main.cpp)
    target_link_libraries(wildos-ui-gallery PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick)
    target_compile_definitions(wildos-ui-gallery PRIVATE
        WILDOS_UI_BUILD_QML="${CMAKE_BINARY_DIR}/qml"
        WILDOS_UI_GALLERY_QML="${CMAKE_CURRENT_SOURCE_DIR}/gallery/Gallery.qml")
    add_dependencies(wildos-ui-gallery wildosui)
    install(TARGETS wildos-ui-gallery RUNTIME DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)
endif()

# Touchpad scrolling on a page with something drawn over it, with the
# events arriving in a pile as they do on a busy PC, and the regional
# formats read from what Settings writes:
# cmake -DWILDOS_UI_TESTS=ON, then ctest.
option(WILDOS_UI_TESTS "Build the tests" OFF)
if(WILDOS_UI_TESTS)
    find_package(Qt6 REQUIRED COMPONENTS Test)
    enable_testing()
    add_executable(smoothwheel-test tests/smoothwheel_test.cpp)
    target_link_libraries(smoothwheel-test PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Test)
    target_compile_definitions(smoothwheel-test PRIVATE WILDOS_UI_QML_DIR="${CMAKE_BINARY_DIR}/qml")
    add_dependencies(smoothwheel-test wildosui)
    add_test(NAME smoothwheel COMMAND smoothwheel-test)
    set_tests_properties(smoothwheel PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # KWin's side of the conversation needs a session bus of the test's own.
    add_executable(middleclick-test tests/middleclick_test.cpp)
    target_link_libraries(middleclick-test PRIVATE Qt6::Gui Qt6::Qml Qt6::Quick Qt6::DBus Qt6::Test)
    target_compile_definitions(middleclick-test PRIVATE WILDOS_UI_QML_DIR="${CMAKE_BINARY_DIR}/qml")
    add_dependencies(middleclick-test wildosui)
    add_test(NAME middleclick COMMAND dbus-run-session -- $<TARGET_FILE:middleclick-test>)
    set_tests_properties(middleclick PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    # Settings' switch reaches Style over a session bus.
    add_executable(transparency-test tests/transparency_test.cpp)
    set_target_properties(transparency-test PROPERTIES AUTOMOC ON)
    target_link_libraries(transparency-test PRIVATE Qt6::Gui Qt6::Qml Qt6::Test KF6::ConfigCore)
    target_compile_definitions(transparency-test PRIVATE WILDOS_UI_QML_DIR="${CMAKE_BINARY_DIR}/qml")
    add_dependencies(transparency-test wildosui)
    add_test(NAME transparency COMMAND dbus-run-session -- $<TARGET_FILE:transparency-test>)
    set_tests_properties(transparency PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen")

    add_executable(regionformat-test tests/regionformat_test.cpp src/regionformat.cpp src/timeformat.cpp)
    set_target_properties(regionformat-test PROPERTIES AUTOMOC ON)
    target_include_directories(regionformat-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(regionformat-test PRIVATE Qt6::Qml Qt6::DBus Qt6::Test KF6::ConfigCore)
    add_test(NAME regionformat COMMAND regionformat-test)

    add_executable(networkaddress-test tests/networkaddress_test.cpp src/networkaddress.cpp)
    set_target_properties(networkaddress-test PROPERTIES AUTOMOC ON)
    target_include_directories(networkaddress-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_link_libraries(networkaddress-test PRIVATE Qt6::Qml Qt6::Test)
    add_test(NAME networkaddress COMMAND networkaddress-test)

    add_executable(wiredports-test tests/wiredports_test.cpp src/wiredports.cpp)
    set_target_properties(wiredports-test PROPERTIES AUTOMOC ON)
    target_include_directories(wiredports-test PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)
    target_compile_definitions(wiredports-test PRIVATE MOCK_NM="${CMAKE_CURRENT_SOURCE_DIR}/tests/mock_networkmanager.py")
    target_link_libraries(wiredports-test PRIVATE Qt6::Qml Qt6::DBus Qt6::Test)
    add_test(NAME wiredports COMMAND wiredports-test)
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
