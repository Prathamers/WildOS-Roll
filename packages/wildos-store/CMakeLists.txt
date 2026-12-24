cmake_minimum_required(VERSION 3.25)
project(wildos-store VERSION 0.1.0 LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
include(GNUInstallDirs)

find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui DBus Network Qml Quick QuickControls2)
find_package(KF6KIO REQUIRED)
find_package(KF6Service REQUIRED)
find_package(packagekitqt6 REQUIRED)
find_package(AppStreamQt 1.0 REQUIRED)
find_package(PkgConfig REQUIRED)
pkg_check_modules(FLATPAK REQUIRED IMPORTED_TARGET flatpak)

qt_standard_project_setup(REQUIRES 6.8)

qt_add_executable(wildos-store src/main.cpp)
target_compile_definitions(wildos-store PRIVATE
    WILDOS_STORE_VERSION="${PROJECT_VERSION}"
    WILDOS_STORE_DATADIR="${CMAKE_INSTALL_FULL_DATADIR}/wildos-store"
    # GLib headers use "signals" as an identifier.
    QT_NO_KEYWORDS
)

file(GLOB_RECURSE QML_SOURCES RELATIVE ${CMAKE_CURRENT_SOURCE_DIR} qml/*.qml)
set_source_files_properties(qml/components/Metrics.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)

qt_add_qml_module(wildos-store
    URI WildOS.Store
    QML_FILES ${QML_SOURCES}
    RESOURCES
        data/curated.json
        data/flathub.flatpakrepo
        data/sources/artcraft-oci.flatpakrepo
        data/heroes/contours.jpg
        data/photos/create-timeline.jpg
        data/photos/make-krita.jpg
        data/photos/play-controller.jpg
        data/photos/swap-desk.jpg
        data/heroes/dusk-hills.jpg
        data/heroes/waves-green.jpg
        data/org.wildos.store.svg
    SOURCES
        src/catalog.cpp src/catalog.h
        src/storeapp.cpp src/storeapp.h
        src/packagekitbackend.cpp src/packagekitbackend.h
        src/packagesizes.cpp src/packagesizes.h
        src/flatpakbackend.cpp src/flatpakbackend.h
        src/localpackage.cpp src/localpackage.h
        src/steaminstaller.cpp src/steaminstaller.h
        src/network.cpp src/network.h
        src/sources.cpp src/sources.h
        src/themeiconprovider.h src/timing.h
)

target_include_directories(wildos-store PRIVATE ${CMAKE_CURRENT_SOURCE_DIR}/src)

target_link_libraries(wildos-store PRIVATE
    Qt6::Gui Qt6::DBus Qt6::Network Qt6::Qml Qt6::Quick Qt6::QuickControls2
    KF6::KIOGui KF6::Service
    PK::packagekitqt6
    AppStreamQt
    PkgConfig::FLATPAK
)

install(TARGETS wildos-store RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
install(FILES data/org.wildos.store.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
install(FILES data/curated.json DESTINATION ${CMAKE_INSTALL_DATADIR}/wildos-store)
install(FILES data/org.wildos.store.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
# Apps listed in the Wild OS section before they are installed need their
# Wild OS theme icon to be here already (Ganger's package used to ship it).
install(FILES data/icons/wildos-ganger.svg data/icons/wildos-cooler.svg data/icons/wildos-games.svg DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/WildOS/scalable/apps)
install(FILES data/icons/artcraft-studio.png data/icons/artcraft-launcher.png DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/128x128/apps)
install(FILES data/60wildos-store-icons DESTINATION ${CMAKE_INSTALL_SYSCONFDIR}/apt/apt.conf.d)
install(FILES data/wildos-store-update.service data/wildos-store-update.timer data/wildos-store-prefetch.service data/wildos-store-prefetch.timer DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/user)
# Apps installed for everyone update as root, beside each account's own.
install(FILES data/wildos-store-system-update.service data/wildos-store-system-update.timer DESTINATION ${CMAKE_INSTALL_PREFIX}/lib/systemd/system)
install(PROGRAMS data/store-system-update DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)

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
