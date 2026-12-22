pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import WildOS.Files
import WildOS.UI as UI
import "columns.js" as Columns

// The details view of FilesDetails.dc.html: Name, Date modified, Type and
// Size columns, 38px rows. Headers sort and a right click on them adds
// more columns. As in File Explorer, dragging the line after a header sizes
// that column, double-clicking it fits the column to its contents, and
// rows can be grouped under headers that fold away.
// Home is this view with Quick access above the rows.
FocusScope {
    id: details

    required property var folder
    required property var view
    property int renameRow: -1
    readonly property bool home: !!folder && folder.kind === "home"
    // Groups and Home's sections put headers between the rows.
    readonly property bool sectioned: !!folder && (folder.grouped || home)
    readonly property int columnCount: folder ? folder.columnTitles.length : 4
    readonly property var columnKeys: Columns.keys(columnCount, folder ? folder.extraColumns : [])
    // The widths while a line between headers is being dragged; they are
    // kept in Settings when it is let go.
    property var dragWidths: null
    readonly property real checkGap: Settings.itemCheckBoxes ? 26 : 0
    readonly property real innerWidth: width - 28 - 24
    readonly property var widths: dragWidths ?? Columns.widths(Settings.columnWidths, columnKeys, innerWidth)
    // The rows are as wide as their columns, or the window if that is wider.
    readonly property real rowWidth: Math.max(width - 28, 24 + widths.reduce((a, b) => a + b, 0))
    readonly property int rowStride: Metrics.rowHeight + 2
    // Home's Quick access fills in after the page opens; until the rows
    // are scrolled, the page stays at its top while it does.
    property bool keepTop: true

    function colWidth(i) {
        return widths[i] ?? 0;
    }

    function colX(i) {
        let x = 12;
        for (let k = 0; k < i; ++k) {
            x += colWidth(k);
        }
        return x;
    }

    // The width that shows all of column i's title and every row's text in
    // it, set out as the rows and headers set them out.
    // Space between a column's dividing line and its text, on the side the
    // text sits, so the lines never touch a title or a value.
    readonly property real cellPad: 10

    function fitWidth(i) {
        const text = folder ? folder.widestText(i, cellFont.font) : 0;
        const inCells = i === 0 ? text + 42 + checkGap : text + 2 * cellPad;
        titleMetrics.text = folder ? folder.columnTitles[i] ?? "" : "";
        const inTitle = titleMetrics.advanceWidth + 6 + 11 + (i === 0 ? 24 + checkGap : 2 * cellPad + 12);
        return Math.max(Columns.minimum(i), Math.ceil(Math.max(inCells, inTitle)) + 2);
    }

    function fitColumn(i) {
        const w = widths.slice();
        w[i] = fitWidth(i);
        Settings.columnWidths = Columns.keep(Settings.columnWidths, columnKeys, w, i);
    }

    function fitAllColumns() {
        const w = widths.slice();
        let saved = Settings.columnWidths;
        for (let i = 0; i < columnCount; ++i) {
            w[i] = fitWidth(i);
            saved = Columns.keep(saved, columnKeys, w, i);
        }
        Settings.columnWidths = saved;
    }

    function startRename(row) {
        list.positionViewAtIndex(row, ListView.Contain);
        renameRow = row;
    }

    function columns() {
        return 1;
    }

    function pageRows() {
        return Math.max(1, Math.floor(list.height / rowStride) - 1);
    }

    function itemRect(row) {
        const item = list.itemAtIndex(row);
        return item ? item.mapToItem(details, 0, 0, item.width, item.height) : Qt.rect(0, 0, 0, 0);
    }

    Keys.onPressed: event => view.handleKey(event, details)

    Connections {
        target: details.folder
        function onCurrentIndexChanged() {
            if (details.folder.currentIndex >= 0 && !details.view.pointSelecting) {
                details.keepTop = false;
                list.positionViewAtIndex(details.folder.currentIndex, ListView.Contain);
            }
        }
        function onUrlChanged() {
            details.renameRow = -1;
            details.keepTop = true;
            list.positionViewAtBeginning();
        }
        function onModelReset() {
            details.renameRow = -1;
        }
    }

    // The row of column titles: fixed above the rows, or on Home scrolling
    // with them under Quick access.
    component ColumnHeader: Item {
        id: header

        height: Metrics.fit(34, 12) + 1

        // The lines between the headers show while the pointer is on them.
        HoverHandler {
            id: headerHover
        }

        Rectangle {
            anchors.bottom: parent.bottom
            width: parent.width
            height: 1
            color: Metrics.rule
        }

        UI.CheckBox {
            id: all
            visible: Settings.itemCheckBoxes && !details.home
            x: 10
            width: 20
            height: 20
            anchors.verticalCenter: parent.verticalCenter
            focusPolicy: Qt.NoFocus
            Accessible.name: qsTr("Select all")
            readonly property int picked: details.folder && details.folder.selectionRevision >= 0 ? details.folder.selectedCount : 0
            checkState: picked === 0 ? Qt.Unchecked : details.folder && picked >= details.folder.count ? Qt.Checked : Qt.PartiallyChecked
            onToggled: {
                if (picked > 0) {
                    details.folder.clearSelection();
                } else {
                    details.folder.selectAll();
                }
                checkState = Qt.binding(() => all.picked === 0 ? Qt.Unchecked : details.folder && all.picked >= details.folder.count ? Qt.Checked : Qt.PartiallyChecked);
            }
        }

        Repeater {
            model: details.folder ? details.folder.columnTitles : []

            delegate: Item {
                id: column

                required property string modelData
                required property int index
                readonly property bool sorted: !details.home && details.folder.sortColumn === index
                readonly property bool lead: index === 0
                readonly property real leadGap: lead ? 12 + details.checkGap : 0
                // Size sits on the right of its column, as numbers do.
                readonly property bool alignRight: index === 3

                x: details.colX(index) - (lead ? 12 : 0) + (lead ? details.checkGap : 0)
                width: details.colWidth(index) + (lead ? 12 - details.checkGap : 0)
                height: parent.height

                Accessible.role: Accessible.ColumnHeader
                Accessible.name: modelData

                Rectangle {
                    anchors.fill: parent
                    anchors.topMargin: 3
                    anchors.bottomMargin: 4
                    radius: 5
                    color: headerMouse.containsMouse && !details.home ? Metrics.hoverSoft : "transparent"
                }

                Row {
                    // Added columns keep clear of the Size figures before
                    // them, as their rows do.
                    x: column.lead ? 12 : details.cellPad
                    anchors.verticalCenter: parent.verticalCenter
                    anchors.right: column.alignRight ? parent.right : undefined
                    anchors.rightMargin: column.alignRight ? details.cellPad : 0
                    spacing: 6
                    layoutDirection: column.alignRight ? Qt.RightToLeft : Qt.LeftToRight

                    UI.Label {
                        anchors.verticalCenter: parent.verticalCenter
                        width: Math.min(implicitWidth, column.width - 2 * details.cellPad - 17)
                        text: column.modelData
                        font.pixelSize: UI.Style.px(12)
                        font.weight: column.sorted ? UI.Style.weightMedium : UI.Style.weightRegular
                        color: column.sorted ? UI.Style.ink : UI.Style.inkMuted
                    }

                    UI.Icon {
                        visible: column.sorted
                        anchors.verticalCenter: parent.verticalCenter
                        name: details.folder.sortDescending ? "chevron-down" : "chevron-up"
                        size: 11
                        strokeWidth: 2.4
                    }
                }

                MouseArea {
                    id: headerMouse
                    anchors.fill: parent
                    hoverEnabled: true
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    property real pressX
                    onPressed: mouse => pressX = mouse.x
                    onClicked: mouse => {
                        if (details.home) {
                            return;
                        }
                        if (mouse.button === Qt.RightButton) {
                            details.view.openColumnMenu(column, mouse.x, mouse.y, [
                                { text: qsTr("Size column to fit"), run: () => details.fitColumn(column.index) },
                                { text: qsTr("Size all columns to fit"), run: () => details.fitAllColumns() },
                                { separator: true }
                            ]);
                        } else if (Math.abs(mouse.x - pressX) >= Qt.styleHints.startDragDistance) {
                            // A press that slid along the header was a
                            // missed grab of the line, not a click.
                            return;
                        } else if (column.sorted) {
                            details.folder.sortDescending = !details.folder.sortDescending;
                        } else {
                            details.folder.sortColumn = column.index;
                        }
                    }
                }
            }
        }

        // The lines after each column, above every header so a line can be
        // caught from either side of it.
        Repeater {
            model: details.columnCount

            delegate: MouseArea {
                id: grip

                required property int index
                property real startX
                property var startWidths: []

                x: details.colX(index) + details.colWidth(index) - width / 2
                width: 8
                height: parent.height
                cursorShape: Qt.SplitHCursor
                hoverEnabled: true
                preventStealing: true
                Accessible.ignored: true

                onPressed: mouse => {
                    startX = mapToItem(null, mouse.x, 0).x;
                    startWidths = details.widths.slice();
                }
                onPositionChanged: mouse => {
                    if (!pressed) {
                        return;
                    }
                    const dx = mapToItem(null, mouse.x, 0).x - startX;
                    if (details.dragWidths || Math.abs(dx) >= 1) {
                        details.dragWidths = Columns.dragged(startWidths, index, dx);
                    }
                }
                onReleased: finish()
                onCanceled: details.dragWidths = null
                onDoubleClicked: details.fitColumn(index)

                function finish() {
                    if (!details.dragWidths) {
                        return;
                    }
                    const w = details.dragWidths;
                    details.dragWidths = null;
                    Settings.columnWidths = Columns.keep(Settings.columnWidths, details.columnKeys, w, index);
                }

                Rectangle {
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.verticalCenter: parent.verticalCenter
                    width: 1
                    height: grip.containsMouse || grip.pressed ? 20 : 16
                    color: grip.containsMouse || grip.pressed ? UI.Style.inkMuted : Metrics.rule
                    visible: headerHover.hovered || grip.pressed
                }
            }
        }
    }

    // Kept above the rows, and moved sideways with them when they scroll.
    Item {
        id: fixedHeader
        visible: !details.home
        x: 14
        y: 8
        width: parent.width - 28
        height: fixedColumns.height
        clip: true

        ColumnHeader {
            id: fixedColumns
            x: -list.contentX
            width: details.rowWidth
        }
    }

    ListView {
        id: list
        // Renaming focuses a text box inside the view, which leaves the view
        // holding focus afterwards; its own arrow keys would then move a
        // selection of its own instead of the folder's (#135). Every key goes
        // to FilesView.handleKey.
        keyNavigationEnabled: false
        x: 14
        y: details.home ? 0 : fixedHeader.y + fixedHeader.height + 2
        width: parent.width - 28
        height: parent.height - y - 8
        // Each row carries the 2px below it, so rows folded away under a
        // group header leave no gap.
        spacing: 0
        clip: true
        model: details.folder
        boundsBehavior: Flickable.StopAtBounds
        reuseItems: true
        contentWidth: details.rowWidth
        flickableDirection: Flickable.AutoFlickIfNeeded
        ScrollBar.vertical: UI.ScrollBar {}
        ScrollBar.horizontal: UI.ScrollBar {}
        Accessible.role: Accessible.Table
        Accessible.name: details.folder ? details.folder.title : ""

        header: details.home ? homeTop : null
        onMovementStarted: details.keepTop = false
        section.property: details.sectioned ? "group" : ""
        section.criteria: ViewSection.FullString
        section.delegate: GroupHeader {
            width: details.rowWidth
            folder: details.folder
        }

        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            acceptedModifiers: Qt.ControlModifier
            onWheel: event => details.view.wheelLayout(event)
        }

        // Shift and the wheel scroll columns wider than the window, as in
        // File Explorer.
        WheelHandler {
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            acceptedModifiers: Qt.ShiftModifier
            enabled: list.contentWidth > list.width
            onWheel: event => {
                const step = event.pixelDelta.y || event.angleDelta.y / 120 * 48;
                list.contentX = Math.max(0, Math.min(list.contentWidth - list.width, list.contentX - step));
            }
        }

        Background {
            id: background
            view: details.view
            target: details
            parent: list.contentItem
            width: details.rowWidth
            height: Math.max(list.height, list.contentHeight)
            z: -1
            rowsIn: function(rect) {
                const rows = [];
                if (details.sectioned) {
                    // Headers sit between the rows, so the rows are where
                    // the list put them.
                    for (let i = 0; i < list.count; ++i) {
                        const item = list.itemAtIndex(i);
                        if (item && item.visible && item.y + Metrics.rowHeight >= rect.y && item.y <= rect.y + rect.height) {
                            rows.push(i);
                        }
                    }
                    return rows;
                }
                const first = Math.max(0, Math.floor(rect.y / details.rowStride));
                const last = Math.min(list.count - 1, Math.floor((rect.y + rect.height) / details.rowStride));
                for (let i = first; i <= last; ++i) {
                    const top = i * details.rowStride;
                    if (top + Metrics.rowHeight >= rect.y && top <= rect.y + rect.height) {
                        rows.push(i);
                    }
                }
                return rows;
            }
        }

        delegate: ItemBase {
            id: row

            view: details.view
            // A delegate waiting in the reuse pool has index -1, which is
            // also "nothing being renamed".
            renaming: details.renameRow >= 0 && details.renameRow === index
            nameLabel: rowName
            width: details.rowWidth
            height: collapsed ? 0 : details.rowStride
            visible: !collapsed
            gap: 2

            Item {
                id: cell
                width: parent.width
                height: Metrics.rowHeight

                Rectangle {
                    anchors.fill: parent
                    radius: 6
                    color: row.selected ? UI.Style.accentSelected : row.highlighted ? UI.Style.surfaceHover : "transparent"
                    border.width: row.selected ? 1 : 0
                    border.color: UI.Style.accentBorderStrong
                }

                FileIcon {
                    id: fileIcon
                    x: 12 + details.checkGap
                    anchors.verticalCenter: parent.verticalCenter
                    size: 20
                    iconName: row.iconName
                    url: row.url
                    faded: row.faded
                }

                UI.Label {
                    id: rowName
                    font.underline: row.underlined
                    // The item shows the whole name itself (ItemBase).
                    tipWhenTruncated: false
                    visible: !row.renaming
                    anchors.left: fileIcon.right
                    anchors.leftMargin: 10
                    width: details.colWidth(0) - 30 - 12 - details.checkGap
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.name
                    color: row.selected ? UI.Style.inkStrong : UI.Style.ink
                }

                Loader {
                    active: row.renaming
                    anchors.left: fileIcon.right
                    anchors.leftMargin: 6
                    width: details.colWidth(0) - 26 - 12 - details.checkGap
                    anchors.verticalCenter: parent.verticalCenter
                    sourceComponent: RenameField {
                        original: row.name
                        isFolder: row.isDir
                        fileName: row.fileName
                        onCommit: text => {
                            details.renameRow = -1;
                            FileOps.rename(row.url, row.fileName, row.isDir, text);
                            details.forceActiveFocus();
                        }
                        onCancel: {
                            details.renameRow = -1;
                            details.forceActiveFocus();
                        }
                    }
                }

                UI.Label {
                    x: details.colX(1) + details.cellPad
                    width: details.colWidth(1) - 2 * details.cellPad
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.col2
                    color: UI.Style.inkMuted
                }

                UI.Label {
                    x: details.colX(2) + details.cellPad
                    width: details.colWidth(2) - 2 * details.cellPad
                    anchors.verticalCenter: parent.verticalCenter
                    text: row.col3
                    color: UI.Style.inkMuted
                }

                UI.Label {
                    x: details.colX(3)
                    width: details.colWidth(3) - details.cellPad
                    anchors.verticalCenter: parent.verticalCenter
                    horizontalAlignment: Text.AlignRight
                    text: row.sizeText
                    color: UI.Style.inkMuted
                }

                Repeater {
                    model: details.columnCount > 4 ? row.extra : []

                    delegate: Item {
                        id: cell
                        required property string modelData
                        required property int index
                        readonly property bool rating: details.folder.extraColumns[index] === "rating"
                        x: details.colX(4 + index) + details.cellPad
                        width: details.colWidth(4 + index) - 2 * details.cellPad
                        height: Metrics.rowHeight

                        UI.Label {
                            visible: !cell.rating
                            width: parent.width
                            anchors.verticalCenter: parent.verticalCenter
                            text: cell.modelData
                            color: UI.Style.inkMuted
                        }

                        // Rated items show their stars, as in File Explorer;
                        // unrated ones show grey outlines only on hover.
                        Stars {
                            visible: cell.rating && (cell.modelData.length > 0 || row.hovered)
                            anchors.verticalCenter: parent.verticalCenter
                            starSize: 14
                            value: Number(cell.modelData)
                        }
                    }
                }

                ItemCheck {
                    x: 10
                    anchors.verticalCenter: parent.verticalCenter
                    owner: row
                }
            }
        }
    }

    Component {
        id: homeTop

        Column {
            width: list.width
            spacing: 0
            onHeightChanged: if (details.keepTop) Qt.callLater(list.positionViewAtBeginning)

            Item {
                width: parent.width
                height: 14
            }

            QuickAccess {
                // Stays put while wide columns scroll sideways under it.
                x: list.contentX
                width: list.width
                view: details.view
            }

            Item {
                width: parent.width
                height: 18
            }

            ColumnHeader {
                width: details.rowWidth
            }

            Item {
                width: parent.width
                height: 2
            }
        }
    }

    EmptyState {
        anchors.fill: list
        folder: details.folder
    }

    // Set like the rows' text and the headers' titles, for sizing columns
    // to fit them.
    UI.Label {
        id: cellFont
        visible: false
    }

    UI.Label {
        id: titleFont
        visible: false
        font.pixelSize: UI.Style.px(12)
        font.weight: UI.Style.weightMedium
    }

    TextMetrics {
        id: titleMetrics
        font: titleFont.font
    }
}
