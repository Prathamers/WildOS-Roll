# WildOS.ScreenSavers: the savers themselves and what they read, shared by
# the screen saver in KWin (../effect) and the previews in Settings.
find_package(Qt6 6.8 REQUIRED COMPONENTS Core Gui Qml Quick DBus ShaderTools)
find_package(KF6Config REQUIRED)

set_source_files_properties(Savers.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
# Imported by file from the savers that use it, not as a type of the module:
# listed in qmldir, Qt looks for it on disk beside the qmldir.
set_source_files_properties(Palettes.js PROPERTIES QT_QML_SKIP_QMLDIR_ENTRY TRUE)

qt_add_qml_module(wildosscreensavers
    URI WildOS.ScreenSavers
    VERSION 1.0
    PLUGIN_TARGET wildosscreensavers
    OUTPUT_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/WildOS/ScreenSavers
    SOURCES
        settings.cpp settings.h
        temperatures.cpp temperatures.h
        pictures.cpp pictures.h
        devicescale.cpp devicescale.h
        strandfield.cpp strandfield.h
        strands.cpp strands.h
    QML_FILES
        Savers.qml
        Saver.qml
        SaverBase.qml
        SaverClock.qml
        HeavyEffect.qml
        Palettes.js
        BlobsSaver.qml
        AuroraSaver.qml
        MistSaver.qml
        HiveSaver.qml
        WarpSaver.qml
        MatrixSaver.qml
        SunsetSaver.qml
        DriftSaver.qml
        NightSkySaver.qml
        ContoursSaver.qml
        TideSaver.qml
        WildSaver.qml
        PhotoSaver.qml
        WallpapersSaver.qml
        PicturesSaver.qml
        BlankSaver.qml
)

# Integer hashing (warp, matrix) needs GLSL 1.30 or later. A compatibility
# profile context, which is what KWin and Settings get on NVIDIA, only asks
# for 140, 130 or 120 and draws nothing if none is baked, so 130 and 140 are
# here as well as the core and ES versions. Nothing here runs on Direct3D or
# Metal.
qt_add_shaders(wildosscreensavers "wildosscreensavers-shaders"
    PREFIX /qt/qml/WildOS/ScreenSavers
    GLSL "130,140,150,300es,330"
    NOHLSL
    NOMSL
    FILES
        shaders/blobs.frag
        shaders/hive.frag
        shaders/warp.frag
        shaders/matrix.frag
        shaders/mark.frag
        shaders/floor.frag
        shaders/sunset.frag
        shaders/nightsky.frag
        shaders/contours.frag
        shaders/tide.frag
        shaders/strands.vert
        shaders/strands.frag
)

target_link_libraries(wildosscreensavers PRIVATE Qt6::Core Qt6::Gui Qt6::Qml Qt6::Quick Qt6::DBus KF6::ConfigCore)

set(SAVERS_QML_DIR ${QT6_INSTALL_QML}/WildOS/ScreenSavers)
install(TARGETS wildosscreensavers LIBRARY DESTINATION ${SAVERS_QML_DIR})
install(FILES ${CMAKE_CURRENT_BINARY_DIR}/WildOS/ScreenSavers/qmldir DESTINATION ${SAVERS_QML_DIR})
