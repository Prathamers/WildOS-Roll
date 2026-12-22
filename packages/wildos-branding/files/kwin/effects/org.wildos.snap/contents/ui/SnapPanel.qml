import QtQuick
import WildOS.UI as UI

// The layouts popover of Snap.dc: 300px wide, 14px padding, the menu glass
// at radius 14 with its edge and shadow. Shared by the hover and drag flyout
// and the Meta+Z overlay.
//
// A desktop is either snapped or arranged, so the panel shows one set of
// layouts: the snap layouts, or the arrange layouts where the desktop is
// arranged. The cog turns the panel over to the other choice, the ways to
// snap or float one window of an arranged desktop, and Settings.
UI.Glass {
    id: panel

    property alias grid: grid
    property string hint: ""
    // Whether the desktop can be arranged at all: false while the plugin is
    // not running, which leaves the snap layouts alone.
    property bool canArrange: false
    // The desktop's layout, or "Off" where windows are snapped.
    property string arrangeLayout: "Off"
    readonly property bool arranged: canArrange && arrangeLayout !== "Off"
    // Whether the window can be in a layout; one on every desktop cannot.
    property bool canFloat: true
    // The cog's side of the panel.
    property bool options: false
    // Off while a drag holds the pointer, when the owner hit-tests with
    // hitAt and lights what is under it through `active`.
    property bool interactive: true
    // The keyboard is on the panel (Meta+Z).
    property bool keyed: false

    // The arrange tile lit by a drag or the keyboard.
    property string arrangeActive: ""
    // The button or row lit by a drag or the keyboard: "cog", "back",
    // "snap", "arrange", "float" or "settings".
    property string active: ""

    readonly property var arrangeRow: arrangeLoader.item

    signal zoneChosen(int layoutIndex, int zoneIndex)
    signal arrangeChosen(string kind)
    // Arrange the desktop automatically, or snap its windows.
    signal modeChosen(bool arrange)
    signal floatChosen()
    signal settingsChosen()

    level: "menu"
    width: 300
    height: column.implicitHeight + 28

    onArrangedChanged: resetKeys()
    onOptionsChanged: resetKeys()

    // Presses one of the buttons or rows named by `active`.
    function press(name: string): void {
        switch (name) {
        case "cog":
            options = true;
            break;
        case "back":
            options = false;
            break;
        case "snap":
        case "arrange":
            // The one in use already: nothing to change, back to its layouts.
            if ((name === "arrange") === arranged) {
                options = false;
            } else {
                modeChosen(name === "arrange");
            }
            break;
        case "float":
            floatChosen();
            break;
        case "settings":
            settingsChosen();
            break;
        }
    }

    // What is under a point of the panel, for a drag: { name } for a button
    // or row, { kind } for an arrange tile, { layout, zone } for a zone.
    function hitAt(x: real, y: real): var {
        const over = item => {
            if (!item || !item.visible) {
                return false;
            }
            const p = item.mapFromItem(panel, x, y);
            return p.x >= 0 && p.y >= 0 && p.x < item.width && p.y < item.height;
        };
        if (over(cog)) {
            return { name: "cog" };
        }
        if (over(back)) {
            return { name: "back" };
        }
        if (modes.item) {
            for (const choice of [modes.item.snapRow, modes.item.arrangeRow]) {
                if (over(choice)) {
                    return { name: choice.objectName };
                }
            }
        }
        if (over(arrangeLoader)) {
            const p = arrangeLoader.item.mapFromItem(panel, x, y);
            const kind = arrangeLoader.item.kindAt(p.x, p.y);
            return kind.length > 0 ? { kind: kind } : null;
        }
        if (over(grid)) {
            const p = grid.mapFromItem(panel, x, y);
            return grid.zoneAt(p.x, p.y);
        }
        return null;
    }

    // Keyboard. The layouts are one stop and each button and row is another;
    // `active` is empty while the layouts have the keyboard.

    property bool layoutPicked: false
    readonly property var stops: {
        if (!options) {
            return canArrange ? ["cog", ""] : [""];
        }
        const list = ["back", "snap", "arrange"];
        if (arranged) {
            list.push("");
            if (canFloat) {
                list.push("float");
            }
        }
        list.push("settings");
        return list;
    }

    function resetKeys(): void {
        layoutPicked = false;
        grid.clear();
        arrangeActive = "";
        active = "";
        if (keyed) {
            goTo(options ? (arranged ? "arrange" : "snap") : "", false);
        }
    }

    // Puts the keyboard on a stop; in the layouts, on the first or the last.
    function goTo(stop: string, last: bool): void {
        layoutPicked = false;
        grid.clear();
        arrangeActive = "";
        active = stop;
        if (stop.length > 0) {
            return;
        }
        if (arranged && !options) {
            const kinds = arrangeRow ? arrangeRow.kinds : [];
            arrangeActive = last ? kinds[kinds.length - 1] : arrangeLayout;
        } else if (last) {
            grid.selectLast();
        } else {
            grid.select(0, 0);
        }
    }

    // The stop before or after this one, round the ends for Tab.
    function step(by: int, wrap: bool): void {
        const next = stops.indexOf(active) + by;
        if (wrap || (next >= 0 && next < stops.length)) {
            goTo(stops[(next + stops.length) % stops.length], by < 0);
        }
    }

    // Moves inside the layouts; false at their edge.
    function moveInLayouts(dx: int, dy: int, tab: bool): bool {
        if (arranged && !options) {
            const kind = arrangeRow ? arrangeRow.kindFrom(arrangeActive, dx, dy, tab) : "";
            if (kind.length === 0) {
                return false;
            }
            arrangeActive = kind;
            return true;
        }
        if (dy !== 0 && grid.atEdge(dy) || tab && grid.atEnd(dx)) {
            return false;
        }
        grid.moveBy(dx, dy);
        return true;
    }

    function handleKey(event: var): bool {
        switch (event.key) {
        case Qt.Key_Escape:
            if (!options) {
                return false;
            }
            options = false;
            goTo("cog", false);
            return true;
        case Qt.Key_Left:
        case Qt.Key_Right:
            if (active.length === 0) {
                moveInLayouts(event.key === Qt.Key_Left ? -1 : 1, 0, false);
            }
            return true;
        case Qt.Key_Up:
        case Qt.Key_Down: {
            const by = event.key === Qt.Key_Up ? -1 : 1;
            if (active.length > 0 || !moveInLayouts(0, by, false)) {
                step(by, false);
            }
            return true;
        }
        case Qt.Key_Tab:
        case Qt.Key_Backtab: {
            const by = event.key === Qt.Key_Backtab ? -1 : 1;
            if (active.length > 0 || !moveInLayouts(by, 0, true)) {
                step(by, true);
            }
            return true;
        }
        case Qt.Key_Return:
        case Qt.Key_Enter:
        case Qt.Key_Space:
            if (active.length > 0) {
                press(active);
            } else if (arrangeActive.length > 0) {
                arrangeChosen(arrangeActive);
            } else if (grid.activeLayout >= 0) {
                zoneChosen(grid.activeLayout, grid.activeZone);
            }
            return true;
        }
        // Number keys work as in Windows: the first picks a layout, the
        // second picks a zone in it and snaps. An arrange layout has no
        // zones, so there one number does it.
        const n = event.key - Qt.Key_1;
        if (n < 0 || n > 8) {
            return false;
        }
        if (arranged && !options) {
            if (arrangeRow && n < arrangeRow.kinds.length) {
                arrangeChosen(arrangeRow.kinds[n]);
            }
        } else if (grid.visible) {
            if (layoutPicked && grid.activeLayout >= 0) {
                if (n < grid.zoneCount(grid.activeLayout)) {
                    zoneChosen(grid.activeLayout, n);
                }
            } else if (n < grid.layoutCount) {
                active = "";
                grid.select(n, 0);
                layoutPicked = true;
            }
        }
        return true;
    }

    // Swallows presses on the panel's own padding so they do not close it.
    MouseArea {
        anchors.fill: parent
    }

    Column {
        id: column
        x: 14
        y: 14
        width: parent.width - 28
        spacing: 10

        Item {
            width: parent.width
            // The buttons reach into the padding, so the title keeps the
            // place it has without them.
            height: Math.max(title.implicitHeight, panel.canArrange ? 20 : 0)

            PanelButton {
                id: back
                visible: panel.options
                x: -6
                anchors.verticalCenter: parent.verticalCenter
                iconName: "chevron-left"
                name: qsTr("Back")
                active: panel.active === "back"
                ring: panel.keyed && active
                interactive: panel.interactive
                onTapped: panel.press("back")
            }

            UI.Label {
                id: title
                anchors.left: parent.left
                anchors.leftMargin: back.visible ? 28 : 0
                anchors.right: parent.right
                anchors.rightMargin: cog.visible ? 28 : 0
                anchors.verticalCenter: parent.verticalCenter
                text: panel.options ? qsTr("Windows on this desktop")
                    : panel.arranged ? qsTr("Arrange this whole desktop") : qsTr("Snap this window")
                size: 12
                wrapMode: Text.Wrap
                elide: Text.ElideNone
                font.weight: UI.Style.weightSemiBold
                color: UI.Style.inkStatus
                Accessible.role: Accessible.Heading
            }

            PanelButton {
                id: cog
                visible: panel.canArrange && !panel.options
                anchors.right: parent.right
                anchors.rightMargin: -6
                anchors.verticalCenter: parent.verticalCenter
                iconName: "cog"
                name: qsTr("More options")
                active: panel.active === "cog"
                ring: panel.keyed && active
                interactive: panel.interactive
                onTapped: panel.press("cog")
            }
        }

        Loader {
            id: modes
            active: panel.options
            visible: active
            width: parent.width
            sourceComponent: Column {
                readonly property alias snapRow: snapRow
                readonly property alias arrangeRow: arrangeRow

                spacing: 6

                PanelRow {
                    id: snapRow
                    objectName: "snap"
                    choice: true
                    checked: !panel.arranged
                    title: qsTr("Snap windows")
                    description: qsTr("You place each window yourself, and it stays where you put it.")
                    active: panel.active === objectName
                    ring: panel.keyed && active
                    interactive: panel.interactive
                    onTapped: panel.press(objectName)
                }

                PanelRow {
                    id: arrangeRow
                    objectName: "arrange"
                    choice: true
                    checked: panel.arranged
                    title: qsTr("Arrange windows automatically")
                    description: qsTr("All the windows here move to fill the screen without overlapping.")
                    active: panel.active === objectName
                    ring: panel.keyed && active
                    interactive: panel.interactive
                    onTapped: panel.press(objectName)
                }
            }
        }

        UI.Label {
            visible: panel.options && panel.arranged
            width: parent.width
            topPadding: 4
            text: qsTr("Snap only this window")
            size: 12
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            font.weight: UI.Style.weightSemiBold
            color: UI.Style.inkStatus
        }

        LayoutGrid {
            id: grid
            // On an arranged desktop, one window can still be snapped from
            // the cog's side; it leaves the layout first.
            visible: panel.arranged === panel.options
            width: implicitWidth
            height: implicitHeight
            interactive: panel.interactive
            onZoneChosen: (layoutIndex, zoneIndex) => panel.zoneChosen(layoutIndex, zoneIndex)
        }

        // Loaded by its file name, see ArrangeRow.
        Loader {
            id: arrangeLoader
            active: panel.arranged
            visible: status === Loader.Ready && !panel.options
            width: parent.width
            height: item ? item.implicitHeight : 0
            source: "ArrangeRow.qml"
            onLoaded: panel.resetKeys()

            Binding {
                target: arrangeLoader.item
                property: "current"
                value: panel.arrangeLayout
                when: arrangeLoader.item !== null
            }
            Binding {
                target: arrangeLoader.item
                property: "active"
                value: panel.arrangeActive
                when: arrangeLoader.item !== null
            }
            Binding {
                target: arrangeLoader.item
                property: "ring"
                value: panel.keyed
                when: arrangeLoader.item !== null
            }
            Binding {
                target: arrangeLoader.item
                property: "interactive"
                value: panel.interactive
                when: arrangeLoader.item !== null
            }
            Connections {
                target: arrangeLoader.item
                function onChosen(kind: string): void {
                    panel.arrangeChosen(kind);
                }
            }
        }

        Loader {
            active: panel.options
            // A drag has let go of nothing yet, so it is offered only the
            // places it can be dropped.
            visible: active && panel.interactive
            width: parent.width
            sourceComponent: Column {
                spacing: 2

                PanelRow {
                    visible: panel.arranged && panel.canFloat
                    iconName: "arrange-Off"
                    title: qsTr("Take the window out of the layout, or put it back")
                    active: panel.active === "float"
                    ring: panel.keyed && active
                    interactive: panel.interactive
                    onTapped: panel.press("float")
                }

                PanelRow {
                    iconName: "cog"
                    title: qsTr("Multitasking settings")
                    active: panel.active === "settings"
                    ring: panel.keyed && active
                    interactive: panel.interactive
                    onTapped: panel.press("settings")
                }
            }
        }

        // The hint, or the name of what the pointer, a drag or the keyboard
        // is on where only a picture shows it. An arranged desktop names the
        // layout in use otherwise.
        Item {
            readonly property string text: {
                if (panel.options) {
                    return "";
                }
                if (cog.hovered || cog.active) {
                    return cog.name;
                }
                const row = arrangeLoader.item;
                if (panel.arranged && row) {
                    return row.titles[row.hovered || panel.arrangeActive || panel.arrangeLayout] || "";
                }
                return panel.hint;
            }

            visible: text.length > 0
            width: parent.width
            // As tall as the hint whatever it says, so the panel keeps its
            // size as the pointer crosses the cog.
            height: Math.max(line.implicitHeight, panel.arranged || panel.hint.length === 0 ? 0 : ruler.implicitHeight)

            UI.Label {
                id: line
                width: parent.width
                text: parent.text
                size: 12
                wrapMode: Text.Wrap
                color: UI.Style.inkMuted
            }

            UI.Label {
                id: ruler
                visible: false
                width: parent.width
                text: panel.hint
                size: 12
                wrapMode: Text.Wrap
            }
        }
    }
}
