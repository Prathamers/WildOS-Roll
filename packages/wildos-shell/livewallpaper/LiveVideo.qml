import QtQuick
import QtMultimedia
import org.kde.taskmanager as TaskManager
import org.wildos.shell as Shell

// The video over the still picture it was made into, from the first frame
// on: before that, and whenever the video is closed, the picture under it
// is what shows, so there is never a black screen.
Item {
    id: root

    // The wallpaper's settings: its picture and how it fits the screen
    // (Image.fillMode, as org.kde.image keeps it).
    property string picture
    property int fit: Image.PreserveAspectCrop
    // Pixels of the screen to one of Qt's.
    property real ratio: Screen.devicePixelRatio

    readonly property bool tiled: fit === Image.Tile
    readonly property bool ownSize: tiled || fit === Image.Pad
    readonly property size videoSize: Qt.size(output.sourceRect.width / ratio, output.sourceRect.height / ratio)

    readonly property rect screen: Qt.rect(Screen.virtualX, Screen.virtualY, Screen.width, Screen.height)
    onScreenChanged: Qt.callLater(lookForWindows)

    function lookForWindows(): void {
        const rects = [];
        for (let i = 0; i < windows.count; ++i) {
            const window = windows.objectAt(i);
            if (!window || window.minimised) {
                continue;
            }
            // A maximised window stops short of the taskbar, by however
            // much that takes.
            rects.push(window.fills && window.screen === root.screen ? root.screen : window.place);
        }
        live.covered = live.hides(rects, root.screen);
    }

    clip: ownSize

    LiveWallpaper {
        id: live
        anchors.fill: parent
        picture: root.picture
        sink: output.videoSink
        splash: Shell.Session.splashShowing
        locked: Shell.Session.locked
        screenOff: Shell.Session.screensOff.indexOf(Screen.name) !== -1
        onBattery: Shell.Underglow.onBattery
        powerSaver: Shell.Session.powerSaver
        reducedMotion: Shell.Underglow.reducedMotion
    }

    VideoOutput {
        id: output

        // The picture wallpaper centres a picture kept at its own size, and
        // tiles from the top left.
        x: root.tiled ? 0 : (root.width - width) / 2
        y: root.tiled ? 0 : (root.height - height) / 2
        width: root.ownSize ? root.videoSize.width : root.width
        height: root.ownSize ? root.videoSize.height : root.height
        fillMode: root.fit === Image.PreserveAspectCrop ? VideoOutput.PreserveAspectCrop
            : root.fit === Image.PreserveAspectFit ? VideoOutput.PreserveAspectFit : VideoOutput.Stretch

        opacity: live.showing ? 1 : 0
        visible: opacity > 0
        // Out at once: what replaces the video is under it already.
        Behavior on opacity {
            enabled: live.showing
            NumberAnimation { duration: 250 }
        }
    }

    Repeater {
        model: root.tiled && live.showing && root.videoSize.width >= 1 && root.videoSize.height >= 1
            ? Math.ceil(root.width / root.videoSize.width) * Math.ceil(root.height / root.videoSize.height) - 1 : 0

        ShaderEffectSource {
            required property int index
            readonly property int columns: Math.ceil(root.width / root.videoSize.width)
            x: (index + 1) % columns * width
            y: Math.floor((index + 1) / columns) * height
            width: root.videoSize.width
            height: root.videoSize.height
            sourceItem: output
        }
    }

    TaskManager.VirtualDesktopInfo {
        id: virtualDesktops
    }

    TaskManager.ActivityInfo {
        id: activities
    }

    Instantiator {
        id: windows

        model: TaskManager.TasksModel {
            virtualDesktop: virtualDesktops.currentDesktop
            activity: activities.currentActivity
            filterByVirtualDesktop: true
            filterByActivity: true
            filterByScreen: false
            groupMode: TaskManager.TasksModel.GroupDisabled
        }
        delegate: QtObject {
            readonly property bool minimised: model.IsMinimized === true || model.IsWindow !== true
            readonly property bool fills: model.IsFullScreen === true || model.IsMaximized === true
            readonly property rect place: model.Geometry ?? Qt.rect(0, 0, 0, 0)
            readonly property rect screen: model.ScreenGeometry ?? Qt.rect(0, 0, 0, 0)
            onMinimisedChanged: Qt.callLater(root.lookForWindows)
            onFillsChanged: Qt.callLater(root.lookForWindows)
            onPlaceChanged: Qt.callLater(root.lookForWindows)
            onScreenChanged: Qt.callLater(root.lookForWindows)
        }
        // Later, so a window on its way out is no longer counted.
        onObjectAdded: Qt.callLater(root.lookForWindows)
        onObjectRemoved: Qt.callLater(root.lookForWindows)
    }
}
