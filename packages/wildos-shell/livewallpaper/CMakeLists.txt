# WildOS.LiveWallpaper: a video as the desktop's wallpaper. A module of its
# own, so plasmashell loads Qt Multimedia only for someone who has one. The
# picture wallpaper (../wallpaper/plasma-image) puts LiveVideo over the still
# picture that live-wallpaper made from the video.
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Qml Quick DBus Multimedia)
find_package(KF6Config REQUIRED)
find_package(PkgConfig REQUIRED)
# The one Qt Multimedia decodes with.
pkg_check_modules(AVUTIL REQUIRED IMPORTED_TARGET libavutil)

qt_add_qml_module(wildoslivewallpaper
    URI WildOS.LiveWallpaper
    VERSION 1.0
    PLUGIN_TARGET wildoslivewallpaper
    OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/WildOS/LiveWallpaper
    SOURCES
        livepicture.cpp livepicture.h
        rules.cpp rules.h
        crashguard.cpp crashguard.h
        sharedvideo.cpp sharedvideo.h
        livewallpaper.cpp livewallpaper.h
    QML_FILES
        LiveVideo.qml
)
target_link_libraries(wildoslivewallpaper PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::Multimedia KF6::ConfigCore PkgConfig::AVUTIL)

set(LIVE_QML_DIR ${QT6_INSTALL_QML}/WildOS/LiveWallpaper)
install(TARGETS wildoslivewallpaper LIBRARY DESTINATION ${LIVE_QML_DIR})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/WildOS/LiveWallpaper/qmldir DESTINATION ${LIVE_QML_DIR})

# Makes the still picture, and tries a video before plasmashell opens it.
add_executable(live-wallpaper main.cpp livepicture.cpp livepicture.h)
set_target_properties(live-wallpaper PROPERTIES AUTOMOC ON)
target_link_libraries(live-wallpaper PRIVATE Qt6::Core Qt6::Gui Qt6::DBus Qt6::Multimedia)
install(TARGETS live-wallpaper RUNTIME DESTINATION ${CMAKE_INSTALL_PREFIX}/libexec/wildos)
