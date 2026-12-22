pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import "code/helpers.js" as Helpers
import WildOS.UI as UI

// Start's pinned apps and their folders, worked as one scene so that every
// app is a single icon that travels: from its place on the grid, into a
// folder's little plate, out to full size in the open folder and back. The
// grid is six columns of 92 px rows, a 42 px icon over a 12 px name; a
// folder is a 42 px plate holding up to four 16 px icons 3 px apart, and
// opens into a panel of four 104 px columns with its name on top.
//
// Dragging, as in the Start folders model:
// - Resting between two tiles (the outer 26 px of either) slides the others
//   aside to open a space there. Resting over an app's icon (the middle
//   62 px) grows a plate behind it and shrinks the held app to show it will
//   go in; over a folder, the folder swells. Nothing moves while the pointer
//   is travelling: a space waits for it to rest 150 ms, a group 180 ms,
//   counted from when it last moved more than 9 px. Moving off a tile undoes
//   its preview at once.
// - Dropped on an app, the two become a folder; on a folder, the app joins.
//   Dropped outside the grid, it goes back where it came from.
// - Dragged 18 px past an open folder's edge, an app leaves it: the folder
//   closes behind it and the drag carries on over the grid. A folder left
//   with one app turns back into that app.
FocusScope {
    id: scene

    required property var home

    // Navigation and keyboard, as NavGrid offers them to Start.
    property int currentIndex: -1
    readonly property int count: entries.length
    signal exitUp()
    signal exitDown()

    // Six columns and three rows at Start's own size; dragging Start bigger
    // adds whole columns and rows (StartMenu's extraColumns and extraRows).
    property int extraColumns: 0
    property int extraRows: 0
    readonly property int columns: 6 + extraColumns
    readonly property int maxRows: 3 + extraRows
    readonly property real gap: 2
    readonly property real rowHeight: 92 + UI.Style.px(12) - 12
    readonly property real cellWidth: (width + gap) / columns
    readonly property real cellHeight: rowHeight + gap
    readonly property real labelHeight: UI.Style.px(12) + 4
    // The icon's centre in its tile: the icon and name are centred together.
    readonly property real iconTop: (rowHeight - (42 + 8 + labelHeight)) / 2
    readonly property int rows: Math.max(1, Math.ceil(entries.length / columns))
    implicitHeight: Math.min(rows, maxRows) * cellHeight - gap
    // The height at Start's own size, which sets Start's smallest size. It
    // counts six columns whatever the width, so dragging Start wider never
    // makes it shorter.
    readonly property real baseHeight: Math.max(1, Math.min(3, Math.ceil(entries.length / 6))) * cellHeight - gap

    // A long list scrolls a row at a time, by the wheel or the keyboard.
    property int firstRow: 0
    readonly property int lastFirstRow: Math.max(0, rows - maxRows)
    onLastFirstRowChanged: firstRow = Math.min(firstRow, lastFirstRow)

    readonly property real miniScale: 16 / 42
    readonly property real miniStep: (16 + 3) / 2
    readonly property real panelColumnWidth: 104
    readonly property real panelWidth: 4 * panelColumnWidth + 40
    readonly property real panelHeaderHeight: 58

    // The model's timings on the shared motion tokens, which follow KDE's
    // animation speed and are 0 with reduced motion; every curve is
    // UI.Style.easeOut.
    readonly property int moveTime: UI.Style.motionSlow
    readonly property int scaleTime: UI.Style.motionSlow
    readonly property int panelTime: UI.Style.motionSlow
    readonly property int nameTime: UI.Style.motionFast
    readonly property int dimTime: UI.Style.motionNormal
    readonly property int plateFadeTime: UI.Style.motionNormal

    // The tiles as shown: the pins in order, a folder in place of its apps.
    // While a drag is under way this is the scene's own copy, saved to the
    // pins only when the app is let go.
    property var entries: []
    property string openFolder: ""
    readonly property bool folderOpen: openFolder.length > 0
    property var drag: null
    // Where everything goes, from layout().
    property var spots: ({ apps: {}, folders: {}, ghost: null, panel: null })

    function closeFolder(): void {
        if (!folderOpen) {
            return;
        }
        if (title.activeFocus) {
            home.renameFolder(openFolder, title.text);
        }
        openFolder = "";
        currentIndex = Math.max(0, entries.findIndex(e => e.kind === "folder"));
        relayout();
        scene.forceActiveFocus();
    }

    function openFolderAt(id: string): void {
        if (drag || folderOpen) {
            return;
        }
        openFolder = id;
        currentIndex = 0;
        relayout();
        scene.forceActiveFocus();
    }

    // The pins model and its folders, read into entries.
    function sync(): void {
        if (drag || dropping) {
            return;
        }
        const next = home.tiles.map(t => t.kind === "app" ? { kind: "app", id: t.id }
            : { kind: "folder", id: t.folder, name: t.name, apps: t.apps.slice() });
        if (JSON.stringify(next) !== JSON.stringify(entries)) {
            entries = next;
        }
        if (folderOpen && !entries.some(e => e.kind === "folder" && e.id === openFolder)) {
            openFolder = "";
        }
        syncItems();
        relayout();
    }

    // One icon per pinned app and one plate per folder, kept for as long as
    // they exist so they can travel between places.
    ListModel { id: appItems }
    ListModel { id: folderItems }

    function syncItems(): void {
        const ids = [];
        const folders = [];
        for (const e of entries) {
            if (e.kind === "app") {
                ids.push(e.id);
            } else {
                folders.push(e.id);
                for (const a of e.apps) {
                    ids.push(a);
                }
            }
        }
        if (drag && drag.kind === "app" && !ids.includes(drag.id)) {
            ids.push(drag.id);
        }
        if (drag && drag.kind === "folder" && drag.folder) {
            folders.push(drag.id);
            for (const a of drag.folder.apps) {
                ids.push(a);
            }
        }
        for (let i = appItems.count - 1; i >= 0; i--) {
            if (!ids.includes(appItems.get(i).appId)) {
                appItems.remove(i);
            }
        }
        for (const id of ids) {
            let found = false;
            for (let i = 0; i < appItems.count && !found; i++) {
                found = appItems.get(i).appId === id;
            }
            if (!found) {
                appItems.append({ appId: id });
            }
        }
        // A folder that has gone fades its plate out before it is removed.
        for (let i = folderItems.count - 1; i >= 0; i--) {
            const item = folderItems.get(i);
            if (!folders.includes(item.folderId) && !item.leaving) {
                folderItems.setProperty(i, "leaving", true);
                dropLater.createObject(scene, { folderId: item.folderId });
            }
        }
        for (const id of folders) {
            let found = false;
            for (let i = 0; i < folderItems.count && !found; i++) {
                const item = folderItems.get(i);
                if (item.folderId === id) {
                    found = true;
                    if (item.leaving) {
                        folderItems.setProperty(i, "leaving", false);
                    }
                }
            }
            if (!found) {
                folderItems.append({ folderId: id, leaving: false });
            }
        }
    }

    Component {
        id: dropLater
        Timer {
            property string folderId
            interval: scene.plateFadeTime + 60
            running: true
            onTriggered: {
                for (let i = 0; i < folderItems.count; i++) {
                    const item = folderItems.get(i);
                    if (item.folderId === folderId && item.leaving) {
                        folderItems.remove(i);
                        break;
                    }
                }
                destroy();
            }
        }
    }

    Connections {
        target: scene.home
        function onTilesChanged() { scene.sync(); }
        function onPinRevisionChanged() { scene.relayout(); }
    }
    Component.onCompleted: sync()
    // Every tile's place and whether its row shows are worked out here, so
    // anything that moves the grid (Start dragged bigger, a row scrolled,
    // the text size) lays it out again.
    onWidthChanged: relayout()
    onFirstRowChanged: relayout()
    onColumnsChanged: relayout()
    onMaxRowsChanged: relayout()
    onCellHeightChanged: relayout()

    function appRow(id: string): int {
        return home.pinIds().indexOf(id);
    }

    function appData(id: string): var {
        return home.appData(appRow(id));
    }

    function folderOf(id: string): var {
        return entries.find(e => e.kind === "folder" && e.id === id) || null;
    }

    // What the grid shows while dragging: a space where the held tile
    // would go.
    function shown(): var {
        const list = entries.slice();
        if (drag && drag.from === "grid" && drag.gap !== null) {
            list.splice(Math.min(drag.gap, list.length), 0, null);
        }
        return list;
    }

    function cellCentre(i: int): point {
        const col = i % columns;
        const row = Math.floor(i / columns) - firstRow;
        return Qt.point(col * cellWidth + (cellWidth - gap) / 2, row * cellHeight + iconTop + 21);
    }

    function rowShown(i: int): bool {
        const row = Math.floor(i / columns);
        return row >= firstRow && row < firstRow + maxRows;
    }

    function panelRect(id: string): rect {
        const folder = folderOf(id);
        const n = (folder ? folder.apps.length : 0) + (drag && drag.from === "panel" ? 1 : 0);
        const panelRows = Math.max(1, Math.ceil(n / 4));
        const h = panelHeaderHeight + panelRows * cellHeight + 14;
        return Qt.rect((width - panelWidth) / 2, Math.min(10, (implicitHeight - h) / 2), panelWidth, h);
    }

    function panelCentre(p: rect, k: int): point {
        return Qt.point(p.x + 20 + (k % 4) * panelColumnWidth + panelColumnWidth / 2,
                        p.y + panelHeaderHeight + Math.floor(k / 4) * cellHeight + iconTop + 21);
    }

    function slot(i: int): point {
        const j = Math.min(i, 3);
        return Qt.point(j % 2 === 0 ? -miniStep : miniStep, j < 2 ? -miniStep : miniStep);
    }

    function relayout(): void {
        const apps = {};
        const folders = {};
        let ghost = null;
        let panel = null;
        const list = shown();
        const combine = drag ? drag.combine : "";
        list.forEach((e, i) => {
            if (!e) {
                return;
            }
            const c = cellCentre(i);
            const visible = rowShown(i) ? 1 : 0;
            const key = (e.kind === "app" ? "a:" : "f:") + e.id;
            const hot = combine === key;
            if (e.kind === "app") {
                if (hot) {
                    const s = slot(0);
                    apps[e.id] = { x: c.x + s.x * 1.24, y: c.y + s.y * 1.24, s: miniScale * 1.24, o: 1, name: 0, z: 2 };
                    ghost = { x: c.x, y: c.y, size: 42 * 1.24 };
                } else {
                    apps[e.id] = { x: c.x, y: c.y, s: 1, o: visible, name: visible, z: 1 };
                }
                return;
            }
            if (e.id === openFolder) {
                panel = panelRect(e.id);
                folders[e.id] = { x: panel.x, y: panel.y, w: panel.width, h: panel.height, o: 1, open: true, name: 0, z: 30 };
                let k = 0;
                e.apps.forEach(id => {
                    if (drag && drag.from === "panel" && k === drag.pgap) {
                        k++;
                    }
                    const q = panelCentre(panel, k++);
                    apps[id] = { x: q.x, y: q.y, s: 1, o: 1, name: 1, z: 40 };
                });
                return;
            }
            const s = hot ? 1.24 : 1;
            const size = 42 * s;
            folders[e.id] = { x: c.x - size / 2, y: c.y - size / 2, w: size, h: size, o: visible, open: false, name: visible, z: 1 };
            e.apps.forEach((id, k) => {
                const q = slot(k);
                apps[id] = { x: c.x + q.x * s, y: c.y + q.y * s, s: miniScale * s, o: k > 3 ? 0 : visible, name: 0, z: 2 };
            });
        });
        // The held app or folder, under the pointer.
        if (drag) {
            if (drag.kind === "app") {
                apps[drag.id] = { x: drag.x, y: drag.y, s: drag.combine ? 0.8 : 1.12, o: 1, name: 0, z: 60, held: true };
            } else {
                const size = 42 * 1.12;
                folders[drag.id] = { x: drag.x - size / 2, y: drag.y - size / 2, w: size, h: size, o: 1, open: false, name: 0, z: 59, held: true };
                drag.folder.apps.forEach((id, k) => {
                    const q = slot(k);
                    apps[id] = { x: drag.x + q.x * 1.12, y: drag.y + q.y * 1.12, s: miniScale * 1.12, o: k > 3 ? 0 : 1, name: 0, z: 61, held: true };
                });
            }
        }
        spots = { apps: apps, folders: folders, ghost: ghost, panel: panel };
    }

    // Dragging

    property string pending: ""
    property point pendingAt: Qt.point(0, 0)
    // Right after a drop, while the dropped tile lands, the pins are being
    // saved; the scene keeps its own copy until they are.
    property bool dropping: false

    Timer {
        id: restTimer
        property var target: null
        onTriggered: {
            const t = target;
            scene.pending = "";
            if (!scene.drag || !t) {
                return;
            }
            const d = Object.assign({}, scene.drag);
            d.current = JSON.stringify(t);
            if (t.kind === "combine") {
                d.combine = t.key;
            } else if (t.kind === "gap") {
                d.combine = "";
                d.gap = t.index;
            } else if (t.kind === "pgap") {
                d.pgap = t.index;
            } else {
                d.combine = "";
            }
            scene.drag = d;
            scene.relayout();
        }
    }

    Timer {
        id: droppingTimer
        interval: scene.moveTime + 120
        onTriggered: {
            scene.dropping = false;
            scene.sync();
        }
    }

    // What is under the held tile: a space, a tile to group with, a place
    // in the open folder, or nothing.
    function hit(): var {
        const d = drag;
        if (d.from === "panel") {
            const p = panelRect(d.fold);
            if (d.x < p.x - 18 || d.x > p.x + p.width + 18 || d.y < p.y - 18 || d.y > p.y + p.height + 18) {
                return { kind: "eject" };
            }
            const col = Math.max(0, Math.min(3, Math.floor((d.x - p.x - 20) / panelColumnWidth)));
            const row = Math.max(0, Math.floor((d.y - p.y - panelHeaderHeight) / cellHeight));
            const folder = folderOf(d.fold);
            return { kind: "pgap", index: Math.min(folder ? folder.apps.length : 0, row * 4 + col) };
        }
        if (d.x < -40 || d.x > width + 40 || d.y < -50 || d.y > implicitHeight + 60) {
            return { kind: "none" };
        }
        const col = Math.max(0, Math.min(columns - 1, Math.floor(d.x / cellWidth)));
        const row = Math.max(0, Math.min(maxRows - 1, Math.floor((d.y + 0) / cellHeight))) + firstRow;
        const i = row * columns + col;
        const list = shown();
        if (i >= list.length) {
            return { kind: "gap", index: entries.length };
        }
        const e = list[i];
        if (!e) {
            return { kind: "keep" };
        }
        const dx = d.x - cellCentre(i).x;
        if (d.kind === "app" && Math.abs(dx) < 31) {
            return { kind: "combine", key: (e.kind === "app" ? "a:" : "f:") + e.id };
        }
        const at = entries.indexOf(e);
        return { kind: "gap", index: dx < 0 ? at : at + 1 };
    }

    function begin(key: string, x: real, y: real): void {
        if (drag) {
            return;
        }
        const kind = key[0] === "a" ? "app" : "folder";
        const id = key.slice(2);
        const d = { kind: kind, id: id, x: x, y: y, combine: "", current: "", gap: null, pgap: 0, home: 0, fold: "", from: "grid", folder: null };
        const list = entries.slice();
        if (kind === "app" && folderOpen && (folderOf(openFolder) || { apps: [] }).apps.includes(id)) {
            d.from = "panel";
            d.fold = openFolder;
            const folder = Object.assign({}, folderOf(openFolder));
            folder.apps = folder.apps.slice();
            d.pgap = folder.apps.indexOf(id);
            folder.apps.splice(d.pgap, 1);
            entries = list.map(e => e.kind === "folder" && e.id === openFolder ? folder : e);
        } else {
            if (folderOpen) {
                return;
            }
            const i = list.findIndex(e => e.kind === kind && e.id === id);
            if (i < 0) {
                return;
            }
            d.gap = i;
            d.home = i;
            if (kind === "folder") {
                d.folder = Object.assign({}, list[i]);
            }
            list.splice(i, 1);
            entries = list;
        }
        drag = d;
        title.focus = false;
        relayout();
    }

    function moveTo(x: real, y: real): void {
        if (!drag) {
            return;
        }
        const d = Object.assign({}, drag);
        d.x = x;
        d.y = y;
        drag = d;
        const t = hit();
        if (t.kind === "eject") {
            eject();
            return;
        }
        const sig = JSON.stringify(t);
        if (sig === drag.current) {
            restTimer.stop();
            pending = "";
            relayout();
            return;
        }
        // Off the tile it was previewing: undo the preview at once.
        if (drag.combine && !(t.kind === "combine" && t.key === drag.combine)) {
            const e = Object.assign({}, drag);
            e.combine = "";
            e.current = "";
            drag = e;
        }
        relayout();
        if (pending === sig && Math.hypot(x - pendingAt.x, y - pendingAt.y) < 9) {
            return;
        }
        pending = sig;
        pendingAt = Qt.point(x, y);
        restTimer.target = t;
        restTimer.interval = t.kind === "combine" ? 180 : t.kind === "pgap" ? 110 : t.kind === "none" ? 120 : 150;
        restTimer.restart();
    }

    // Out of the open folder: it closes behind the app, and the drag goes
    // on over the grid with a space just after the folder.
    function eject(): void {
        restTimer.stop();
        pending = "";
        const d = Object.assign({}, drag);
        const fold = d.fold;
        let list = entries.slice();
        const at = list.findIndex(e => e.kind === "folder" && e.id === fold);
        const folder = list[at];
        if (folder && folder.apps.length === 1) {
            list[at] = { kind: "app", id: folder.apps[0] };
        }
        entries = list;
        openFolder = "";
        d.from = "grid";
        d.current = "";
        d.gap = at + 1;
        d.home = at + 1;
        drag = d;
        syncItems();
        relayout();
    }

    function end(drop: bool): void {
        if (!drag) {
            return;
        }
        restTimer.stop();
        pending = "";
        const d = drag;
        let list = entries.slice();
        const lastTarget = d.current ? JSON.parse(d.current) : null;
        if (d.from === "panel") {
            list = list.map(e => {
                if (e.kind !== "folder" || e.id !== d.fold) {
                    return e;
                }
                const apps = e.apps.slice();
                apps.splice(Math.min(d.pgap, apps.length), 0, d.id);
                return { kind: "folder", id: e.id, name: e.name, apps: apps };
            });
        } else if (drop && d.combine && d.kind === "app") {
            const targetId = d.combine.slice(2);
            if (d.combine[0] === "f") {
                list = list.map(e => e.kind === "folder" && e.id === targetId
                    ? { kind: "folder", id: e.id, name: e.name, apps: e.apps.concat(d.id) } : e);
            } else {
                const i = list.findIndex(e => e.kind === "app" && e.id === targetId);
                const id = "folder-" + Date.now();
                freshFolder = id;
                freshGhost = spots.ghost;
                list[i] = { kind: "folder", id: id, name: qsTr("Folder"), apps: [targetId, d.id] };
            }
        } else {
            const back = !drop || (lastTarget && lastTarget.kind === "none") || d.gap === null;
            const i = back ? d.home : d.gap;
            list.splice(Math.min(i, list.length), 0, d.kind === "folder" ? d.folder : { kind: "app", id: d.id });
        }
        entries = list;
        drag = null;
        dropping = true;
        droppingTimer.restart();
        syncItems();
        // The dropped icon gets its motion back before it is sent home.
        Qt.callLater(relayout);
        save();
    }

    // The new folder's plate starts as the plate the preview grew.
    property string freshFolder: ""
    property var freshGhost: null

    function save(): void {
        const folders = entries.filter(e => e.kind === "folder" && e.apps.length > 1)
            .map(e => ({ id: e.id, name: e.name, apps: e.apps.slice() }));
        const order = [];
        for (const e of entries) {
            if (e.kind === "app") {
                order.push(e.id);
            } else {
                for (const a of e.apps) {
                    order.push(a);
                }
            }
        }
        home.saveLayout(order, folders);
    }

    // The rest of Start dims behind an open folder; a click there closes it.
    Rectangle {
        id: scrim
        readonly property point origin: {
            scene.folderOpen;
            return scene.mapFromItem(null, 0, 0);
        }
        x: origin.x
        y: origin.y
        width: scene.Window.window ? scene.Window.window.width : 0
        height: scene.Window.window ? scene.Window.window.height : 0
        z: 20
        color: "#0b0d12"
        opacity: scene.folderOpen ? 0.5 : 0
        visible: opacity > 0
        Behavior on opacity {
            NumberAnimation { duration: scene.dimTime; easing: UI.Style.easeOut }
        }
        MouseArea {
            anchors.fill: parent
            enabled: scene.folderOpen && !scene.drag
            onClicked: scene.closeFolder()
        }
    }

    // The hovered tile's highlight, and the keyboard's place.
    Rectangle {
        id: hoverLight
        property int index: -1
        visible: index >= 0 && !scene.drag && !scene.folderOpen && scene.rowShown(index)
        readonly property point c: scene.cellCentre(Math.max(index, 0))
        x: c.x - width / 2
        y: c.y - scene.iconTop - 21
        width: scene.cellWidth - scene.gap
        height: scene.rowHeight
        radius: Style.radiusItem
        color: area.pressed ? UI.Style.surfacePressed : UI.Style.surfaceHover
    }

    Item {
        id: focusSpot
        visible: Nav.keyboard && scene.activeFocus && scene.currentIndex >= 0 && !scene.drag
        readonly property var spot: {
            if (scene.folderOpen) {
                const f = scene.folderOf(scene.openFolder);
                const id = f ? f.apps[scene.currentIndex] : "";
                const s = id ? scene.spots.apps[id] : null;
                return s ? Qt.rect(s.x - scene.panelColumnWidth / 2, s.y - scene.iconTop - 21, scene.panelColumnWidth, scene.rowHeight) : null;
            }
            if (!scene.rowShown(scene.currentIndex)) {
                return null;
            }
            const c = scene.cellCentre(scene.currentIndex);
            return Qt.rect(c.x - (scene.cellWidth - scene.gap) / 2, c.y - scene.iconTop - 21, scene.cellWidth - scene.gap, scene.rowHeight);
        }
        x: spot ? spot.x : 0
        y: spot ? spot.y : 0
        width: spot ? spot.width : 0
        height: spot ? spot.height : 0
        z: 45
        UI.FocusRing {
            visible: focusSpot.spot !== null
        }
    }

    // The plate that grows behind an app while another is held over it.
    // Drawn at its full size and scaled, so growing it moves no geometry.
    Rectangle {
        id: ghost
        readonly property var spot: scene.spots.ghost
        readonly property real full: 42 * 1.24
        property real size: spot ? spot.size : 26
        property point centre: Qt.point(0, 0)
        onSpotChanged: if (spot) centre = Qt.point(spot.x, spot.y)
        x: centre.x - full / 2
        y: centre.y - full / 2
        width: full
        height: full
        scale: size / full
        z: 1
        radius: 11 * full / 42
        color: UI.Style.surfaceHover
        border.width: 1
        border.color: UI.Style.borderContextMenu
        opacity: spot ? 1 : 0
        Behavior on size {
            NumberAnimation { duration: scene.scaleTime; easing: UI.Style.easeOut }
        }
        Behavior on opacity {
            NumberAnimation { duration: scene.plateFadeTime; easing: UI.Style.easeOut }
        }
    }

    // Folder plates: a 42 px tile on the grid, the panel itself when open.
    Repeater {
        model: folderItems
        delegate: Item {
            id: plate
            required property string folderId
            required property bool leaving
            readonly property var spot: scene.spots.folders[folderId] || null
            readonly property var folder: scene.folderOf(folderId) || (scene.drag && scene.drag.folder && scene.drag.id === folderId ? scene.drag.folder : null)
            readonly property bool held: spot !== null && spot.held === true
            readonly property bool isOpen: spot !== null && spot.open
            property bool moving: false
            // Where it last was, so a plate whose place goes away stays put.
            function follow(): void {
                x = Qt.binding(() => plate.spot ? plate.spot.x : plate.lastX);
                y = Qt.binding(() => plate.spot ? plate.spot.y : plate.lastY);
                width = Qt.binding(() => plate.spot ? plate.spot.w : plate.lastW);
                height = Qt.binding(() => plate.spot ? plate.spot.h : plate.lastH);
            }
            property real lastX: 0
            property real lastY: 0
            property real lastW: 42
            property real lastH: 42
            onSpotChanged: if (spot) { lastX = spot.x; lastY = spot.y; lastW = spot.w; lastH = spot.h; }

            z: spot ? spot.z : 1
            opacity: leaving || !spot ? 0 : spot.o

            Component.onCompleted: {
                // A folder just made settles from the preview's plate.
                if (scene.freshFolder === folderId && scene.freshGhost) {
                    const g = scene.freshGhost;
                    x = g.x - g.size / 2;
                    y = g.y - g.size / 2;
                    width = g.size;
                    height = g.size;
                    scene.freshFolder = "";
                    scene.freshGhost = null;
                    ghost.opacity = 0;
                    ghost.opacity = Qt.binding(() => ghost.spot ? 1 : 0);
                } else if (spot) {
                    x = spot.x;
                    y = spot.y;
                    width = spot.w;
                    height = spot.h;
                }
                moving = true;
                plate.follow();
            }

            Behavior on x {
                enabled: plate.moving && !plate.held
                NumberAnimation { duration: scene.panelTime; easing: UI.Style.easeOut }
            }
            Behavior on y {
                enabled: plate.moving && !plate.held
                NumberAnimation { duration: scene.panelTime; easing: UI.Style.easeOut }
            }
            Behavior on width {
                enabled: plate.moving
                NumberAnimation { duration: plate.held ? UI.Style.motionNormal : scene.panelTime; easing: UI.Style.easeOut }
            }
            Behavior on height {
                enabled: plate.moving
                NumberAnimation { duration: plate.held ? UI.Style.motionNormal : scene.panelTime; easing: UI.Style.easeOut }
            }
            Behavior on opacity {
                NumberAnimation { duration: scene.plateFadeTime; easing: UI.Style.easeOut }
            }

            Rectangle {
                anchors.fill: parent
                radius: plate.isOpen ? Style.radiusItem + 6 : 11 * plate.width / 42
                color: plate.isOpen ? UI.Style.windowOpaque : UI.Style.surfaceHover
                border.width: 1
                border.color: plate.isOpen ? UI.Style.borderContextMenu : UI.Style.contrastDivider.a > 0 && UI.Style.contrast ? UI.Style.contrastDivider : UI.Style.borderContextMenu
                Behavior on radius {
                    NumberAnimation { duration: scene.panelTime; easing: UI.Style.easeOut }
                }
                Behavior on color {
                    ColorAnimation { duration: UI.Style.hoverDuration }
                }
            }

            // The folder's name under its tile.
            UI.Label {
                readonly property var spot: plate.spot
                x: plate.width / 2 - width / 2
                y: plate.height / 2 + 21 + 8
                width: scene.panelColumnWidth
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                size: 12
                text: plate.folder ? plate.folder.name : ""
                opacity: plate.spot && !plate.isOpen ? plate.spot.name : 0
                visible: !plate.isOpen
                Behavior on opacity {
                    NumberAnimation { duration: scene.nameTime; easing: UI.Style.easeOut }
                }
            }
        }
    }

    // The open folder's name, renamed by clicking it.
    TextInput {
        id: title
        readonly property var panel: scene.spots.panel
        x: panel ? panel.x + panel.width / 2 - width / 2 : 0
        y: panel ? panel.y + 18 : 0
        z: 50
        width: Math.min(scene.panelWidth - 40, Math.max(contentWidth + 24, 120))
        horizontalAlignment: TextInput.AlignHCenter
        font.pixelSize: UI.Style.px(15)
        font.weight: Font.DemiBold
        color: UI.Style.ink
        selectionColor: UI.Style.textSelection
        selectedTextColor: UI.Style.ink
        maximumLength: 60
        selectByMouse: true
        visible: opacity > 0
        opacity: scene.folderOpen && !scene.drag ? 1 : 0
        enabled: scene.folderOpen
        text: {
            const f = scene.folderOf(scene.openFolder);
            return f ? f.name : "";
        }
        Accessible.role: Accessible.EditableText
        Accessible.name: qsTr("Folder name")
        onEditingFinished: {
            if (scene.folderOpen) {
                scene.home.renameFolder(scene.openFolder, text);
            }
        }
        Keys.onReturnPressed: scene.forceActiveFocus()
        Keys.onEnterPressed: scene.forceActiveFocus()
        Keys.onEscapePressed: {
            const f = scene.folderOf(scene.openFolder);
            text = f ? f.name : "";
            scene.forceActiveFocus();
        }
        Behavior on opacity {
            NumberAnimation { duration: scene.nameTime; easing: UI.Style.easeOut }
        }

        Rectangle {
            anchors.fill: parent
            anchors.margins: -6
            z: -1
            radius: 6
            color: title.activeFocus ? UI.Style.surfaceSunken : titleHover.hovered ? UI.Style.surfaceHover : "transparent"
            border.width: title.activeFocus ? 1 : 0
            border.color: UI.Style.accentBorderStrong
        }

        HoverHandler {
            id: titleHover
            cursorShape: Qt.IBeamCursor
        }
    }

    // Every pinned app: its icon and name, wherever it is.
    Repeater {
        id: nodes
        model: appItems
        delegate: Item {
            id: node
            required property string appId
            readonly property var spot: scene.spots.apps[appId] || null
            readonly property var info: scene.home.pinRevision >= 0 ? scene.appData(appId) : null
            // Start's right-click menu reads the app from here.
            readonly property var app: info
            readonly property bool held: spot !== null && spot.held === true
            property bool placed: false

            property point last: Qt.point(0, 0)
            onSpotChanged: if (spot) last = Qt.point(spot.x, spot.y)
            x: spot ? spot.x : last.x
            y: spot ? spot.y : last.y
            z: spot ? spot.z : 1
            width: 0
            height: 0

            Component.onCompleted: placed = true

            Behavior on x {
                enabled: node.placed && !node.held
                NumberAnimation { duration: scene.moveTime; easing: UI.Style.easeOut }
            }
            Behavior on y {
                enabled: node.placed && !node.held
                NumberAnimation { duration: scene.moveTime; easing: UI.Style.easeOut }
            }

            Item {
                id: art
                x: -21
                y: -21
                width: 42
                height: 42
                scale: node.spot ? node.spot.s : 1
                opacity: node.spot ? node.spot.o : 0
                Behavior on scale {
                    NumberAnimation { duration: scene.scaleTime; easing: UI.Style.easeOut }
                }
                Behavior on opacity {
                    NumberAnimation { duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
                }

                AppIcon {
                    id: icon
                    anchors.fill: parent
                    source: node.info ? node.info.decoration : ""
                    // Lifted: a soft shadow under it.
                    layer.enabled: node.held
                    layer.effect: MultiEffect {
                        shadowEnabled: true
                        shadowColor: Qt.rgba(0, 0, 0, 0.45)
                        shadowBlur: 0.6
                        shadowVerticalOffset: 6
                        autoPaddingEnabled: true
                    }
                }
            }

            UI.Label {
                x: -width / 2
                y: 21 + 8
                width: scene.panelColumnWidth
                horizontalAlignment: Text.AlignHCenter
                elide: Text.ElideRight
                size: 12
                text: node.info ? Helpers.appName(String(node.info.favoriteId), String(node.info.display)) : ""
                opacity: node.spot ? node.spot.name : 0
                Behavior on opacity {
                    NumberAnimation { duration: scene.nameTime; easing: UI.Style.easeOut }
                }
            }
        }
    }

    // What is where, for clicks: the open folder's apps, else the grid.
    function keyAt(x: real, y: real): string {
        if (folderOpen) {
            const f = folderOf(openFolder);
            const p = panelRect(openFolder);
            if (!f) {
                return "";
            }
            for (let k = 0; k < f.apps.length; k++) {
                const c = panelCentre(p, k);
                if (Math.abs(x - c.x) < panelColumnWidth / 2 && y > c.y - iconTop - 21 && y < c.y - iconTop - 21 + rowHeight) {
                    return "a:" + f.apps[k];
                }
            }
            return x >= p.x && x <= p.x + p.width && y >= p.y && y <= p.y + p.height ? "panel" : "";
        }
        const i = indexAt(x, y);
        if (i < 0) {
            return "";
        }
        const e = entries[i];
        return (e.kind === "app" ? "a:" : "f:") + e.id;
    }

    function indexAt(x: real, y: real): int {
        if (x < 0 || y < 0 || x >= columns * cellWidth || y >= implicitHeight) {
            return -1;
        }
        const i = (Math.floor(y / cellHeight) + firstRow) * columns + Math.floor(x / cellWidth);
        return i < entries.length ? i : -1;
    }

    function activate(key: string): void {
        if (key.startsWith("f:")) {
            openFolderAt(key.slice(2));
        } else if (key.startsWith("a:")) {
            const row = appRow(key.slice(2));
            if (row >= 0 && home.pins.trigger(row, "", null)) {
                home.launcher.close();
            }
        }
    }

    function menuFor(key: string, x: real, y: real): void {
        if (!key.startsWith("a:")) {
            return;
        }
        const id = key.slice(2);
        let item = null;
        for (let i = 0; i < nodes.count; i++) {
            const n = nodes.itemAt(i);
            if (n && n.appId === id) {
                item = n;
            }
        }
        const at = item ? item.mapFromItem(scene, x, y) : Qt.point(0, 0);
        home.menuRequested(home.pins, appRow(id), item || scene, at.x, at.y, true);
    }

    MouseArea {
        id: area
        anchors.fill: parent
        // The open panel can reach above the grid.
        anchors.topMargin: scene.folderOpen ? -200 : 0
        z: 35
        hoverEnabled: true
        acceptedButtons: Qt.LeftButton | Qt.RightButton
        preventStealing: true

        property string pressedKey: ""
        property point pressedAt: Qt.point(0, 0)
        property point grabOffset: Qt.point(0, 0)
        property bool moved: false

        function local(event: var): point {
            return Qt.point(event.x, event.y - (scene.folderOpen ? 200 : 0));
        }

        onPositionChanged: event => {
            const p = local(event);
            if (!scene.drag) {
                hoverLight.index = scene.folderOpen ? -1 : scene.indexAt(p.x, p.y);
            }
            if (!(pressedButtons & Qt.LeftButton) || pressedKey.length === 0 || pressedKey === "panel") {
                return;
            }
            if (!moved && Math.hypot(p.x - pressedAt.x, p.y - pressedAt.y) < Qt.styleHints.startDragDistance) {
                return;
            }
            if (!moved) {
                moved = true;
                const key = pressedKey;
                const s = key.startsWith("a:") ? scene.spots.apps[key.slice(2)] : scene.spots.folders[key.slice(2)];
                const centre = s ? (key.startsWith("a:") ? Qt.point(s.x, s.y) : Qt.point(s.x + s.w / 2, s.y + s.h / 2)) : pressedAt;
                grabOffset = Qt.point(pressedAt.x - centre.x, pressedAt.y - centre.y);
                scene.begin(key, p.x - grabOffset.x, p.y - grabOffset.y);
                if (!scene.drag) {
                    pressedKey = "";
                    return;
                }
            }
            scene.moveTo(p.x - grabOffset.x, p.y - grabOffset.y);
        }
        onExited: hoverLight.index = -1
        onPressed: event => {
            const p = local(event);
            pressedAt = p;
            moved = false;
            pressedKey = scene.keyAt(p.x, p.y);
            if (scene.folderOpen && pressedKey.length === 0) {
                // Outside the panel: the scrim's click, which closes it.
                event.accepted = false;
                return;
            }
            scene.forceActiveFocus();
            Nav.keyboard = false;
        }
        onReleased: event => {
            if (moved) {
                scene.end(true);
            }
        }
        onCanceled: {
            if (moved) {
                scene.end(false);
            }
            moved = false;
        }
        onClicked: event => {
            if (moved) {
                return;
            }
            if (event.button === Qt.RightButton) {
                scene.menuFor(pressedKey, local(event).x, local(event).y);
            } else {
                scene.activate(pressedKey);
            }
        }
        onPressAndHold: event => {
            if (!moved) {
                scene.menuFor(pressedKey, local(event).x, local(event).y);
            }
        }
    }

    // A row for every notch, or for 40 px of finger on a touchpad, whose
    // small movements add up.
    WheelHandler {
        property real travelled: 0
        enabled: scene.lastFirstRow > 0 && !scene.folderOpen
        acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
        onWheel: event => {
            const turn = event.pixelDelta.y * 3 || event.angleDelta.y;
            if (travelled * turn < 0) {
                travelled = 0;
            }
            travelled += turn;
            const notches = Math.trunc(travelled / 120);
            if (notches !== 0) {
                travelled -= notches * 120;
                scene.firstRow = Math.max(0, Math.min(scene.lastFirstRow, scene.firstRow - notches));
            }
        }
    }

    // Keyboard: arrows move, Enter opens, Alt+Shift+arrows move the tile,
    // the Menu key opens its menu.
    function enter(fromBelow: bool): void {
        if (count === 0) {
            return;
        }
        if (currentIndex < 0 || currentIndex >= count) {
            currentIndex = fromBelow ? Math.min(count - 1, (Math.min(rows, firstRow + maxRows) - 1) * columns) : firstRow * columns;
        }
        forceActiveFocus(fromBelow ? Qt.BacktabFocusReason : Qt.TabFocusReason);
    }

    function keepInView(): void {
        if (folderOpen || currentIndex < 0) {
            return;
        }
        const row = Math.floor(currentIndex / columns);
        if (row < firstRow) {
            firstRow = row;
        } else if (row >= firstRow + maxRows) {
            firstRow = row - maxRows + 1;
        }
    }

    Keys.onPressed: event => {
        const inFolder = folderOpen;
        const f = inFolder ? folderOf(openFolder) : null;
        const n = inFolder ? (f ? f.apps.length : 0) : count;
        const cols = inFolder ? 4 : columns;
        const current = Math.max(currentIndex, 0);
        const arrows = [Qt.Key_Left, Qt.Key_Right, Qt.Key_Up, Qt.Key_Down];
        const step = [-1, 1, -cols, cols];
        if ((event.modifiers & Qt.AltModifier) && (event.modifiers & Qt.ShiftModifier) && arrows.indexOf(event.key) >= 0) {
            const to = current + step[arrows.indexOf(event.key)];
            if (currentIndex >= 0 && to >= 0 && to < n) {
                if (inFolder) {
                    home.reorderFolder(openFolder, current, to);
                } else {
                    home.moveTile(current, to);
                }
                currentIndex = to;
            }
            Nav.keyboard = true;
            event.accepted = true;
            keepInView();
            return;
        }
        switch (event.key) {
        case Qt.Key_Left:
            if (current > 0) {
                currentIndex = current - 1;
            }
            break;
        case Qt.Key_Right:
            if (current < n - 1) {
                currentIndex = current + 1;
            }
            break;
        case Qt.Key_Up:
            if (current - cols >= 0) {
                currentIndex = current - cols;
            } else if (inFolder) {
                title.forceActiveFocus();
            } else {
                exitUp();
            }
            break;
        case Qt.Key_Down:
            if (current + cols < n) {
                currentIndex = current + cols;
            } else if (Math.floor(current / cols) < Math.ceil(n / cols) - 1) {
                currentIndex = n - 1;
            } else if (!inFolder) {
                exitDown();
            }
            break;
        case Qt.Key_Home:
            currentIndex = 0;
            break;
        case Qt.Key_End:
            currentIndex = n - 1;
            break;
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Space:
            if (currentIndex >= 0 && currentIndex < n) {
                activate(inFolder ? "a:" + f.apps[currentIndex] : (entries[currentIndex].kind === "app" ? "a:" : "f:") + entries[currentIndex].id);
            }
            break;
        case Qt.Key_Escape:
            if (!inFolder) {
                return;
            }
            closeFolder();
            break;
        default:
            if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
                if (currentIndex >= 0 && currentIndex < n) {
                    const key = inFolder ? "a:" + f.apps[currentIndex] : (entries[currentIndex].kind === "app" ? "a:" : "f:") + entries[currentIndex].id;
                    const s = key.startsWith("a:") ? spots.apps[key.slice(2)] : null;
                    menuFor(key, s ? s.x : 0, s ? s.y : 0);
                }
                break;
            }
            return;
        }
        Nav.keyboard = true;
        keepInView();
        event.accepted = true;
    }
}
