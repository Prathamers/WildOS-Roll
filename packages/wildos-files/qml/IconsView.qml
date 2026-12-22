pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import WildOS.Files
import WildOS.UI as UI

// Every layout from the View menu except Details and Content, as on
// Windows: extra large, large and medium icons (the design's 100 by 108
// tiles with 58px icons and an 8px gap), small icons in rows, a list that
// flows down in columns, and tiles with the type and size. This computer's
// drives show as wide tiles with a space bar in Tiles.
FocusScope {
    id: icons

    required property var folder
    required property var view
    property string mode: "icons"
    property int renameRow: -1

    readonly property bool flowDown: mode === "list"
    readonly property bool vertical: mode === "xlarge" || mode === "large" || mode === "icons"
    readonly property bool driveTiles: mode === "tiles" && folder && folder.kind === "computer"
    readonly property real lineSmall: Math.ceil(UI.Style.px(12) * 1.3)
    readonly property real lineBody: Math.ceil(UI.Style.px(13) * 1.3)
    readonly property real iconSize: ({ "xlarge": 256, "large": 96, "icons": 58, "small": 16, "list": 16, "tiles": driveTiles ? 40 : 48 })[mode] ?? 58
    readonly property real tileWidth: ({ "xlarge": 272, "large": 140, "icons": 100, "small": 236, "list": 248, "tiles": 260 })[mode] ?? 100
    readonly property real tileHeight: {
        if (vertical) {
            // The icon, a 6px gap, two lines of name and the padding.
            return Math.max(({ "xlarge": 304, "large": 150, "icons": 108 })[mode], iconSize + 6 + 2 * lineSmall + 18);
        }
        if (mode === "tiles") {
            return Math.max(72, lineBody + 2 * lineSmall + 18);
        }
        return Math.max(Settings.compactView ? 20 : 26, lineBody + (Settings.compactView ? 4 : 8));
    }
    // List and Small icons: rows closer together in Compact view.
    readonly property real gap: !vertical && mode !== "tiles" && Settings.compactView ? 2 : 8

    function startRename(row) {
        grid.positionViewAtIndex(row, GridView.Contain);
        renameRow = row;
    }

    function rowsPerColumn() {
        return Math.max(1, Math.floor(grid.height / grid.cellHeight));
    }

    // Up and Down move by this many items, Left and Right by across().
    function columns() {
        return flowDown ? 1 : Math.max(1, Math.floor(grid.width / grid.cellWidth));
    }

    function across() {
        return flowDown ? rowsPerColumn() : 1;
    }

    function pageRows() {
        return flowDown ? rowsPerColumn() : Math.max(1, Math.floor(grid.height / grid.cellHeight) - 1) * columns();
    }

    function itemRect(row) {
        const item = grid.itemAtIndex(row);
        return item ? item.mapToItem(icons, 0, 0, item.width, item.height) : Qt.rect(0, 0, 0, 0);
    }

    function cellAt(i) {
        if (flowDown) {
            const rows = rowsPerColumn();
            return Qt.point(Math.floor(i / rows) * grid.cellWidth, (i % rows) * grid.cellHeight);
        }
        const cols = columns();
        return Qt.point((i % cols) * grid.cellWidth, Math.floor(i / cols) * grid.cellHeight);
    }

    Keys.onPressed: event => view.handleKey(event, icons)

    Connections {
        target: icons.folder
        function onCurrentIndexChanged() {
            if (icons.folder.currentIndex >= 0 && !icons.view.pointSelecting) {
                grid.positionViewAtIndex(icons.folder.currentIndex, GridView.Contain);
            }
        }
        function onUrlChanged() {
            icons.renameRow = -1;
            grid.positionViewAtBeginning();
        }
        function onModelReset() {
            icons.renameRow = -1;
        }
    }

    GridView {
        id: grid
        // Renaming focuses a text box inside the view, which leaves the view
        // holding focus afterwards; its own arrow keys would then move a
        // selection of its own instead of the folder's (#135). Every key goes
        // to FilesView.handleKey.
        keyNavigationEnabled: false
        x: 14
        y: icons.vertical ? 12 : 8
        width: parent.width - 28
        height: parent.height - y - (icons.flowDown ? 8 : 0)
        flow: icons.flowDown ? GridView.FlowTopToBottom : GridView.FlowLeftToRight
        // 8 px between tiles, so a selected tile's highlight keeps clear of
        // its neighbours.
        cellWidth: icons.tileWidth + 8
        cellHeight: icons.tileHeight + icons.gap
        clip: true
        model: icons.folder
        boundsBehavior: Flickable.StopAtBounds
        reuseItems: true
        bottomMargin: icons.flowDown ? 0 : 12
        ScrollBar.vertical: UI.ScrollBar {
            visible: !icons.flowDown
        }
        ScrollBar.horizontal: UI.ScrollBar {
            visible: icons.flowDown
            orientation: Qt.Horizontal
        }
        Accessible.role: Accessible.List
        Accessible.name: icons.folder ? icons.folder.title : ""

        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            acceptedModifiers: Qt.ControlModifier
            onWheel: event => icons.view.wheelLayout(event)
        }

        // List flows down in columns, so it scrolls sideways, and a view
        // that only scrolls sideways ignores an ordinary wheel (#431). A
        // notch moves it by one column. A touchpad's sideways swipe still
        // goes to the view itself.
        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            acceptedModifiers: Qt.NoModifier
            enabled: icons.flowDown && grid.contentWidth > grid.width
            onWheel: event => {
                const step = event.pixelDelta.y || event.angleDelta.y / 120 * grid.cellWidth;
                grid.contentX = Math.max(0, Math.min(grid.contentWidth - grid.width, grid.contentX - step));
            }
        }

        Background {
            view: icons.view
            target: icons
            parent: grid.contentItem
            width: Math.max(grid.width, grid.contentWidth)
            height: Math.max(grid.height, grid.contentHeight + 12)
            z: -1
            rowsIn: function(rect) {
                const rows = [];
                for (let i = 0; i < grid.count; ++i) {
                    const p = icons.cellAt(i);
                    if (p.x + icons.tileWidth >= rect.x && p.x <= rect.x + rect.width
                            && p.y + icons.tileHeight >= rect.y && p.y <= rect.y + rect.height) {
                        rows.push(i);
                    }
                }
                return rows;
            }
        }

        delegate: ItemBase {
            id: tile

            view: icons.view
            // A delegate waiting in the reuse pool has index -1, which is
            // also "nothing being renamed".
            renaming: icons.renameRow >= 0 && icons.renameRow === index
            corner: icons.vertical || icons.mode === "tiles" ? 8 : 6
            nameLabel: icons.vertical ? tileName : icons.driveTiles && tile.isDrive ? driveName : rowName
            width: icons.tileWidth
            height: icons.tileHeight

            Rectangle {
                anchors.fill: parent
                radius: tile.corner
                color: tile.selected ? UI.Style.accentSelected : tile.highlighted ? UI.Style.surfaceHover : "transparent"
                border.width: tile.selected ? 1 : 0
                border.color: UI.Style.accentBorderStrong
            }

            Column {
                visible: icons.vertical
                // From the top, as in Windows: centred, a one-line name sat
                // its icon lower than a two-line one, so a row of folders
                // stepped up and down with the length of their names. The
                // tile has room for two lines; a shorter name leaves the
                // space below it. Half of tileHeight's 18px padding.
                anchors.top: parent.top
                anchors.topMargin: 9
                anchors.horizontalCenter: parent.horizontalCenter
                width: parent.width - 8
                spacing: 6

                FileIcon {
                    anchors.horizontalCenter: parent.horizontalCenter
                    size: icons.iconSize
                    iconName: tile.iconName
                    url: tile.url
                    preview: tile.preview && icons.vertical
                    stamp: tile.modified
                    faded: tile.faded
                }

                UI.Label {
                    id: tileName
                    font.underline: tile.underlined
                    // The item shows the whole name itself (ItemBase).
                    tipWhenTruncated: false
                    visible: !tile.renaming
                    width: parent.width
                    horizontalAlignment: Text.AlignHCenter
                    wrapMode: Text.Wrap
                    maximumLineCount: 2
                    elide: Text.ElideRight
                    font.pixelSize: UI.Style.px(12)
                    lineHeight: 1.1
                    text: tile.name
                    color: tile.selected ? UI.Style.inkStrong : UI.Style.ink
                }

                Loader {
                    active: tile.renaming && icons.vertical
                    visible: active
                    width: parent.width + 6
                    anchors.horizontalCenter: parent.horizontalCenter
                    sourceComponent: RenameField {
                        original: tile.name
                        isFolder: tile.isDir
                        fileName: tile.fileName
                        multiLine: true
                        onCommit: text => icons.commitRename(tile, text)
                        onCancel: icons.cancelRename()
                    }
                }
            }

            Item {
                visible: !icons.vertical && !(icons.driveTiles && tile.isDrive)
                anchors.fill: parent

                FileIcon {
                    id: rowIcon
                    // Small icons and List keep the check box beside the
                    // icon rather than over it.
                    x: icons.mode === "tiles" ? 10 : 6 + (Settings.itemCheckBoxes ? 24 : 0)
                    anchors.verticalCenter: parent.verticalCenter
                    size: icons.iconSize
                    iconName: tile.iconName
                    url: tile.url
                    preview: tile.preview && icons.mode === "tiles"
                    stamp: tile.modified
                    faded: tile.faded
                }

                Column {
                    anchors.left: rowIcon.right
                    anchors.leftMargin: icons.mode === "tiles" ? 10 : 8
                    anchors.right: parent.right
                    anchors.rightMargin: 8
                    anchors.verticalCenter: parent.verticalCenter

                    UI.Label {
                        id: rowName
                        font.underline: tile.underlined
                        // The item shows the whole name itself (ItemBase).
                        tipWhenTruncated: false
                        visible: !tile.renaming
                        width: parent.width
                        text: tile.name
                        color: tile.selected ? UI.Style.inkStrong : UI.Style.ink
                    }

                    Loader {
                        active: tile.renaming && !icons.vertical
                        visible: active
                        width: parent.width
                        sourceComponent: RenameField {
                            original: tile.name
                            isFolder: tile.isDir
                            fileName: tile.fileName
                            onCommit: text => icons.commitRename(tile, text)
                            onCancel: icons.cancelRename()
                        }
                    }

                    UI.Label {
                        visible: icons.mode === "tiles" && text.length > 0
                        width: parent.width
                        text: tile.col3
                        font.pixelSize: UI.Style.px(12)
                        color: UI.Style.inkMuted
                    }

                    UI.Label {
                        visible: icons.mode === "tiles" && text.length > 0
                        width: parent.width
                        text: tile.sizeText
                        font.pixelSize: UI.Style.px(12)
                        color: UI.Style.inkMuted
                    }
                }
            }

            Item {
                visible: icons.driveTiles && tile.isDrive
                anchors.fill: parent

                FileIcon {
                    id: driveIcon
                    x: 12
                    anchors.verticalCenter: parent.verticalCenter
                    size: icons.iconSize
                    iconName: tile.iconName
                }

                Column {
                    anchors.left: driveIcon.right
                    anchors.leftMargin: 12
                    anchors.right: parent.right
                    anchors.rightMargin: 14
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 5

                    UI.Label {
                        id: driveName
                        font.underline: tile.underlined
                        // The item shows the whole name itself (ItemBase).
                        tipWhenTruncated: false
                        width: parent.width
                        text: tile.name
                        color: tile.selected ? UI.Style.inkStrong : UI.Style.ink
                    }

                    Rectangle {
                        visible: tile.usage >= 0
                        width: parent.width
                        height: 6
                        radius: 3
                        color: UI.Style.surfaceTrack
                        Rectangle {
                            width: Math.max(height, parent.width * Math.max(0, Math.min(1, tile.usage)))
                            height: parent.height
                            radius: 3
                            color: tile.usage > 0.9 ? UI.Style.warning : UI.Style.accent
                        }
                    }

                    UI.Label {
                        width: parent.width
                        text: tile.subtitle
                        font.pixelSize: UI.Style.px(12)
                        color: UI.Style.inkMuted
                    }
                }
            }

            ItemCheck {
                owner: tile
                x: icons.vertical || icons.mode === "tiles" ? 5 : 4
                y: icons.vertical || icons.mode === "tiles" ? 5 : (parent.height - height) / 2
            }
        }
    }

    function commitRename(tile, text) {
        renameRow = -1;
        FileOps.rename(tile.url, tile.fileName, tile.isDir, text);
        forceActiveFocus();
    }

    function cancelRename() {
        renameRow = -1;
        forceActiveFocus();
    }

    EmptyState {
        anchors.fill: grid
        folder: icons.folder
    }
}
