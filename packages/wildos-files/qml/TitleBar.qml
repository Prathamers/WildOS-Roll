pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Shapes
import QtQuick.Window
import WildOS.Files
import WildOS.UI as UI

// The 42px title bar with the tabs in it, as in Windows 11 File Explorer:
// a tab per folder, + for another, the window buttons on the right, and
// the empty part for dragging the window.
Item {
    id: bar

    required property var view
    property var frame: null
    readonly property bool maximised: titleBar.maximised

    height: Metrics.titleHeight

    readonly property real step: tabs.tabWidth + tabs.spacing
    readonly property real activeX: tabs.x + titleBar.contentX + bar.view.currentIndex * step + activeSlide

    // A tab being dragged along the strip: which one, how far it has
    // moved and where it would land. The others slide aside to make room,
    // and nothing moves in the view's list until it is let go.
    property int dragFrom: -1
    property real dragShift: 0
    readonly property int dragTo: dragFrom < 0 ? -1 : Math.max(0, Math.min(bar.view.tabs.length - 1, Math.round(dragFrom + dragShift / step)))
    // Where a tab from another window would go, while one is held over
    // this strip.
    property int gapAt: -1
    readonly property bool sliding: dragFrom >= 0 || gapAt >= 0
    // Off for a moment after a drag between windows, so a handler left
    // holding a pointer that went away lets go.
    property bool handlersOn: true
    // Set while a let-go tab is put in its new place, which builds the
    // tabs again: sliding them back first would only flicker.
    property bool settling: false

    function slideFor(i) {
        if (dragFrom >= 0) {
            if (i === dragFrom) {
                return dragShift;
            }
            if (dragFrom < dragTo && i > dragFrom && i <= dragTo) {
                return -step;
            }
            if (dragTo < dragFrom && i >= dragTo && i < dragFrom) {
                return step;
            }
            return 0;
        }
        return gapAt >= 0 && i >= gapAt ? step : 0;
    }

    // The current tab's own slide, kept in step with it so the cut-out
    // below moves with the tab.
    property real activeSlide: slideFor(bar.view.currentIndex)
    Behavior on activeSlide {
        enabled: !bar.settling && bar.view.currentIndex !== bar.dragFrom
        NumberAnimation { duration: UI.Style.reducedMotion ? 0 : 150; easing.type: Easing.OutCubic }
    }

    function beginDrag(tab, press) {
        const window = bar.Window.window;
        if (bar.view.tabs.length === 1) {
            // As on Windows, the only tab is the window: it moves the
            // window, and can drop it on another window's tabs.
            if (window.visibility === Window.Maximized) {
                window.startSystemMove();
            } else {
                const at = tab.mapToItem(null, press.x, press.y);
                TabDrag.dragWindow(bar.view, bar.view.tabs[0], Qt.point(at.x, at.y));
            }
            return;
        }
        dragShift = 0;
        dragFrom = tab.index;
    }

    function dragMoved(tab, press, t) {
        if (dragFrom < 0) {
            return;
        }
        // Pulled off the strip, the tab becomes a window of its own, held
        // where it was held in the tab, in the new window's first tab.
        if (Math.abs(t.y) > tabs.height * 0.75) {
            const model = bar.view.tabs[dragFrom];
            dragFrom = -1;
            dragShift = 0;
            const grab = Qt.point(1 + titleBar.contentX + tabs.x + Math.min(press.x, 210), 1 + tabs.y + press.y);
            TabDrag.tearOff(bar.view, model, grab);
            return;
        }
        dragShift = Math.max(-dragFrom * step, Math.min((bar.view.tabs.length - 1 - dragFrom) * step, t.x));
    }

    function endDrag() {
        if (dragFrom < 0) {
            return;
        }
        const from = dragFrom;
        const to = dragTo;
        settling = true;
        dragFrom = -1;
        dragShift = 0;
        bar.view.moveTab(from, to);
        Qt.callLater(() => bar.settling = false);
    }

    function slotAt(x) {
        return Math.max(0, Math.min(bar.view.tabs.length, Math.round(x / step)));
    }

    Connections {
        target: TabDrag
        function onFinished() {
            bar.gapAt = -1;
            bar.handlersOn = false;
            Qt.callLater(() => bar.handlersOn = true);
        }
    }

    // One fill for the bar with the current tab cut out of it. The tab's own
    // sheet is the navigation row's fill, so tab and row read as one piece
    // and no part of the bar is filled twice.
    Shape {
        anchors.fill: parent
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            fillColor: Metrics.titleBar
            strokeColor: "transparent"
            strokeWidth: 0
            fillRule: ShapePath.OddEvenFill

            PathSvg {
                path: {
                    const w = bar.width;
                    const h = bar.height;
                    const r = bar.maximised ? 0 : UI.Style.windowRadius - 1;
                    let d = "M0 " + h + "V" + r;
                    if (r > 0) {
                        d += "A" + r + " " + r + " 0 0 1 " + r + " 0";
                    }
                    d += "H" + (w - r);
                    if (r > 0) {
                        d += "A" + r + " " + r + " 0 0 1 " + w + " " + r;
                    }
                    d += "V" + h + "Z";
                    if (bar.view.tabs.length > 0) {
                        const x = bar.activeX;
                        const t = h - tabs.height;
                        const k = 10;
                        d += "M" + x + " " + h + "V" + (t + k)
                            + "A" + k + " " + k + " 0 0 1 " + (x + k) + " " + t
                            + "H" + (x + tabs.tabWidth - k)
                            + "A" + k + " " + k + " 0 0 1 " + (x + tabs.tabWidth) + " " + (t + k)
                            + "V" + h + "Z";
                    }
                    return d;
                }
            }
        }
    }

    UI.TitleBar {
        id: titleBar

        // Where the middle of the bar starts, for the cut-out above.
        readonly property real contentX: 16

        anchors.fill: parent
        frame: bar.frame
        onMiddleClicked: bar.view.newTab()

        UI.TabBar {
            id: tabs

            // File Explorer's first tab sits 8px from the window's edge,
            // closer than a title would.
            x: -8
            anchors.bottom: parent.bottom
            width: parent.width + 8
            room: bar.width - 190
            currentIndex: bar.view.currentIndex
            // The bar follows the view and never leads it: the tabs are built
            // again when one opens or closes, and the bar then picks the
            // first, which took you there from a tab you were still in.
            onCurrentIndexChanged: Qt.callLater(follow)
            onCountChanged: Qt.callLater(follow)
            function follow() {
                setCurrentIndex(bar.view.currentIndex);
            }
            onNewTabRequested: bar.view.newTab()
            // Files slides its tabs itself and lets them leave the window.
            reorderable: false
            onContextMenuRequested: (index, x, y) => bar.view.openTabMenu(index, tabs, x, y)

            Repeater {
                model: bar.view.tabs

                delegate: UI.TabButton {
                    id: tab

                    required property var modelData
                    required property int index
                    property real slide: bar.slideFor(index)

                    Behavior on slide {
                        enabled: !bar.settling && tab.index !== bar.dragFrom
                        NumberAnimation { duration: UI.Style.reducedMotion ? 0 : 150; easing.type: Easing.OutCubic }
                    }
                    transform: Translate { x: tab.slide }
                    z: index === bar.dragFrom ? 1 : 0
                    previewHover: fileDrop.containsDrag

                    text: modelData.title
                    themeIcon: modelData.iconName
                    // The container only checks a tab that exists when its
                    // index is set; tabs come and go with the folders.
                    checked: index === bar.view.currentIndex
                    onPressed: bar.view.currentIndex = index
                    // A screen reader clicks without a press.
                    onClicked: bar.view.currentIndex = index
                    onCloseRequested: bar.view.closeTab(index)

                    DragHandler {
                        target: null
                        enabled: bar.handlersOn
                        acceptedButtons: Qt.LeftButton
                        onActiveChanged: {
                            if (active) {
                                bar.beginDrag(tab, centroid.pressPosition);
                            } else {
                                bar.endDrag();
                            }
                        }
                        // Measured in the window: the tab itself moves with
                        // the drag, so its own coordinates would too.
                        onCentroidChanged: if (active) bar.dragMoved(tab, centroid.pressPosition, Qt.point(centroid.scenePosition.x - centroid.scenePressPosition.x, centroid.scenePosition.y - centroid.scenePressPosition.y))
                    }

                    // Files held over a tab show its folder after a moment;
                    // let go on the tab, they go into its folder, as in
                    // File Explorer.
                    DropArea {
                        id: fileDrop
                        anchors.fill: parent
                        keys: ["text/uri-list"]
                        onEntered: showFolder.restart()
                        onExited: showFolder.stop()
                        onDropped: drop => {
                            showFolder.stop();
                            bar.view.dropUrls(drop, tab.modelData.url);
                        }

                        Timer {
                            id: showFolder
                            interval: 500
                            onTriggered: bar.view.currentIndex = tab.index
                        }
                    }
                }
            }
        }

        // Between two flat tabs, a short rule, as on Windows 11. It goes
        // away next to the current or a hovered tab.
        Repeater {
            model: Math.max(0, bar.view.tabs.length - 1)

            delegate: Rectangle {
                required property int index
                readonly property var leftTab: tabs.itemAt(index)
                readonly property var rightTab: tabs.itemAt(index + 1)
                visible: !bar.sliding && leftTab && rightTab && !leftTab.checked && !leftTab.hovered && !rightTab.checked && !rightTab.hovered
                x: tabs.x + (index + 1) * (tabs.tabWidth + tabs.spacing) - tabs.spacing / 2 - 0.5
                y: tabs.y + (tabs.height - 5 - height) / 2 + 3
                width: 1
                height: 16
                color: Metrics.separator
            }
        }

        // A tab dragged from another window opens a gap where it would go.
        DropArea {
            x: tabs.x
            width: Math.max(0, bar.view.tabs.length * bar.step + 40)
            height: parent.height
            keys: [TabDrag.mimeType]
            onEntered: drag => {
                if (!TabDrag.accepts(bar.view)) {
                    drag.accepted = false;
                    return;
                }
                bar.gapAt = bar.slotAt(drag.x);
            }
            onPositionChanged: drag => bar.gapAt = bar.slotAt(drag.x)
            onExited: bar.gapAt = -1
            onDropped: drop => {
                const at = bar.slotAt(drop.x);
                bar.gapAt = -1;
                drop.accept(Qt.MoveAction);
                TabDrag.land(bar.view, at);
            }
        }
    }
}
