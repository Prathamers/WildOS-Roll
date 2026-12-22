pragma Singleton

import QtQuick

// The savers, in the order Settings lists them: each one's id (as written to
// wildosrc), name and the file that draws it.
QtObject {
    readonly property var list: [
        { id: "wallpapers", name: qsTr("Wallpapers"), file: "WallpapersSaver.qml",
          description: qsTr("A slow drift across the wallpapers that come with Wild OS, each one fading into the next.") },
        { id: "wild", name: qsTr("Wild OS"), file: "WildSaver.qml",
          description: qsTr("The W in glass, standing on a grid that runs to the horizon. Points of light lap its outline, and every so often the whole mark lights up.") },
        { id: "aurora", name: qsTr("Aurora"), file: "AuroraSaver.qml",
          description: qsTr("Soft colour that moves like light through fog.") },
        { id: "mist", name: qsTr("Mist"), file: "MistSaver.qml",
          description: qsTr("Pale colour drifting on a near-white screen, for rooms and themes where a black screen looks wrong.") },
        { id: "matrix", name: qsTr("Matrix"), file: "MatrixSaver.qml",
          description: qsTr("Falling green code.") },
        { id: "hive", name: qsTr("Hive"), file: "HiveSaver.qml",
          description: qsTr("A honeycomb of moving colour with the PC's temperatures in the middle, as on Cooler's Hive face.") },
        { id: "warp", name: qsTr("Warp"), file: "WarpSaver.qml",
          description: qsTr("Beams of light flying out from a dark centre, as on the Overclock theme's Warp wallpaper.") },
        { id: "sunset", name: qsTr("Sunset"), file: "SunsetSaver.qml",
          description: qsTr("A slow drive towards a setting sun, over a grid that runs to the horizon.") },
        { id: "drift", name: qsTr("Drift"), file: "DriftSaver.qml",
          description: qsTr("Fine strands of light following a slow current.") },
        { id: "nightsky", name: qsTr("Night sky"), file: "NightSkySaver.qml",
          description: qsTr("The Milky Way over a mountain lake, turning slowly, with the odd shooting star.") },
        { id: "contours", name: qsTr("Contours"), file: "ContoursSaver.qml",
          description: qsTr("Map contour lines shifting slowly on a pale screen.") },
        { id: "tide", name: qsTr("Tide"), file: "TideSaver.qml",
          description: qsTr("Open sea under a low moon, with its light broken up on the water.") },
        { id: "pictures", name: qsTr("Your pictures"), file: "PicturesSaver.qml",
          description: qsTr("The same slow drift as Wallpapers, through a folder of your own pictures.") },
        { id: "blank", name: qsTr("Blank"), file: "BlankSaver.qml",
          description: qsTr("A black screen.") }
    ]

    function find(id: string): var {
        return list.find(s => s.id === id) || list[0];
    }
}
