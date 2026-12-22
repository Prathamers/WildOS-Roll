import QtQuick
import WildOS.UI as UI

// The desktop preview from Personalisation, or with lockScreen set, the
// lock screen: the picture with what Personalisation > Lock screen puts over
// it, laid out as the lock screen lays it out.
DesktopPreview {
    id: preview

    property bool lockScreen: false
    // The LockScreenCard whose choices are drawn.
    property var parts: null

    sketch: !lockScreen

    Connections {
        target: preview.parts
        ignoreUnknownSignals: true
        function onWeatherSaved() {
            if (weather.item !== null) {
                weather.item.read();
            }
        }
    }

    Column {
        visible: preview.lockScreen
        anchors.horizontalCenter: parent.horizontalCenter
        y: 24
        spacing: 2

        Row {
            anchors.horizontalCenter: parent.horizontalCenter
            spacing: 10

            UI.Label {
                visible: preview.parts === null || preview.parts.date
                text: Qt.locale(qsTr("en_GB")).toString(new Date(), UI.RegionFormat.weekdayAndDay)
                size: 11
                color: UI.Style.inkOnWallpaper
            }

            // The lock screen's own, at half its size, so there is nothing
            // here either when it has no reading to show.
            Item {
                visible: weather.item !== null && weather.item.present
                width: weather.width / 2
                height: weather.height / 2

                Loader {
                    id: weather
                    active: preview.lockScreen && preview.parts !== null && preview.parts.weather
                    transformOrigin: Item.TopLeft
                    scale: 0.5
                    source: "file:///usr/share/plasma/look-and-feel/org.wildos.desktop/contents/lockscreen/components/LockWeather.qml"
                    onLoaded: item.availableWidth = 280
                }
            }
        }

        UI.Label {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: preview.parts === null || preview.parts.clock
            text: UI.TimeFormat.withoutMarker(new Date())
            size: 40
            font.weight: UI.Style.weightLight
            color: UI.Style.inkOnWallpaper
        }

        // Notifications: a pill, or cards with something written on them.
        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: preview.parts !== null && preview.parts.notifications === "quiet"
            width: 58
            height: 13
            radius: height / 2
            color: UI.Style.glassOnWallpaper
            border.width: 1
            border.color: UI.Style.borderOnWallpaper

            Row {
                anchors.centerIn: parent
                spacing: 4
                Rectangle { width: 5; height: 5; radius: 2; color: UI.Style.inkOnWallpaper }
                Rectangle { width: 30; height: 3; radius: 1.5; y: 1; color: UI.Style.inkOnWallpaperMuted }
            }
        }

        Rectangle {
            anchors.horizontalCenter: parent.horizontalCenter
            visible: preview.parts !== null && preview.parts.notifications === "full"
            width: 104
            height: 24
            radius: 6
            color: UI.Style.glassOnWallpaperField
            border.width: 1
            border.color: UI.Style.borderOnWallpaper

            Row {
                anchors.left: parent.left
                anchors.leftMargin: 7
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6
                Rectangle { width: 7; height: 7; radius: 2; color: UI.Style.inkOnWallpaper }
                Column {
                    spacing: 3
                    Rectangle { width: 40; height: 3; radius: 1.5; color: UI.Style.inkOnWallpaper }
                    Rectangle { width: 72; height: 3; radius: 1.5; color: UI.Style.inkOnWallpaperMuted }
                }
            }
        }
    }

    Rectangle {
        visible: preview.lockScreen && preview.parts !== null && preview.parts.media
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 14
        width: 84
        height: 18
        radius: 6
        color: UI.Style.glassOnWallpaperField
        border.width: 1
        border.color: UI.Style.borderOnWallpaper

        Row {
            anchors.centerIn: parent
            spacing: 6
            Rectangle { width: 34; height: 3; radius: 1.5; anchors.verticalCenter: parent.verticalCenter; color: UI.Style.inkOnWallpaper }
            UI.Glyph { width: 9; height: 9; color: UI.Style.inkOnWallpaper; path: ""; fillPath: "M6 4h4v16H6zM14 4h4v16h-4z" }
        }
    }

    Row {
        visible: preview.lockScreen && preview.parts !== null
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        anchors.margins: 12
        spacing: 4

        Rectangle {
            visible: preview.parts !== null && preview.parts.network
            width: 18
            height: 18
            radius: 9
            color: UI.Style.glassOnWallpaper
            border.width: 1
            border.color: UI.Style.borderOnWallpaper
            UI.Icon { anchors.centerIn: parent; name: "wifi"; size: 9; color: UI.Style.inkOnWallpaper }
        }

        Rectangle {
            visible: preview.parts !== null && preview.parts.battery && preview.parts.hasBattery
            width: 26
            height: 18
            radius: 9
            color: UI.Style.glassOnWallpaper
            border.width: 1
            border.color: UI.Style.borderOnWallpaper
            UI.Icon { anchors.centerIn: parent; name: "battery"; size: 11; color: UI.Style.inkOnWallpaper }
        }
    }
}
