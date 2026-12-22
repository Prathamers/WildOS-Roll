pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.ksvg as KSvg
import WildOS.UI as UI
import org.wildos.shell as WildOS

// The quick settings flyout. Plasma's theme draws the glass, so this item
// stays transparent and only paints what sits on it. Sizes come from the
// design's outer edge, with the theme's frame margins taken off.
FocusScope {
    id: flyout

    required property var quick

    // "" is the tiles and sliders; "wifi", "bluetooth" and "vpn" are the
    // detail pages a tile's chevron opens in place, and "output" the one
    // the chevron beside the volume opens.
    property string page: ""
    property bool editing: false

    readonly property var network: quick.network
    readonly property var audio: quick.audio
    readonly property var bluetooth: quick.bluetooth
    readonly property var power: quick.power
    readonly property var dnd: quick.dnd

    KSvg.FrameSvgItem {
        id: frame
        imagePath: "dialogs/background"
        visible: false
    }

    readonly property real edgeLeft: frame.margins.left
    readonly property real edgeRight: frame.margins.right
    readonly property real edgeTop: frame.margins.top
    readonly property real edgeBottom: frame.margins.bottom

    readonly property real innerWidth: Metrics.flyoutWidth - 2 * (Metrics.glassBorder + Metrics.pad)
    readonly property real pageHeight: 344
    readonly property bool hasVolume: audio !== null && audio.available
    readonly property bool hasBrightness: power !== null && power.brightnessAvailable
    // The room between the taskbar and the far edge of the screen, 14 px off
    // the taskbar as every pop-up sits and 12 px in from the edge. Content
    // taller than that (music, many tiles and several sliders on a small or
    // scaled up screen) scrolls above the battery band.
    readonly property Item trayButton: quick.compactRepresentationItem
    readonly property real barHeight: WildOS.TaskbarStyle.vertical || !trayButton || !trayButton.Window.window ? 0 : trayButton.Window.window.height
    readonly property real chromeHeight: 2 * Metrics.glassBorder + Metrics.pad + Metrics.sectionGap + Metrics.footerHeight
    readonly property real bodyRoom: trayButton && trayButton.Screen.height > 0
        ? Math.max(120, trayButton.Screen.height - barHeight - 14 - 12 - chromeHeight) : Number.POSITIVE_INFINITY
    readonly property bool overflowing: page === "" && mainBody.implicitHeight > bodyRoom
    readonly property real bodyHeight: Math.min(bodyRoom, page === "" ? mainBody.implicitHeight : pageHeight)
    readonly property real glassHeight: chromeHeight + bodyHeight

    readonly property real contentWidth: Metrics.flyoutWidth - edgeLeft - edgeRight
    readonly property real contentHeight: glassHeight - edgeTop - edgeBottom

    Layout.minimumWidth: contentWidth
    Layout.preferredWidth: contentWidth
    Layout.maximumWidth: contentWidth
    Layout.minimumHeight: contentHeight
    Layout.preferredHeight: contentHeight
    Layout.maximumHeight: contentHeight
    UI.NoPopupResize {}

    // Plasma reopens a pop-up at the size it had when it last closed and
    // did not always follow a height that changed later: a monitor's
    // brightness found a few seconds after sign-in (DDC is slow) left the
    // window one row short, the sliders spilled over Power mode and the
    // volume went out of sight. As Start does, the window is set itself.
    function fitWindow(): void {
        const popupWindow = flyout.Window.window;
        if (!popupWindow || contentHeight <= 0) {
            return;
        }
        const w = Math.round(contentWidth + edgeLeft + edgeRight);
        const h = Math.round(contentHeight + edgeTop + edgeBottom);
        if (popupWindow.width !== w) {
            popupWindow.width = w;
        }
        if (popupWindow.height !== h) {
            popupWindow.height = h;
        }
    }
    onContentHeightChanged: fitWindow()
    onContentWidthChanged: fitWindow()
    Window.onWindowChanged: fitWindow()
    onVisibleChanged: {
        if (visible) {
            fitWindow();
        }
    }

    focus: true

    // A volume or brightness change can take the keyboard from the flyout
    // for a moment (a monitor's brightness goes through the display setup,
    // and the level pill shows on the main display), and Plasma closes a
    // pop-up whenever it loses the keyboard, so the flyout shut in the middle
    // of a drag (#373). While a slider is held, and for a moment after the
    // last change, losing the keyboard with the pointer still on the flyout
    // leaves it open, and it takes the keyboard back afterwards. A click
    // anywhere else still closes it at once.
    readonly property bool levelHeld: brightnessRow.held || volumeSlider.pressed
    readonly property bool keepOpen: levelHeld || levelSettle.running
    // The keyboard went while a level was being set.
    property bool keyboardTaken: false

    function levelAdjusted(): void {
        levelSettle.restart();
    }

    onLevelHeldChanged: levelSettle.restart()

    Timer {
        id: levelSettle
        interval: 1500
    }

    HoverHandler {
        id: pointerOn
    }

    Binding {
        target: flyout.quick
        property: "hideOnWindowDeactivate"
        value: !flyout.keepOpen
        restoreMode: Binding.RestoreBindingOrValue
    }

    Connections {
        target: flyout.Window.window
        enabled: flyout.keepOpen && flyout.quick.expanded
        function onActiveChanged() {
            const popupWindow = flyout.Window.window;
            if (popupWindow.active) {
                flyout.keyboardTaken = false;
            } else if (flyout.levelHeld || pointerOn.hovered) {
                flyout.keyboardTaken = true;
            } else {
                flyout.quick.expanded = false;
            }
        }
    }

    onKeepOpenChanged: {
        const popupWindow = flyout.Window.window;
        if (keepOpen || !keyboardTaken) {
            return;
        }
        keyboardTaken = false;
        if (!flyout.quick.expanded || !popupWindow || popupWindow.active) {
            return;
        }
        // Moved away since, or another window of the shell has the keyboard
        // (Start, say): closed, as it would have been.
        if (!pointerOn.hovered || Qt.application.state === Qt.ApplicationActive) {
            flyout.quick.expanded = false;
            return;
        }
        popupWindow.requestActivate();
        regainCheck.restart();
    }

    // If the keyboard cannot be had back, the flyout closes.
    Timer {
        id: regainCheck
        interval: 400
        onTriggered: {
            const popupWindow = flyout.Window.window;
            if (!flyout.keepOpen && flyout.quick.expanded && popupWindow && !popupWindow.active) {
                flyout.quick.expanded = false;
            }
        }
    }

    // Plasma's own close on a press outside waits on the setting held off
    // above, so it is done here meanwhile.
    Connections {
        target: WildOS.Session
        enabled: flyout.keepOpen && flyout.quick.expanded
        function onPressed(window, x, y) {
            if (WildOS.Session.windowWithin(window, flyout.Window.window)) {
                return;
            }
            // The tray button opens and closes the flyout by itself.
            const button = flyout.quick.compactRepresentationItem;
            if (button && window === button.Window.window && button.contains(button.mapFromItem(null, x, y))) {
                return;
            }
            flyout.quick.expanded = false;
        }
    }

    // Tiles for hardware the computer does not have are left out, as Windows
    // does, rather than shown greyed out (EmptyStates.dc): on a desktop PC
    // Ethernet moves up to the first slot. Cast and Accessibility fill the
    // free slots of a six-tile grid, or stay once someone adds them.
    readonly property var builtInTiles: ["wifi", "ethernet", "bluetooth", "flight", "dnd", "nightlight", "vpn", "cast", "accessibility", "awake", "arrange"]
    // In the order they were dragged into in edit mode, with any tile that
    // order does not name after them.
    readonly property var allTiles: {
        const saved = Array.from(quick.tileOrder || []).filter(id => builtInTiles.indexOf(id) >= 0);
        return saved.concat(builtInTiles.filter(id => saved.indexOf(id) < 0));
    }
    readonly property var fillers: ["cast", "accessibility", "awake", "arrange"]
    readonly property var presentTiles: allTiles.filter(id => tileApplies(id))

    // Edit mode: the tile being dragged and the one whose place it would take.
    property string dragTile: ""
    property string dropTile: ""

    function tileAt(x: real, y: real): string {
        for (let i = 0; i < tiles.count; i++) {
            const tile = tiles.itemAt(i);
            if (tile && x >= tile.x && x < tile.x + tile.width && y >= tile.y && y < tile.y + tile.height) {
                return tile.modelData;
            }
        }
        return "";
    }

    // Puts one tile in another's place; the ones between shuffle along.
    function moveTile(id: string, onto: string): void {
        const order = allTiles.filter(t => t !== id);
        const from = allTiles.indexOf(id);
        const to = allTiles.indexOf(onto);
        if (from < 0 || to < 0 || from === to) {
            return;
        }
        order.splice(to, 0, id);
        quick.setTileOrder(order);
    }

    // The keyboard's way: one place earlier or later among the tiles shown.
    function stepTile(id: string, step: int): void {
        const at = shownTiles.indexOf(id);
        const to = at + step;
        if (at < 0 || to < 0 || to >= shownTiles.length) {
            return;
        }
        moveTile(id, shownTiles[to]);
        Qt.callLater(() => {
            const tile = tiles.itemAt(to);
            if (tile) {
                tile.toggleButton.forceActiveFocus(Qt.TabFocusReason);
            }
        });
    }
    readonly property var visibleTiles: {
        const core = presentTiles.filter(id => fillers.indexOf(id) < 0 && quick.hiddenTiles.indexOf(id) < 0);
        const extra = presentTiles.filter(id => fillers.indexOf(id) >= 0 && quick.hiddenTiles.indexOf(id) < 0);
        const chosen = extra.filter(id => quick.addedTiles.indexOf(id) >= 0);
        const free = extra.filter(id => chosen.indexOf(id) < 0).slice(0, Math.max(0, 6 - core.length - chosen.length));
        return presentTiles.filter(id => core.indexOf(id) >= 0 || chosen.indexOf(id) >= 0 || free.indexOf(id) >= 0);
    }
    readonly property var shownTiles: editing ? presentTiles : visibleTiles

    function tileApplies(id: string): bool {
        switch (id) {
        case "wifi":
            return network !== null && network.wifiAvailable;
        case "ethernet":
            return network !== null && (network.wiredAvailable || network.wiredConnected);
        case "bluetooth":
            return bluetooth !== null && bluetooth.available;
        case "flight":
            return network !== null && network.flightAvailable;
        case "dnd":
            return dnd !== null;
        case "nightlight":
            return power !== null && power.nightLightAvailable;
        case "vpn":
            return network !== null;
        case "cast":
            return true;
        case "accessibility":
            return quick.access !== null;
        case "awake":
            return power !== null;
        case "arrange":
            return quick.arrange !== null && quick.arrange.running;
        }
        return false;
    }

    function tileInfo(id: string): var {
        const net = network;
        switch (id) {
        case "wifi": {
            const status = !net.wifiEnabled ? qsTr("Off")
                : net.wifiConnected ? quick.connectionWords : qsTr("Not connected");
            return {
                label: net.wifiConnected ? net.activeWifiName : "Wi-Fi",
                status: status,
                icon: Icons.wifi,
                fill: Icons.wifiDot,
                checked: net.wifiEnabled,
                hasPage: true,
                pageName: qsTr("Show Wi-Fi networks"),
                description: net.wifiConnected ? qsTr("Wi-Fi, %1, %2").arg(net.activeWifiName).arg(status) : qsTr("Wi-Fi, %1").arg(status)
            };
        }
        case "ethernet": {
            const status = net.wiredConnected ? quick.connectionWords : qsTr("Not connected");
            return {
                label: "Ethernet",
                status: status,
                icon: Icons.ethernetPort,
                fill: "",
                checked: net.wiredConnected,
                switchable: false,
                hasPage: true,
                pageName: qsTr("Show Ethernet connections"),
                description: "Ethernet, " + status
            };
        }
        case "bluetooth": {
            const device = bluetooth.enabled && bluetooth.connectedDevices.length > 0 ? bluetooth.connectedDevices[0].name : "";
            // Named after the connected device, as the Wi-Fi tile is after
            // its network and as Windows 11 does.
            return {
                label: device.length > 0 ? device : "Bluetooth",
                status: !bluetooth.enabled ? qsTr("Off") : device.length > 0 ? device : qsTr("Not connected"),
                icon: Icons.bluetooth,
                fill: "",
                checked: bluetooth.enabled,
                hasPage: true,
                pageName: qsTr("Show Bluetooth devices"),
                description: !bluetooth.enabled ? qsTr("Bluetooth, off") : device.length > 0 ? qsTr("Bluetooth, connected to %1").arg(device) : qsTr("Bluetooth, on")
            };
        }
        case "flight":
            return {
                label: qsTr("Flight mode"),
                status: "",
                icon: Icons.flight,
                fill: "",
                checked: net.flightMode,
                hasPage: false,
                pageName: "",
                description: net.flightMode ? qsTr("Wireless connections are off") : qsTr("Off")
            };
        case "dnd":
            return {
                label: qsTr("Do not disturb"),
                status: "",
                icon: Icons.moon,
                fill: "",
                checked: dnd.active,
                hasPage: false,
                pageName: "",
                description: dnd.active ? qsTr("Notifications are kept quiet") : qsTr("Off")
            };
        case "nightlight":
            return {
                label: qsTr("Night light"),
                status: "",
                icon: Icons.sun,
                fill: "",
                checked: quick.nightLightOn,
                hasPage: false,
                pageName: "",
                description: quick.nightLightOn ? qsTr("Warmer colours on") : qsTr("Off")
            };
        case "vpn": {
            // Windows names the VPN under the tile once it is connected.
            const status = net.vpnConnected ? net.connectedVpnName
                : net.vpnActive ? qsTr("Connecting")
                : net.vpnConfigured ? qsTr("Not connected") : qsTr("Not set up");
            return {
                label: "VPN",
                status: status,
                icon: Icons.vpn,
                fill: "",
                checked: net.vpnActive,
                hasPage: true,
                pageName: qsTr("Show VPN connections"),
                description: net.vpnConnected ? qsTr("VPN, connected to %1").arg(net.connectedVpnName) : qsTr("VPN, %1").arg(status.toLowerCase())
            };
        }
        // Wild OS has no wireless display (Miracast) support yet, so Cast
        // opens the display settings, where a second screen plugged in by
        // cable is set up, rather than pretending to search.
        case "cast":
            return {
                label: qsTr("Cast"),
                status: "",
                icon: Icons.cast,
                fill: "",
                checked: false,
                switchable: false,
                hasPage: false,
                pageName: "",
                description: qsTr("Opens display settings to set up another screen")
            };
        case "accessibility":
            return {
                label: qsTr("Accessibility"),
                status: "",
                icon: Icons.accessibility,
                fill: "",
                checked: quick.access.anyOn,
                switchable: false,
                hasPage: false,
                pageName: "",
                description: quick.access.anyOn ? qsTr("Some accessibility features are on. Opens the list") : qsTr("Opens magnifier and colour settings")
            };
        // Arranged windows (ArrangeWindows.dc, board 4). A tile has one line
        // of text, so when it is on the layout's name is the text, as the
        // Wi-Fi tile shows the network's name.
        case "arrange": {
            const arranged = quick.arrange.arranged;
            const name = flyout.arrangeTitles[quick.arrange.layout] || "";
            return {
                label: arranged ? name : qsTr("Arrange windows"),
                status: "",
                icon: UI.Icons.paths["arrange-" + (arranged ? quick.arrange.layout : "MasterStack")] || "",
                fill: "",
                checked: arranged,
                hasPage: true,
                pageName: qsTr("Show layouts"),
                description: arranged ? name : qsTr("Off")
            };
        }
        case "awake": {
            const until = quick.keepAwakeUntil > 0
                ? qsTr("Until %1").arg(Qt.locale(UI.RegionFormat.time).toString(new Date(quick.keepAwakeUntil), UI.TimeFormat.shortFormat)) : "";
            return {
                label: qsTr("Keep awake"),
                status: quick.keepingAwake ? until : "",
                icon: Icons.coffee,
                fill: "",
                checked: quick.keepingAwake,
                hasPage: false,
                pageName: "",
                description: !quick.keepingAwake ? qsTr("Off")
                    : until.length > 0 ? qsTr("The screen stays on and the computer won't sleep %1").arg(until.toLowerCase())
                    : qsTr("The screen stays on and the computer won't sleep until you turn this off")
            };
        }
        }
        return {};
    }

    function toggle(id: string): void {
        const net = network;
        switch (id) {
        case "wifi":
            net.setWifiEnabled(!net.wifiEnabled);
            break;
        case "ethernet":
            showPage("ethernet");
            break;
        case "bluetooth":
            bluetooth.setEnabled(!bluetooth.enabled);
            break;
        case "flight":
            net.setFlightMode(!net.flightMode);
            break;
        case "dnd":
            dnd.setActive(!dnd.active);
            break;
        case "nightlight":
            quick.setNightLight(!quick.nightLightOn);
            break;
        case "vpn":
            if (!net.toggleVpn()) {
                showPage("vpn");
            }
            break;
        case "cast":
            quick.openSettings("display");
            break;
        case "accessibility":
            showPage("accessibility");
            break;
        case "awake":
            quick.keepAwake(quick.keepingAwake ? -1 : 0);
            break;
        case "arrange":
            // On: the layout this desktop had last.
            quick.arrange.setLayout(quick.arrange.arranged ? "Off" : "Resume");
            break;
        }
    }

    // The settings page each tile's menu offers; a tile with no page of its
    // own in Settings has no settings row.
    readonly property var tileSettings: ({
        "wifi": [qsTr("Wi-Fi settings"), "network"],
        "ethernet": [qsTr("Network settings"), "network"],
        "flight": [qsTr("Network settings"), "network"],
        "vpn": [qsTr("Network settings"), "network"],
        "bluetooth": [qsTr("Bluetooth settings"), "bluetooth"],
        "dnd": [qsTr("Notification settings"), "notifications"],
        "nightlight": [qsTr("Night light settings"), "nightlight"],
        "cast": [qsTr("Display settings"), "display"],
        "arrange": [qsTr("Arrange windows settings"), "arrange"]
    })

    readonly property var arrangeTitles: ({
        "MasterStack": qsTr("Main and side"),
        "Columns": qsTr("Columns"),
        "CenterTile": qsTr("Centre focus"),
        "Stacked": qsTr("Stacked"),
        "Monocle": qsTr("One at a time"),
        "AutoGrid": qsTr("Grid"),
        "Emerge": qsTr("Scrolling strip")
    })

    function openTileMenu(id: string, item: Item, x: real, y: real): void {
        const info = tileInfo(id);
        const entries = [];
        if (info.switchable !== false) {
            entries.push({ text: info.checked ? qsTr("Turn off") : qsTr("Turn on"), icon: "menu-power", run: () => flyout.toggle(id) });
        }
        if (id === "awake") {
            entries.push({ text: qsTr("For 1 hour"), icon: "clock", run: () => flyout.quick.keepAwake(60) });
            entries.push({ text: qsTr("For 4 hours"), icon: "clock", run: () => flyout.quick.keepAwake(240) });
            entries.push({ text: qsTr("Until I turn it off"), icon: "clock", run: () => flyout.quick.keepAwake(0) });
            if (info.checked) {
                entries.push({ text: qsTr("Turn off"), icon: "menu-power", run: () => flyout.quick.keepAwake(-1) });
            }
            entries.push({ separator: true });
            entries.push({ text: qsTr("Power settings"), icon: "menu-settings", run: () => flyout.quick.openSettings("power") });
            entries.push({ separator: true });
            entries.push({ text: qsTr("Edit quick settings"), icon: "menu-apps", run: () => flyout.editing = true });
            tileMenu.entries = entries;
            tileMenu.popup(item, x, y);
            return;
        }
        const settings = tileSettings[id];
        if (settings) {
            entries.push({ text: settings[0], icon: "menu-settings", run: () => flyout.quick.openSettings(settings[1]) });
        }
        if (entries.length > 0) {
            entries.push({ separator: true });
        }
        entries.push({ text: qsTr("Edit quick settings"), icon: "menu-apps", run: () => flyout.editing = true });
        tileMenu.entries = entries;
        tileMenu.popup(item, x, y);
    }

    UI.Menu {
        id: tileMenu
        minimumWidth: 280
    }

    // Windows' names for the three power-profiles-daemon modes.
    function modeLabel(mode: string): string {
        return mode === "power-saver" ? qsTr("Best power efficiency")
            : mode === "performance" ? qsTr("Best performance")
            : mode === "balanced" ? qsTr("Balanced") : mode;
    }

    function showPage(name: string): void {
        page = name;
        editing = false;
        if (Nav.keyboard) {
            Qt.callLater(() => pageLoader.item && pageLoader.item.focusFirst());
        }
    }

    function showMain(): void {
        const from = page;
        page = "";
        if (Nav.keyboard && from === "output") {
            outputButton.forceActiveFocus(Qt.BacktabFocusReason);
        } else if (Nav.keyboard) {
            const index = shownTiles.indexOf(from);
            const tile = index >= 0 ? tiles.itemAt(index) : null;
            if (tile) {
                (tile.hasPage ? tile.pageButton : tile.toggleButton).forceActiveFocus(Qt.BacktabFocusReason);
            }
        }
    }

    function reset(): void {
        page = "";
        editing = false;
        Nav.keyboard = false;
        scroller.contentY = 0;
        flyout.forceActiveFocus();
    }

    Connections {
        target: flyout.quick
        function onExpandedChanged() {
            if (flyout.quick.expanded) {
                flyout.reset();
            }
        }
    }

    Keys.onPressed: event => {
        if (event.key === Qt.Key_Escape) {
            if (page !== "") {
                showMain();
            } else if (editing) {
                editing = false;
            } else {
                quick.expanded = false;
            }
            event.accepted = true;
            return;
        }
        if ([Qt.Key_Tab, Qt.Key_Backtab, Qt.Key_Up, Qt.Key_Down, Qt.Key_Left, Qt.Key_Right].indexOf(event.key) >= 0) {
            Nav.keyboard = true;
        }
        event.accepted = false;
    }

    HoverHandler {
        onPointChanged: Nav.keyboard = false
    }

    Item {
        id: body
        x: Metrics.glassBorder + Metrics.pad - flyout.edgeLeft
        y: Metrics.glassBorder + Metrics.pad - flyout.edgeTop
        width: flyout.innerWidth
        height: flyout.bodyHeight

        // Reaches out to the sides, over the top and down to the band, so a
        // knob, a focus ring or a badge at the edge is not cut off when it
        // scrolls.
        Flickable {
            id: scroller
            readonly property real sideRoom: 12
            readonly property real topRoom: 8

            visible: flyout.page === ""
            x: -sideRoom
            y: -topRoom
            width: parent.width + 2 * sideRoom
            height: parent.height + topRoom + Metrics.sectionGap
            contentWidth: width
            contentHeight: flyout.overflowing ? mainBody.implicitHeight + topRoom + Metrics.sectionGap : height
            clip: flyout.overflowing
            // In edit mode a drag moves a tile, so only the wheel and the
            // scroll bar scroll.
            interactive: flyout.overflowing && !flyout.editing
            boundsBehavior: Flickable.StopAtBounds
            T.ScrollBar.vertical: UI.ScrollBar {}
            onContentHeightChanged: returnToBounds()

            function scrollTo(position: real): void {
                contentY = Math.max(0, Math.min(contentHeight - height, position));
            }

            // Tab and the arrows bring what they land on into view.
            function reveal(item: Item): void {
                let owner = item;
                while (owner && owner !== mainBody) {
                    owner = owner.parent;
                }
                if (!flyout.overflowing || !owner) {
                    return;
                }
                const top = item.mapToItem(contentItem, 0, 0).y;
                if (top - topRoom < contentY) {
                    scrollTo(top - topRoom);
                } else if (top + item.height + topRoom > contentY + height) {
                    scrollTo(top + item.height + topRoom - height);
                }
            }

            Connections {
                target: flyout.Window.window
                enabled: flyout.overflowing
                function onActiveFocusItemChanged() {
                    if (Nav.keyboard) {
                        scroller.reveal(flyout.Window.window.activeFocusItem);
                    }
                }
            }

            WheelHandler {
                enabled: flyout.overflowing && flyout.editing
                acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                onWheel: event => scroller.scrollTo(scroller.contentY - (event.pixelDelta.y || event.angleDelta.y / 2))
            }

            // Laid out by hand: the sliders are 44 px tall for touch, but the design
            // spaces them by their 20 px visible height, so each row sits 12 px
            // above and below where the design draws it.
            Item {
                id: mainBody
                visible: flyout.page === ""
                x: scroller.sideRoom
                y: scroller.topRoom
                width: flyout.innerWidth
                // Back from a detail page, the tiles slide in from the left, as
                // the page slid in from the right.
                transform: UI.Reveal {
                    item: mainBody
                    dx: -UI.Style.travelMedium
                }

                // EmptyStates.dc: the 18 px icon rows sit 14 px apart, 18 px
                // under the tiles. A row for hardware that is not there (no
                // sound device, no built-in screen) is left out entirely.
                readonly property real gridHeight: grid.visible ? grid.implicitHeight : 0
                // What is playing sits above the tiles, a section of its own.
                readonly property real mediaHeight: mediaLoader.item && mediaLoader.item.available ? mediaLoader.item.implicitHeight : 0
                readonly property real mediaTop: addressBanner.needed ? addressBanner.implicitHeight + Metrics.sectionGap : 0
                readonly property real gridTop: mediaTop + (mediaHeight > 0 ? mediaHeight + Metrics.sectionGap : 0)
                readonly property real slidersTop: gridTop + (grid.visible ? gridHeight + Metrics.sectionGap : 0) - 13
                implicitHeight: volumeRow.visible ? volumeRow.y + 44 - 13
                    : brightnessRow.visible ? brightnessRow.y + brightnessRow.implicitHeight - 13
                    : grid.visible ? gridTop + gridHeight
                    : mediaTop + mediaHeight

                AddressBanner {
                    id: addressBanner
                    width: parent.width
                    network: flyout.network
                    visible: needed
                }

                // Loaded on its own, like the backends, so a computer without
                // Plasma's media player support still gets the rest.
                Loader {
                    id: mediaLoader
                    y: mainBody.mediaTop
                    width: parent.width
                    source: "MediaCard.qml"
                }

                GridLayout {
                    id: grid
                    y: mainBody.gridTop
                    width: parent.width
                    visible: tiles.count > 0
                    columns: 3
                    columnSpacing: Metrics.tileGap
                    rowSpacing: Metrics.tileGap

                    Repeater {
                        id: tiles
                        model: flyout.shownTiles

                        Tile {
                            id: tile
                            required property string modelData
                            readonly property var info: flyout.tileInfo(modelData)

                            // Equal thirds whatever the label lengths.
                            Layout.preferredWidth: (grid.width - 2 * Metrics.tileGap) / 3
                            Layout.maximumWidth: Layout.preferredWidth
                            // A row is as tall as its tallest tile, so a wrapped name lines up.
                            Layout.fillHeight: true
                            label: info.label
                            status: info.status
                            iconPath: info.icon
                            iconFill: info.fill
                            checked: info.checked
                            switchable: info.switchable !== false
                            hasPage: info.hasPage
                            pageName: info.pageName
                            description: info.description
                            editing: flyout.editing
                            shown: flyout.visibleTiles.indexOf(modelData) >= 0
                            dragging: flyout.dragTile === modelData
                            dropTarget: flyout.dropTile === modelData && flyout.dragTile !== modelData
                            onDragStarted: flyout.dragTile = modelData
                            onDragMoved: (x, y) => {
                                const at = tile.mapToItem(grid, x, y);
                                flyout.dropTile = flyout.tileAt(at.x, at.y);
                            }
                            onDragEnded: drop => {
                                const id = flyout.dragTile;
                                const onto = flyout.dropTile;
                                flyout.dragTile = "";
                                flyout.dropTile = "";
                                // After this tile's own handler has returned:
                                // the new order rebuilds every tile.
                                if (drop && onto.length > 0) {
                                    Qt.callLater(() => flyout.moveTile(id, onto));
                                }
                            }
                            onMoveRequested: step => flyout.stepTile(modelData, step)
                            onToggled: flyout.toggle(modelData)
                            onPageRequested: flyout.showPage(modelData)
                            onEditToggled: flyout.quick.setTileShown(modelData, !shown)
                            onMenuRequested: (x, y) => flyout.openTileMenu(modelData, tile, x, y)
                        }
                    }
                }

                BrightnessRows {
                    id: brightnessRow
                    visible: flyout.hasBrightness
                    y: mainBody.slidersTop
                    width: parent.width
                    power: flyout.power
                    quick: flyout.quick
                    onAdjusted: flyout.levelAdjusted()
                }

                Item {
                    id: volumeRow
                    visible: flyout.hasVolume
                    y: brightnessRow.visible ? brightnessRow.y + brightnessRow.pitch : mainBody.slidersTop
                    width: parent.width
                    height: 44

                    UI.IconButton {
                        // Centred on the design's 18 px icon at the left edge.
                        x: 9 - width / 2
                        anchors.verticalCenter: parent.verticalCenter
                        width: 32
                        height: 32
                        tip: flyout.hasVolume && flyout.audio.muted ? qsTr("Unmute") : qsTr("Mute")

                        VolumeGlyph {
                            anchors.centerIn: parent
                            width: 18
                            height: 18
                            oneWave: true
                            strokeWidth: 2
                            percent: flyout.audio ? flyout.audio.percent : 0
                            muted: flyout.hasVolume && flyout.audio.muted
                        }

                        onClicked: flyout.audio.toggleMute()
                    }

                    UI.Slider {
                        id: volumeSlider
                        anchors.left: parent.left
                        anchors.leftMargin: 32
                        anchors.right: parent.right
                        anchors.rightMargin: 32
                        anchors.verticalCenter: parent.verticalCenter
                        height: 44
                        flat: true
                        wheelEnabled: true
                        accessibleName: qsTr("Volume")
                        dimmed: flyout.hasVolume && flyout.audio.muted
                        value: flyout.hasVolume ? flyout.audio.percent : 0
                        onMoved: {
                            flyout.audio.setPercent(value);
                            flyout.levelAdjusted();
                        }
                    }

                    // Speakers or headphones: the list of where sound can play,
                    // as the chevron beside Windows' volume slider opens.
                    UI.IconButton {
                        id: outputButton
                        // Its chevron mirrors the speaker at the other end.
                        x: parent.width - 9 - width / 2
                        anchors.verticalCenter: parent.verticalCenter
                        width: 32
                        height: 32
                        iconName: "chevron"
                        iconSize: 14
                        stroke: 2.2
                        tip: qsTr("Choose a sound output")
                        onClicked: flyout.showPage("output")
                    }
                }
            }
        }

        Loader {
            id: pageLoader
            anchors.fill: parent
            active: flyout.page !== ""
            transform: UI.Reveal {
                item: pageLoader
                key: flyout.page
                dx: UI.Style.travelMedium
            }
            sourceComponent: flyout.page === "wifi" ? wifiPage
                : flyout.page === "ethernet" ? wiredPage
                : flyout.page === "bluetooth" ? bluetoothPage
                : flyout.page === "vpn" ? vpnPage
                : flyout.page === "output" ? outputPage
                : flyout.page === "accessibility" ? accessibilityPage
                : flyout.page === "arrange" ? arrangePage : null
        }
    }

    // By file name: see ArrangePage.qml.
    Component {
        id: arrangePage
        Item {
            function focusFirst(): void {
                if (inner.item) {
                    inner.item.focusFirst();
                }
            }

            Loader {
                id: inner
                anchors.fill: parent
                // The page's quick is required, so it is given as it is made.
                Component.onCompleted: setSource("ArrangePage.qml", { quick: flyout.quick })
                onLoaded: item.back.connect(flyout.showMain)
            }
        }
    }

    Component {
        id: wifiPage
        WifiPage {
            quick: flyout.quick
            onBack: flyout.showMain()
        }
    }

    Component {
        id: wiredPage
        WiredPage {
            quick: flyout.quick
            onBack: flyout.showMain()
        }
    }

    Component {
        id: bluetoothPage
        BluetoothPage {
            quick: flyout.quick
            onBack: flyout.showMain()
        }
    }

    Component {
        id: accessibilityPage
        AccessibilityPage {
            quick: flyout.quick
            onBack: flyout.showMain()
        }
    }

    Component {
        id: outputPage
        OutputPage {
            quick: flyout.quick
            onBack: flyout.showMain()
        }
    }

    Component {
        id: vpnPage
        VpnPage {
            quick: flyout.quick
            onBack: flyout.showMain()
        }
    }

    // The darker battery band along the foot, edge to edge inside the glass
    // border, with its lower corners following the frame's radius.
    Rectangle {
        id: band
        anchors.left: parent.left
        anchors.leftMargin: Metrics.glassBorder - flyout.edgeLeft
        anchors.right: parent.right
        anchors.rightMargin: Metrics.glassBorder - flyout.edgeRight
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Metrics.glassBorder - flyout.edgeBottom
        height: Metrics.footerHeight
        color: UI.Style.surfaceBand
        bottomLeftRadius: Metrics.frameRadius - Metrics.glassBorder
        bottomRightRadius: Metrics.frameRadius - Metrics.glassBorder

        Rectangle {
            anchors.top: parent.top
            anchors.left: parent.left
            anchors.right: parent.right
            height: 1
            color: UI.Style.tone(0.08)
        }

        RowLayout {
            anchors.left: parent.left
            anchors.leftMargin: 20
            anchors.right: buttons.left
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10
            visible: !flyout.editing && flyout.power !== null && flyout.power.hasBattery

            BatteryGlyph {
                Layout.preferredWidth: 22
                Layout.preferredHeight: 18
                percent: flyout.power ? flyout.power.percent : 0
                charging: flyout.power ? flyout.power.pluggedIn : false
                low: flyout.quick.batteryLow
            }

            UI.Label {
                text: qsTr("%1%").arg(flyout.power ? flyout.power.percent : 0)
                font.weight: UI.Style.weightMedium
                Accessible.name: qsTr("Battery %1").arg(text)
            }

            UI.Label {
                Layout.fillWidth: true
                text: flyout.quick.batteryDetail
                size: 12
                color: UI.Style.inkMuted
            }
        }

        // No battery: the row becomes Power mode (EmptyStates.dc), the
        // power-profiles-daemon setting Windows calls the same. Choosing it
        // lists the modes this computer offers.
        T.AbstractButton {
            id: powerModeButton
            visible: !flyout.editing && flyout.power !== null && !flyout.power.hasBattery && flyout.power.powerModesAvailable
            anchors.left: parent.left
            anchors.leftMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            width: Math.min(modeRow.implicitWidth + 16, buttons.x - 12 - x)
            height: 40
            padding: 0
            hoverEnabled: true
            focusPolicy: Qt.StrongFocus
            Accessible.role: Accessible.ButtonMenu
            Accessible.name: qsTr("Power mode, %1").arg(modeRow.modeName)
            onClicked: powerMenu.popup(powerModeButton, 0, -powerMenu.height - 6)

            background: Rectangle {
                radius: UI.Style.radiusSm
                // Fades in on hover and clears at once, so moving along a list
                // never lights two items. It comes before the colour so it sees
                // the change in hover first.
                Behavior on color {
                    enabled: powerModeButton.hovered
                    ColorAnimation { duration: UI.Style.hoverDuration }
                }
                color: powerModeButton.down ? UI.Style.surfacePressed : powerModeButton.hovered ? UI.Style.surfaceHover : UI.Style.surfaceHoverClear

                UI.FocusRing {
                    visible: powerModeButton.visualFocus || (powerModeButton.activeFocus && Nav.keyboard)
                    targetRadius: UI.Style.radiusSm
                }
            }

            contentItem: Item {
                RowLayout {
                    id: modeRow
                    readonly property string modeName: flyout.modeLabel(flyout.power ? flyout.power.powerMode : "")
                    x: 8
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 10

                    UI.Glyph {
                        Layout.preferredWidth: 18
                        Layout.preferredHeight: 18
                        path: Icons.bolt
                        strokeWidth: 1.9
                    }

                    UI.Label {
                        text: qsTr("Power mode")
                        font.weight: UI.Style.weightMedium
                    }

                    UI.Label {
                        text: modeRow.modeName
                        size: 12
                        color: UI.Style.inkMuted
                    }
                }
            }

            UI.Menu {
                id: powerMenu
                entries: (flyout.power ? flyout.power.powerModes : []).map(mode => ({
                    text: flyout.modeLabel(mode),
                    checked: flyout.power.powerMode === mode,
                    run: () => flyout.power.setPowerMode(mode)
                }))
            }
        }

        UI.Label {
            visible: flyout.editing
            anchors.left: parent.left
            anchors.leftMargin: 20
            anchors.right: buttons.left
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("Choose the tiles to show. Drag to rearrange.")
            size: 12
            color: UI.Style.inkMuted
        }

        Row {
            id: buttons
            anchors.right: parent.right
            // The design's 40 px buttons, 12 px from the edge and 10 px apart.
            anchors.rightMargin: 12
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10

            UI.IconButton {
                id: editButton
                visible: flyout.page === ""
                width: 40
                height: 40
                radius: 10
                iconName: flyout.editing ? "check" : "pencil"
                iconSize: 17
                stroke: flyout.editing ? 2 : 1.8
                checked: flyout.editing
                tip: flyout.editing ? qsTr("Done editing quick settings") : qsTr("Edit quick settings")
                onClicked: flyout.editing = !flyout.editing
            }

            UI.IconButton {
                width: 40
                height: 40
                radius: 10
                iconName: "cog"
                iconSize: 17
                stroke: 1.6
                tip: qsTr("Open Settings")
                onClicked: flyout.quick.openSettings("")
            }
        }
    }
}
