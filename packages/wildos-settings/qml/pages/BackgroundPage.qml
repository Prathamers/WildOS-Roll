import QtQuick
import QtCore
import QtQuick.Dialogs
import QtQuick.Layouts
import org.kde.plasma.private.battery
import WildOS.Settings
import WildOS.UI as UI

// Background: every installed wallpaper, or a photo or video of your own.
// Changes apply straight away. With a different wallpaper in dark mode, the two
// cards at the top say which one the pictures below are for.
PageScroll {
    id: page

    property bool forLight: System.lightMode

    readonly property bool videoShown: System.modeWallpapers
        ? System.isVideoWallpaper(System.lightWallpaper) || System.isVideoWallpaper(System.darkWallpaper)
        : System.isVideoWallpaper(System.wallpaper)
    // What to expect of a video, or why it stands still.
    readonly property string videoNote: !videoShown ? "" : System.softwareGraphics()
        ? qsTr("This PC has no graphics card in use, so your video shows as a still picture.")
        : UI.Style.reducedMotion ? qsTr("Your video shows as a still picture because animations are turned off.")
        : qsTr("Your video plays without sound and pauses when you can't see it.")

    function choose(path) {
        if (System.modeWallpapers) {
            System.setModeWallpaper(forLight, path);
        } else {
            System.setWallpaper(path);
        }
    }

    BatteryControlModel {
        id: battery
    }

    Notice {
        id: notice

        Connections {
            target: System
            function onVideoRefused(onNetwork) {
                if (onNetwork) {
                    notice.show(qsTr("This video is in a network folder"), qsTr("Copy it to this PC first, then choose it again."), true);
                } else {
                    notice.show(qsTr("This video can't be played"), qsTr("Your background stays as it was. An MP4 or WebM video usually works."), true);
                }
                page.contentY = 0;
            }
            function onWallpaperChanged() {
                notice.hide();
            }
            // Another video is being tried.
            function onPreparingVideoChanged() {
                if (System.preparingVideo) {
                    notice.hide();
                }
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: !System.modeWallpapers
        spacing: 20

        Preview {
            Layout.preferredWidth: 320
            Layout.preferredHeight: 190
        }

        ColumnLayout {
            Layout.fillWidth: true
            Layout.alignment: Qt.AlignVCenter
            spacing: 8

            UI.Label {
                Layout.fillWidth: true
                text: qsTr("Your background")
                size: 15
                font.weight: UI.Style.weightSemiBold
            }

            UI.Label {
                Layout.fillWidth: true
                text: page.videoShown ? page.videoNote
                    : qsTr("Pictures look best when they are darker at the bottom, so the taskbar sits comfortably.")
                color: UI.Style.inkMuted
                wrapMode: Text.Wrap
                elide: Text.ElideNone
            }

            Flow {
                Layout.fillWidth: true
                Layout.topMargin: 6
                spacing: 8

                UI.Button {
                    text: qsTr("Choose a photo")
                    iconName: "image"
                    onClicked: photoDialog.open()
                }

                UI.Button {
                    text: qsTr("Choose a video")
                    iconName: "video"
                    busy: System.preparingVideo
                    onClicked: videoDialog.open()
                }
            }
        }
    }

    RowLayout {
        Layout.fillWidth: true
        visible: System.modeWallpapers
        spacing: 12

        Repeater {
            model: [
                { light: true, name: qsTr("Light mode"), wallpaper: System.lightWallpaper },
                { light: false, name: qsTr("Dark mode"), wallpaper: System.darkWallpaper }
            ]

            UI.ChoiceCard {
                id: modeCard
                required property var modelData
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                Layout.maximumWidth: 360
                title: modelData.name
                showIndicator: true
                checkable: false
                checked: page.forLight === modelData.light
                onClicked: page.forLight = modelData.light

                DesktopPreview {
                    Layout.fillWidth: true
                    Layout.preferredHeight: width * 0.5
                    wallpaper: modeCard.modelData.wallpaper
                    sketch: false
                    Accessible.ignored: true
                }
            }
        }
    }

    UI.Label {
        Layout.fillWidth: true
        visible: System.modeWallpapers && page.videoShown
        text: page.videoNote
        color: UI.Style.inkMuted
        wrapMode: Text.Wrap
        elide: Text.ElideNone
    }

    UI.Card {
        Layout.fillWidth: true
        visible: page.videoShown && battery.hasInternalBatteries && battery.hasCumulative

        UI.SettingRow {
            width: parent.width
            title: qsTr("Pause on battery")
            description: qsTr("Your video also stands still in battery saver")
            status: pauseToggle.checked ? qsTr("On") : qsTr("Off")

            UI.Toggle {
                id: pauseToggle
                anchors.verticalCenter: parent.verticalCenter
                checked: System.config("wildosrc", "LiveWallpaper", "PauseOnBattery", true)
                Accessible.name: qsTr("Pause on battery")
                onToggled: System.setConfig("wildosrc", "LiveWallpaper", "PauseOnBattery", checked)
            }
        }
    }

    UI.Card {
        Layout.fillWidth: true

        UI.SettingRow {
            width: parent.width
            title: qsTr("Use a different wallpaper in dark mode")
            description: System.modeWallpapers && System.slideshow ? qsTr("Waits while your wallpaper changes automatically")
                : qsTr("Your wallpaper changes when the theme goes from light to dark and back")
            status: System.modeWallpapers ? qsTr("On") : qsTr("Off")

            UI.Toggle {
                anchors.verticalCenter: parent.verticalCenter
                checked: System.modeWallpapers
                Accessible.name: qsTr("Use a different wallpaper in dark mode")
                onToggled: {
                    System.setModeWallpapers(checked);
                    page.forLight = Qt.binding(() => System.lightMode);
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        RowLayout {
            Layout.fillWidth: true

            SectionTitle {
                Layout.fillWidth: true
                text: qsTr("Pictures")
            }

            UI.Button {
                visible: System.modeWallpapers
                text: qsTr("Choose a photo")
                iconName: "image"
                onClicked: photoDialog.open()
            }

            UI.Button {
                visible: System.modeWallpapers
                text: qsTr("Choose a video")
                iconName: "video"
                busy: System.preparingVideo
                onClicked: videoDialog.open()
            }
        }

        WallpaperGrid {
            current: !System.modeWallpapers ? System.wallpaper : page.forLight ? System.lightWallpaper : System.darkWallpaper
            onPicked: path => page.choose(path)
        }
    }

    FileDialog {
        id: photoDialog
        title: qsTr("Choose a photo")
        nameFilters: [qsTr("Pictures (*.jpg *.jpeg *.png *.webp)")]
        currentFolder: StandardPaths.writableLocation(StandardPaths.PicturesLocation)
        onAccepted: page.choose(selectedFile.toString())
    }

    FileDialog {
        id: videoDialog
        title: qsTr("Choose a video")
        nameFilters: [qsTr("Videos") + " (*.mp4 *.m4v *.mov *.webm *.mkv *.avi *.mpg *.mpeg *.ogv *.wmv)"]
        currentFolder: StandardPaths.writableLocation(StandardPaths.MoviesLocation)
        onAccepted: System.setVideoWallpaper(page.forLight, selectedFile.toString())
    }
}
