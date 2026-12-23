pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.kitemmodels as KItemModels
import org.kde.plasma.private.systemtray as SystemTray
import org.kde.plasma.private.devicenotifier as DeviceNotifier
import org.wildos.shell as WildOS

// The Windows 11 style corner of the taskbar: the arrow that opens the hidden
// app icons, a few running apps' icons inline, and a "safely remove" icon
// while a USB drive is in use. App icons are the status icons apps publish
// (StatusNotifierItems), read through Plasma's own model. A cup shows while
// a hot corner keeps the computer awake. Plasma's widgets
// (display settings, disks and the like) are never shown here.
PlasmoidItem {
    id: tray

    // What the popup shows: "overflow" for the hidden icons, "usb" for the
    // drives that can be ejected.
    property string mode: "overflow"

    readonly property var hiddenItems: Plasmoid.configuration.hiddenItems
    readonly property int maxInline: Plasmoid.configuration.maxInline

    SystemTray.StatusNotifierModel {
        id: allItems
    }

    // Bumped whenever an icon's data changes, so the inline and hidden
    // split is worked out again.
    property int revision: 0

    // Only once the model has finished telling everyone about the change:
    // this hears of an app's icon going before the filtered list below does,
    // and filtering again at that moment left the list pointing at rows that
    // were gone, which took the whole taskbar down (#452).
    function refilter(): void {
        items.invalidateFilter();
        revision++;
    }

    Connections {
        target: allItems
        function onDataChanged() { Qt.callLater(tray.refilter); }
        function onRowsInserted() { Qt.callLater(tray.refilter); }
        function onRowsRemoved() { Qt.callLater(tray.refilter); }
        function onModelReset() { Qt.callLater(tray.refilter); }
    }

    function value(model: var, row: int, parent: var, role: string): var {
        return model.data(model.index(row, 0, parent), model.KItemModels.KRoleNames.role(role));
    }

    // Desktop plumbing, and apps that are not ready to draw yet, stay out.
    readonly property KItemModels.KSortFilterProxyModel items: KItemModels.KSortFilterProxyModel {
        sourceModel: allItems
        filterRowCallback: (row, parent) => {
            if (tray.value(allItems, row, parent, "canRender") === false) {
                return false;
            }
            const id = String(tray.value(allItems, row, parent, "itemId") || "");
            const title = String(tray.value(allItems, row, parent, "Title") || "");
            if (id.length === 0 && title.length === 0) {
                return false;
            }
            if (tray.value(allItems, row, parent, "status") === PlasmaCore.Types.HiddenStatus) {
                return false;
            }
            // Fcitx's old X11 icon comes through xembedsniproxy under its
            // window's title, blurred and with a menu that won't close. Its
            // own modern icon stays: the taskbar has no other way to pick a
            // typing method.
            if (title === "Fcitx5 Tray Window") {
                return false;
            }
            if (id === "Fcitx" && tray.inputIndicatorShown) {
                return false;
            }
            return !tray.hiddenItems.some(hidden => hidden.length > 0 && (id === hidden || title === hidden));
        }
    }

    // With the taskbar's input indicator showing, Fcitx's icon would be a
    // second one for the same thing.
    readonly property bool inputIndicatorShown: WildOS.TaskbarStyle.inputIndicator === true
        && WildOS.KeyboardName !== null && (WildOS.KeyboardName.layouts || []).length > 1
    onInputIndicatorShownChanged: items.invalidateFilter()

    onHiddenItemsChanged: items.invalidateFilter()

    // Filtering again can move rows about, so the split below is redone
    // whenever the filtered list changes shape.
    property int layoutRevision: 0

    Connections {
        target: tray.items
        function onRowsInserted() { tray.layoutRevision++; }
        function onRowsRemoved() { tray.layoutRevision++; }
        function onLayoutChanged() { tray.layoutRevision++; }
        function onModelReset() { tray.layoutRevision++; }
        function onDataChanged() { tray.layoutRevision++; }
    }

    // What Settings > Personalisation > Taskbar chose for each icon: its
    // key to "bar" or "overflow". Icons never chosen are not in it.
    readonly property var places: {
        try {
            const chosen = JSON.parse(Plasmoid.configuration.iconPlaces || "{}");
            return chosen !== null && typeof chosen === "object" ? chosen : {};
        } catch (e) {
            return {};
        }
    }

    // Many apps share one id (every Electron app is chrome_status_icon_1),
    // so an icon is known by its id and title together.
    function keyAt(row: int): string {
        return String(value(items, row, undefined, "itemId") || "") + ":" + String(value(items, row, undefined, "Title") || "");
    }

    // An icon the person placed stays where they put it. Of the rest, an
    // active app sits on the taskbar only while it is the one such app (up
    // to maxInline); once there are more, they all go behind the arrow
    // together, as Windows 11 does, so the corner never fills with icons.
    // Apps asking for attention always show. The app's own status is used,
    // not Plasma's tray settings, which this widget does not have.
    readonly property var inlineRows: {
        if (revision < 0 || layoutRevision < 0) {
            return [];
        }
        const rows = [];
        const active = [];
        for (let i = 0; i < items.count; i++) {
            const place = places[keyAt(i)];
            if (place === "bar") {
                rows.push(i);
                continue;
            }
            if (place === "overflow") {
                continue;
            }
            const status = value(items, i, undefined, "status");
            if (status === PlasmaCore.Types.NeedsAttentionStatus) {
                rows.push(i);
            } else if (status === PlasmaCore.Types.ActiveStatus) {
                active.push(i);
            }
        }
        if (active.length <= maxInline) {
            active.forEach(row => rows.push(row));
            rows.sort((a, b) => a - b);
        }
        return rows;
    }

    // The list Settings shows a switch for: every icon here now, and any
    // the person placed whose app is not running, so its switch stays.
    function publishIcons(): void {
        const seen = [];
        const here = {};
        for (let i = 0; i < items.count; i++) {
            const key = keyAt(i);
            if (here[key] === true) {
                continue;
            }
            here[key] = true;
            seen.push({
                key: key,
                title: String(value(items, i, undefined, "Title") || value(items, i, undefined, "ToolTipTitle")
                    || value(items, i, undefined, "itemId") || ""),
                icon: String(value(items, i, undefined, "IconName") || ""),
                bar: inlineRows.indexOf(i) >= 0
            });
        }
        let before = [];
        try {
            before = JSON.parse(Plasmoid.configuration.seenIcons || "[]");
        } catch (e) {
            before = [];
        }
        if (Array.isArray(before)) {
            before.forEach(icon => {
                if (icon && here[icon.key] !== true && places[icon.key] !== undefined) {
                    here[icon.key] = true;
                    seen.push({ key: icon.key, title: icon.title, icon: icon.icon, bar: places[icon.key] === "bar" });
                }
            });
        }
        const list = JSON.stringify(seen);
        if (list !== Plasmoid.configuration.seenIcons) {
            Plasmoid.configuration.seenIcons = list;
        }
    }

    // Not restarted while it runs: an app that redraws its icon all the
    // time would otherwise hold the list back for good.
    Timer {
        id: publishTimer
        interval: 1000
        onTriggered: tray.publishIcons()
    }
    onInlineRowsChanged: publishTimer.start()
    Component.onCompleted: publishTimer.start()
    readonly property int overflowCount: items.count - inlineRows.length

    // Removable drives that are mounted, for the "safely remove" icon.
    DeviceNotifier.DeviceFilterControl {
        id: removables
        filterType: DeviceNotifier.DeviceFilterControl.Removable
    }

    readonly property KItemModels.KSortFilterProxyModel mountedDrives: KItemModels.KSortFilterProxyModel {
        sourceModel: removables
        filterRowCallback: (row, parent) => tray.value(removables, row, parent, "deviceMounted") === true
    }

    Connections {
        target: removables
        function onDataChanged() { tray.mountedDrives.invalidateFilter(); }
    }

    function open(newMode: string): void {
        if (expanded && mode === newMode) {
            expanded = false;
            return;
        }
        mode = newMode;
        expanded = true;
    }

    onOverflowCountChanged: {
        if (overflowCount === 0 && mode === "overflow") {
            expanded = false;
        }
    }

    // An app's menu is open over the overflow popup: the popup stays until
    // the menu has done its work, then closes.
    property bool menuOpen: false

    function menuClosed(): void {
        menuAfter.restart();
    }

    Timer {
        id: menuAfter
        interval: 150
        onTriggered: {
            tray.menuOpen = false;
            tray.expanded = false;
        }
    }

    hideOnWindowDeactivate: !menuOpen
    Plasmoid.backgroundHints: PlasmaCore.Types.NoBackground
    Plasmoid.title: qsTr("App icons")
    // Hidden, not Passive, when there is nothing to show: the panel then
    // leaves the empty tray out, so it adds no gap between the divider and
    // Wi-Fi, volume and battery.
    Plasmoid.status: items.count > 0 || mountedDrives.count > 0 || WildOS.KeepAwake.active ? PlasmaCore.Types.ActiveStatus : PlasmaCore.Types.HiddenStatus
    toolTipMainText: ""
    toolTipSubText: ""

    // Built once, a few seconds after the taskbar loads, instead of on the
    // first click, which made that first open stutter while it compiled the
    // flyout and read its icons (Start does the same at load). The delay
    // keeps it out of the busy moments of signing in; each flyout has its
    // own so they are built one at a time. Once built it is kept, as Plasma
    // keeps any flyout after its first open. Not under Save memory, which
    // builds it on the first click instead.
    Timer {
        interval: 6000
        running: !WildOS.TaskbarStyle.saveMemory
        onTriggered: tray.preloadFullRepresentation = true
    }

    preferredRepresentation: compactRepresentation
    compactRepresentation: TrayRow {
        tray: tray
    }
    fullRepresentation: TrayPopup {
        tray: tray
    }
}
