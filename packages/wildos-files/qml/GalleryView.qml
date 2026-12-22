pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Window
import WildOS.Files
import WildOS.UI as UI

// Gallery, as on Windows 11: the collection's pictures and videos as large
// tiles, newest first, under a heading for each month, with a timeline of
// the years down the right edge to jump through them. Only the rows on
// screen are made, and each picture is a thumbnail made on demand, so a
// collection of tens of thousands scrolls like a short one.
FocusScope {
    id: gallery

    required property var folder
    required property var view
    readonly property real gap: 4
    readonly property real wanted: ({ "xlarge": 300, "large": 200, "icons": 140, "small": 96 })[folder ? folder.viewMode : "large"] ?? 200
    readonly property real usable: Math.max(0, list.width - timeline.width - 8)
    readonly property int perRow: Math.max(1, Math.floor((usable + gap) / (wanted + gap)))
    readonly property real tile: Math.max(32, Math.floor((usable - (perRow - 1) * gap) / perRow))
    // One size of thumbnail per bucket, so tiles that differ by a pixel
    // share the cached picture.
    readonly property int thumbSize: tile * Screen.devicePixelRatio <= 256 ? 256 : 512
    property real keptY: 0

    function columns() {
        return perRow;
    }

    function pageRows() {
        return Math.max(1, Math.floor(list.height / layout.rowHeight) - 1) * perRow;
    }

    function itemRect(row) {
        const at = layout.rowForItem(row);
        const item = at >= 0 ? list.itemAtIndex(at) : null;
        if (!item) {
            return Qt.rect(0, 0, 0, 0);
        }
        const p = item.mapToItem(gallery, (row - item.first) * (tile + gap), 0);
        return Qt.rect(p.x, p.y, tile, tile);
    }

    // Gallery has no renaming in place; F2 is left alone here.
    function startRename(row) {
    }

    Keys.onPressed: event => view.handleKey(event, gallery)

    GalleryLayout {
        id: layout
        folder: gallery.folder
        columns: gallery.perRow
        headerHeight: Math.ceil(UI.Style.px(15) * 1.3) + 30
        rowHeight: gallery.tile + gallery.gap
        // New photos arriving lay the list out again; the view stays on
        // the month it was showing.
        onModelAboutToBeReset: gallery.keptY = list.contentY
        onModelReset: Qt.callLater(() => list.contentY = Math.max(0, Math.min(gallery.keptY, layout.contentHeight - list.height)))
    }

    Connections {
        target: gallery.folder
        function onCurrentIndexChanged() {
            const at = layout.rowForItem(gallery.folder.currentIndex);
            if (at >= 0 && !gallery.view.pointSelecting) {
                list.positionViewAtIndex(at, ListView.Contain);
            }
        }
        function onUrlChanged() {
            gallery.keptY = 0;
            list.positionViewAtBeginning();
        }
    }

    ListView {
        id: list
        // Every key goes to FilesView.handleKey, as in the other views.
        keyNavigationEnabled: false
        x: 14
        y: 4
        width: parent.width - 20
        height: parent.height - 4
        clip: true
        model: layout
        boundsBehavior: Flickable.StopAtBounds
        reuseItems: true
        cacheBuffer: Math.round(layout.rowHeight * 2)
        Accessible.role: Accessible.List
        Accessible.name: gallery.folder ? gallery.folder.title : ""

        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            acceptedModifiers: Qt.ControlModifier
            onWheel: event => gallery.view.wheelLayout(event)
        }

        Background {
            view: gallery.view
            target: gallery
            parent: list.contentItem
            width: list.width
            height: Math.max(list.height, list.contentHeight)
            z: -1
            rowsIn: function(rect) {
                return layout.itemsIn(rect.x, rect.y, rect.width, rect.height, gallery.tile + gallery.gap, gallery.tile);
            }
        }

        delegate: Item {
            id: line

            required property bool header
            required property string title
            required property int first
            required property int count

            width: gallery.usable
            height: header ? layout.headerHeight : layout.rowHeight

            UI.Label {
                visible: line.header
                anchors.bottom: parent.bottom
                anchors.bottomMargin: 10
                x: 2
                width: parent.width - 4
                text: line.title
                font.pixelSize: UI.Style.px(15)
                font.weight: UI.Style.weightSemiBold
                Accessible.role: Accessible.Heading
            }

            Repeater {
                model: line.header ? 0 : line.count

                delegate: Item {
                    id: slot

                    required property int index
                    readonly property int row: line.first + index
                    readonly property var info: layout.item(row)

                    x: index * (gallery.tile + gallery.gap)
                    width: gallery.tile
                    height: gallery.tile

                    ItemBase {
                        id: tile

                        anchors.fill: parent
                        view: gallery.view
                        index: slot.row
                        name: slot.info.name ?? ""
                        fileName: slot.info.fileName ?? ""
                        iconName: slot.info.iconName ?? ""
                        url: slot.info.url ?? ""
                        isDir: false
                        isDrive: false
                        col2: slot.info.col2 ?? ""
                        col3: slot.info.col3 ?? ""
                        sizeText: slot.info.sizeText ?? ""
                        selected: !!gallery.folder && gallery.folder.selectionRevision >= 0 && gallery.folder.isSelected(slot.row)
                        preview: slot.info.preview ?? false
                        modified: slot.info.modified ?? 0
                        faded: slot.info.faded ?? false
                        subtitle: ""
                        usage: -1
                        group: slot.info.group ?? ""
                        collapsed: false
                        extra: []
                        corner: 4
                        Accessible.name: qsTr("%1, %2").arg(tile.name).arg(tile.col2)

                        Rectangle {
                            anchors.fill: parent
                            radius: 4
                            color: UI.Style.surfaceTile
                            visible: thumb.status !== Image.Ready
                        }

                        FileIcon {
                            anchors.centerIn: parent
                            visible: thumb.status !== Image.Ready
                            size: Math.round(gallery.tile * 0.4)
                            iconName: tile.iconName
                        }

                        Image {
                            id: thumb
                            anchors.fill: parent
                            asynchronous: true
                            cache: true
                            fillMode: Image.PreserveAspectCrop
                            sourceSize: Qt.size(gallery.thumbSize, gallery.thumbSize)
                            source: tile.preview ? "image://thumb/" + tile.modified + "/" + encodeURIComponent(tile.url.toString()) : ""
                            smooth: true
                            mipmap: true
                            opacity: tile.faded ? 0.5 : 1
                        }

                        // Videos say so in the corner, as on Windows.
                        Rectangle {
                            visible: (slot.info.mimeType ?? "").startsWith("video/")
                            x: 6
                            y: parent.height - height - 6
                            width: 24
                            height: 18
                            radius: 4
                            color: Qt.rgba(0, 0, 0, 0.55)
                            UI.Icon {
                                anchors.centerIn: parent
                                name: "play"
                                size: 11
                                strokeWidth: 2
                                color: "white"
                            }
                        }

                        Rectangle {
                            anchors.fill: parent
                            radius: 4
                            color: tile.selected ? Qt.alpha(UI.Style.accent, 0.18) : tile.highlighted ? Qt.rgba(1, 1, 1, 0.08) : "transparent"
                            border.width: tile.selected ? 2 : 0
                            border.color: UI.Style.accent
                        }

                        ItemCheck {
                            owner: tile
                            x: 6
                            y: 6
                            z: 2
                        }
                    }
                }
            }
        }
    }

    // The timeline: the years down the right edge, placed where their
    // photos are in the list. Hovering says which month is there; a click
    // or a drag goes to it.
    Item {
        id: timeline

        readonly property var marks: {
            const out = [];
            const all = layout.timeline;
            const total = Math.max(1, layout.contentHeight);
            let lastY = -100;
            for (let i = 0; i < all.length; ++i) {
                if (i > 0 && all[i].year === all[i - 1].year) {
                    continue;
                }
                const y = all[i].y / total * (timeline.height - 20);
                // Years crowded together show only the first of them.
                if (y - lastY >= 20) {
                    out.push({ year: all[i].year, y: y });
                    lastY = y;
                }
            }
            return out;
        }
        property real pointerY: -1
        readonly property var hoverMonth: {
            if (pointerY < 0 || layout.timeline.length === 0) {
                return null;
            }
            const target = pointerY / Math.max(1, height) * layout.contentHeight;
            let found = layout.timeline[0];
            for (const m of layout.timeline) {
                if (m.y <= target) {
                    found = m;
                } else {
                    break;
                }
            }
            return found;
        }

        function jump(y) {
            const month = hoverMonth;
            if (month) {
                list.contentY = Math.max(0, Math.min(month.y, layout.contentHeight - list.height));
            }
        }

        anchors.right: parent.right
        anchors.rightMargin: 6
        y: list.y + 4
        width: 46
        height: list.height - 8
        visible: layout.contentHeight > list.height
        Accessible.role: Accessible.ScrollBar
        Accessible.name: qsTr("Timeline")

        // Where the list is now.
        Rectangle {
            x: parent.width - 4
            y: list.contentY / Math.max(1, layout.contentHeight) * parent.height
            width: 3
            height: Math.max(16, list.height / Math.max(1, layout.contentHeight) * parent.height)
            radius: 1.5
            color: area.containsMouse || area.pressed ? UI.Style.accent : UI.Style.scrollThumb
        }

        Repeater {
            model: timeline.marks
            delegate: UI.Label {
                required property var modelData
                x: timeline.width - width - 9
                y: modelData.y
                text: modelData.year
                font.pixelSize: UI.Style.px(11)
                color: UI.Style.inkMuted
            }
        }

        MouseArea {
            id: area
            anchors.fill: parent
            hoverEnabled: true
            preventStealing: true
            onPositionChanged: mouse => {
                timeline.pointerY = Math.max(0, Math.min(height, mouse.y));
                if (pressed) {
                    timeline.jump();
                }
            }
            onExited: if (!pressed) timeline.pointerY = -1
            onPressed: mouse => {
                timeline.pointerY = mouse.y;
                timeline.jump();
            }
            onReleased: if (!containsMouse) timeline.pointerY = -1
        }

        // The month under the pointer, beside the timeline.
        Rectangle {
            visible: timeline.hoverMonth !== null
            x: -width - 6
            y: Math.max(0, Math.min(timeline.height - height, timeline.pointerY - height / 2))
            width: monthLabel.implicitWidth + 20
            height: monthLabel.implicitHeight + 10
            radius: UI.Style.radiusXs
            color: UI.Style.surfaceRaised
            border.width: 1
            border.color: UI.Style.borderMenu

            UI.Label {
                id: monthLabel
                anchors.centerIn: parent
                text: timeline.hoverMonth ? timeline.hoverMonth.title : ""
                font.weight: UI.Style.weightMedium
            }
        }
    }

    EmptyState {
        anchors.fill: list
        folder: gallery.folder
    }
}
