import QtQuick
import QtQml.Models
import org.kde.kwin as KWin

import "layouts.js" as Layouts

// Wild OS snap layouts for KWin 6.3, which has quick tiling and a tile editor
// but no layout picker. Three ways in, one picker:
//
//  - Hover the maximise button for a moment: the picker drops down under it.
//  - Drag a window to the top edge of the screen: the picker appears at the
//    top centre; drop the window on a zone. Dropping on the edge itself still
//    maximises, as before.
//  - Meta+Z: the picker opens for the active window with keyboard control.
//
// This is a scene effect rather than a KWin script because only effects can
// take the keyboard, which Meta+Z needs. The hover and drag pickers are
// ordinary flyout windows owned by the same effect.
//
// Snap assist, as in Windows: once a window lands in a zone, by any of those
// or by KWin's own quick tiling (edge drag, Meta+arrow, the window menu), the
// other zones of its layout offer the remaining windows, one zone at a time.
// It shares the scene with Meta+Z; `mode` says which one the scene shows.
//
// On a desktop whose windows are arranged automatically, all three pickers
// show the arrange layouts instead, and the cog in the picker leads to the
// other way (SnapPanel).
KWin.SceneEffect {
    id: effect

    // The Workspace.clientArea option for the area a window maximises into,
    // which leaves out the taskbar.
    readonly property int maximizeArea: 2

    // "layouts" for Meta+Z, "assist" for snap assist.
    property string mode: "layouts"

    readonly property bool showLayouts: effect.configuration.ShowLayouts !== false
    readonly property bool assistEnabled: effect.configuration.SnapAssist !== false

    onShowLayoutsChanged: {
        if (!showLayouts) {
            hideFlyout();
        }
    }

    property var target: null

    // KWin creates one per screen, outside this file's context, so the
    // scene finds this effect through SceneView rather than by id.
    delegate: PickerScene {}

    function eligible(window: var): bool {
        return window !== null && window !== undefined
            && window.normalWindow && !window.specialWindow
            && window.moveable && window.resizeable
            && !window.fullScreen && !window.minimized;
    }

    function areaFor(output: var): rect {
        if (!output) {
            return Qt.rect(0, 0, 0, 0);
        }
        return KWin.Workspace.clientArea(maximizeArea, output, KWin.Workspace.currentDesktop);
    }

    // Wild OS apps that draw their own title bar, so tabs (Files) or search
    // (Store) can sit in it. Each has 46 px window buttons with close at the
    // right edge and maximise beside it; the value is the title bar height.
    readonly property var wildosTitleBars: ({
        "org.wildos.files": 42,
        "org.wildos.settings": 42,
        "org.wildos.store": 52,
        "org.wildos.terminal": 42,
        "org.wildos.taskmanager": 46
    })

    // The maximise button of a window with a server-drawn title bar or a
    // known Wild OS one, or an empty rect for other windows that draw their
    // own (their buttons are unknown).
    function anchorRectFor(window: var): rect {
        if (!eligible(window)) {
            return Qt.rect(0, 0, 0, 0);
        }
        // KWin reports these by their app id, and does not count a title bar
        // the app draws itself as a border, so they are matched by name.
        const ownTitle = wildosTitleBars[window.resourceClass];
        if (ownTitle !== undefined) {
            const f = window.frameGeometry;
            return Qt.rect(f.x + f.width - 92, f.y, 46, ownTitle);
        }
        if (window.noBorder) {
            return Qt.rect(0, 0, 0, 0);
        }
        const frame = window.frameGeometry;
        const titleHeight = window.clientGeometry.y - frame.y;
        if (titleHeight < 16) {
            return Qt.rect(0, 0, 0, 0);
        }
        return Layouts.maximiseButtonRect(frame, titleHeight, window.maximizeMode, effect.configuration);
    }

    Component {
        id: busCall
        KWin.DBusCall {}
    }

    // One D-Bus call; done gets its reply, failed runs when nothing answers.
    function call(service: string, path: string, dbusInterface: string, method: string, args: var, done: var, failed: var): void {
        const call = busCall.createObject(effect, {
            service: service, path: path, dbusInterface: dbusInterface, method: method, arguments: args
        });
        call.finished.connect(reply => {
            if (done) {
                done(reply && reply.length > 0 ? reply[0] : undefined);
            }
            call.destroy();
        });
        call.failed.connect(() => {
            if (failed) {
                failed();
            }
            call.destroy();
        });
        call.call();
    }

    // Arranged windows: wildos-shell's wildos_tiling plugin.
    function tiling(method: string, args: var, done: var, failed: var): void {
        call("org.kde.KWin", "/Tiling", "org.kde.KWin.Tiling", method, args, done, failed);
    }

    function effectLoaded(name: string, done: var): void {
        call("org.kde.KWin", "/Effects", "org.kde.kwin.Effects", "isEffectLoaded", [name], done, () => done(false));
    }

    // Whether the picker's desktop is snapped or arranged. One picker is up
    // at a time, for this window on this screen, and it follows the desktop
    // while it is up.
    property var arrangeWindow: null
    property var arrangeOutput: null
    property bool canArrange: false
    property string arrangeLayout: "Off"
    property int arrangeAsked: 0

    // The desktop a window's picker is about: its own, or the one in use for
    // a window on every desktop.
    function desktopOf(window: var): var {
        return window.desktops.length === 1 ? window.desktops[0] : KWin.Workspace.currentDesktop;
    }

    // Asked before the picker shows, so it opens with the right layouts.
    // done runs once it is known, or known that there is no plugin.
    function readArrange(window: var, output: var, done: var): void {
        const asked = ++arrangeAsked;
        if (window !== arrangeWindow || output !== arrangeOutput) {
            arrangeWindow = window;
            arrangeOutput = output;
            canArrange = false;
            arrangeLayout = "Off";
        }
        const answer = (can, layout) => {
            if (asked !== arrangeAsked) {
                return;
            }
            arrangeLayout = layout;
            canArrange = can;
            if (done) {
                done();
            }
        };
        if (!window || !output) {
            answer(false, "Off");
            return;
        }
        tiling("layoutFor", [desktopOf(window).id, output.name], layout => {
            // Docked windows fill the screen their own way, and the plugin
            // arranges nothing while they are on.
            effectLoaded("wildos_docked", docked => answer(!docked, String(layout || "Off")));
        }, () => answer(false, "Off"));
    }

    function rereadArrange(): void {
        if (visible || flyout.visible || dwellTimer.running || dragWindow !== null) {
            readArrange(arrangeWindow, arrangeOutput, null);
        }
    }

    Loader {
        id: arrangeWatch
        source: "ArrangeWatch.qml"
    }

    Connections {
        target: arrangeWatch.item

        function onChanged(): void {
            effect.rereadArrange();
        }
    }

    Connections {
        target: effect.arrangeWindow

        function onDesktopsChanged(): void {
            effect.rereadArrange();
        }
    }

    // Turns arranging on, in the layout the desktop had last, or off, which
    // puts its windows back where they were.
    function setArranged(window: var, output: var, on: bool): void {
        if (!window || !output) {
            return;
        }
        if (on) {
            arrangeWith(window, output, "Resume");
        } else {
            tiling("setLayoutFor", [desktopOf(window).id, output.name, "Off"], null, null);
        }
    }

    // Takes the window out of the layout at its own size, or puts it back.
    function toggleFloat(window: var): void {
        if (window) {
            KWin.Workspace.activeWindow = window;
            tiling("toggleFloat", [], null, null);
        }
    }

    // plasmashell opens it, as KWin has no way to start an app in front.
    function openSettings(): void {
        const screen = KWin.Workspace.activeScreen;
        call("org.kde.plasmashell", "/org/wildos/Shell", "org.wildos.Shell", "Open",
             ["multitasking", screen ? screen.name : ""], null, null);
    }

    // A snap zone chosen for a window on an arranged desktop takes it out of
    // the layout first, or the layout would put it straight back. A window
    // that is in no layout is left as it is.
    function snap(window: var, layoutIndex: int, zoneIndex: int, output: var): void {
        if (!eligible(window) || layoutIndex < 0 || zoneIndex < 0) {
            return;
        }
        const place = () => snapNow(window, layoutIndex, zoneIndex, output);
        tiling("floatWindow", [String(window.internalId)], place, place);
    }

    function snapNow(window: var, layoutIndex: int, zoneIndex: int, output: var): void {
        if (!eligible(window) || layoutIndex < 0 || zoneIndex < 0) {
            return;
        }
        const screen = output ?? window.output;
        // Halves and quarters go through quick tiling, whose tile change
        // would offer assist a second time.
        quietTimer.restart();
        placeWindow(window, layoutIndex, zoneIndex, screen);
        offerAssist(window, layoutIndex, zoneIndex, screen);
    }

    function placeWindow(window: var, layoutIndex: int, zoneIndex: int, output: var): void {
        if (!eligible(window) || layoutIndex < 0 || zoneIndex < 0) {
            return;
        }
        const zone = Layouts.layouts[layoutIndex].zones[zoneIndex];
        const screen = output ?? window.output;
        const rect = Layouts.zoneRect(zone, areaFor(screen));
        if (Layouts.sameRect(window.frameGeometry, rect)) {
            return;
        }
        const slot = Layouts.quickTileSlot(zone);
        // Quick tile shortcuts act on the active window on its own screen,
        // and pressing one for the tile a window already has would undo it.
        if (slot.length > 0 && window.output === screen) {
            KWin.Workspace.activeWindow = window;
            KWin.Workspace[slot]();
            return;
        }
        if (window.maximizeMode !== 0) {
            window.setMaximize(false, false);
        }
        if (window.tile) {
            window.tile = null;
        }
        window.frameGeometry = rect;
        KWin.Workspace.activeWindow = window;
    }

    // Meta+Z

    function open(): void {
        const window = KWin.Workspace.activeWindow;
        if (!showLayouts || !eligible(window)) {
            return;
        }
        hideFlyout();
        // Clears an assist waiting between zones.
        close();
        target = window;
        readArrange(window, window.output, () => {
            if (target === window && mode === "layouts") {
                visible = true;
            }
        });
    }

    function close(): void {
        const assisting = mode === "assist";
        visible = false;
        resumeTimer.stop();
        target = null;
        mode = "layouts";
        assistOutput = null;
        assistLayout = -1;
        assistZones = [];
        assistWindows = [];
        assistIndex = -1;
        // The windows assist just placed report their new tiles late on
        // Wayland, and must not start it again.
        if (assisting) {
            quietTimer.restart();
        }
    }

    function choose(layoutIndex: int, zoneIndex: int): void {
        const window = target;
        close();
        snap(window, layoutIndex, zoneIndex, window ? window.output : null);
    }

    function chooseArrange(kind: string): void {
        const window = target;
        close();
        arrangeWith(window, window ? window.output : null, kind);
    }

    function chooseMode(arrange: bool): void {
        const window = target;
        close();
        setArranged(window, window ? window.output : null, arrange);
    }

    function chooseFloat(): void {
        const window = target;
        close();
        toggleFloat(window);
    }

    KWin.ShortcutHandler {
        name: "Wild OS snap layouts"
        text: qsTr("Show snap layouts for the active window")
        sequence: "Meta+Z"
        onActivated: effect.visible ? effect.close() : effect.open()
    }

    // Snap assist

    property var assistOutput: null
    property int assistLayout: -1
    // Zone indices still to fill, the one on offer first.
    property var assistZones: []
    // Windows on offer, most recently used first.
    property var assistWindows: []
    property int assistIndex: -1
    property var pendingAssist: null

    function onCurrentDesktop(window: var): bool {
        const desktop = KWin.Workspace.currentDesktop;
        const activity = KWin.Workspace.currentActivity;
        return (window.onAllDesktops || window.desktops.includes(desktop))
            && (window.activities.length === 0 || window.activities.includes(activity));
    }

    // Normal windows on the screen and desktop that could fill a zone,
    // minimised ones included, as Windows offers them.
    function assistCandidates(output: var, exclude: var): var {
        return KWin.Workspace.stackingOrder.filter(w => !w.deleted
            && w.normalWindow && !w.specialWindow && !w.skipTaskbar
            && w.moveable && w.resizeable && !w.fullScreen
            && w.output === output && onCurrentDesktop(w)
            && !exclude.includes(w)).reverse();
    }

    // A zone another window already fills needs no suggestion: one that
    // fills it exactly, or a tiled one that covers it, such as a half under
    // the quarter just snapped beside it.
    function zoneTaken(rect: rect, output: var, ignore: var): bool {
        const covers = f => f.x <= rect.x + 2 && f.y <= rect.y + 2
            && f.x + f.width >= rect.x + rect.width - 2 && f.y + f.height >= rect.y + rect.height - 2;
        return KWin.Workspace.stackingOrder.some(w => w !== ignore && !w.deleted
            && w.normalWindow && !w.minimized && w.output === output && onCurrentDesktop(w)
            && (Layouts.sameRect(w.frameGeometry, rect) || (w.tile && covers(w.frameGeometry))));
    }

    function offerAssist(window: var, layoutIndex: int, zoneIndex: int, output: var): void {
        if (!assistEnabled || visible || !window || !output) {
            return;
        }
        const offer = () => {
            pendingAssist = { window: window, layout: layoutIndex, zone: zoneIndex, output: output };
            assistTimer.restart();
        };
        // On an arranged desktop the layout places the other windows, so
        // assist has nothing to offer there.
        if (window.desktops.length !== 1) {
            offer();
            return;
        }
        tiling("layoutFor", [window.desktops[0].id, output.name], layout => {
            if (!layout || layout === "Off") {
                offer();
            }
        }, offer);
    }

    function startAssist(): void {
        const p = pendingAssist;
        pendingAssist = null;
        if (p === null || visible || !assistEnabled || !eligible(p.window) || p.window.output !== p.output) {
            return;
        }
        const area = areaFor(p.output);
        const zones = Layouts.layouts[p.layout].zones;
        const empty = [];
        for (let z = 0; z < zones.length; ++z) {
            if (z !== p.zone && !zoneTaken(Layouts.zoneRect(zones[z], area), p.output, p.window)) {
                empty.push(z);
            }
        }
        const windows = assistCandidates(p.output, [p.window]);
        if (empty.length === 0 || windows.length === 0) {
            return;
        }
        hideFlyout();
        target = null;
        assistOutput = p.output;
        assistLayout = p.layout;
        assistZones = empty;
        assistWindows = windows;
        assistIndex = 0;
        mode = "assist";
        visible = true;
    }

    function assistChoose(window: var): void {
        if (mode !== "assist" || assistZones.length === 0 || !assistWindows.includes(window)) {
            return;
        }
        const zone = assistZones[0];
        quietTimer.restart();
        if (window.minimized) {
            window.minimized = false;
        }
        placeWindow(window, assistLayout, zone, assistOutput);
        const rest = assistZones.slice(1);
        const windows = assistWindows.filter(w => w !== window);
        if (rest.length === 0 || windows.length === 0) {
            close();
            return;
        }
        assistZones = rest;
        assistWindows = windows;
        assistIndex = 0;
        // The scene steps aside while the window takes its place, so the
        // real desktop shows it landing, then comes back for the next zone.
        // Kept up instead, the scene stopped redrawing cleanly once a window
        // under it was resized.
        visible = false;
        resumeTimer.restart();
    }

    function assistMove(step: int): void {
        const count = assistWindows.length;
        if (count > 0) {
            assistIndex = assistIndex < 0 ? 0 : (assistIndex + step + count) % count;
        }
    }

    // KWin's own quick tiling (edge drag, Meta+arrow, the window menu) tells
    // effects nothing but the window's new tile. A tile that matches a zone
    // of one of the layouts counts as snapping into that zone.
    function tileChangedFor(window: var): void {
        if (quietTimer.running || visible || !assistEnabled) {
            return;
        }
        const tile = window ? window.tile : null;
        if (!tile || !eligible(window)) {
            return;
        }
        const r = tile.relativeGeometry;
        const near = (a, b) => Math.abs(a - b) < 0.01;
        for (let l = 0; l < Layouts.layouts.length; ++l) {
            const zones = Layouts.layouts[l].zones;
            for (let z = 0; z < zones.length; ++z) {
                const zone = zones[z];
                if (near(r.x, zone[0]) && near(r.y, zone[1]) && near(r.width, zone[2]) && near(r.height, zone[3])) {
                    offerAssist(window, l, z, window.output);
                    return;
                }
            }
        }
    }

    // Long enough for a drag's flyout and KWin's own snap outline to go and
    // for a Wayland window to take its new size before the scene redraws it.
    Timer {
        id: assistTimer
        interval: 200
        onTriggered: effect.startAssist()
    }

    Timer {
        id: quietTimer
        interval: 800
    }

    Timer {
        id: resumeTimer
        interval: 250
        onTriggered: {
            if (effect.mode === "assist" && effect.assistZones.length > 0 && effect.assistWindows.length > 0) {
                effect.visible = true;
            }
        }
    }

    Instantiator {
        model: KWin.WindowModel {}

        delegate: Connections {
            id: watch
            target: model.window

            function onTileChanged(): void {
                effect.tileChangedFor(watch.target);
            }
        }
    }

    // Hover and drag

    property var dragWindow: null
    // What a drag is over in the picker (SnapPanel.hitAt), or null.
    property var dragHit: null
    property var hoverWindow: null
    property rect hoverButton: Qt.rect(0, 0, 0, 0)

    function inside(p: point, r: rect, margin: real): bool {
        return r.width > 0 && p.x >= r.x - margin && p.x < r.x + r.width + margin
            && p.y >= r.y - margin && p.y < r.y + r.height + margin;
    }

    function hideFlyout(): void {
        dwellTimer.stop();
        leaveTimer.stop();
        turnTimer.stop();
        zonePreview.hide();
        flyout.visible = false;
        flyout.grid.clear();
        flyout.target = null;
        flyout.options = false;
        lightDrag(null);
    }

    // Arranges the window's desktop, with it as the main window. A window on
    // every desktop is in no layout, so only the desktop is arranged.
    function arrangeWith(window: var, output: var, kind: string): void {
        if (!window || !output) {
            return;
        }
        if (window.desktops.length === 1) {
            tiling("arrangeWith", [String(window.internalId), kind], null, null);
        } else {
            tiling("setLayoutFor", [desktopOf(window).id, output.name, kind], null, null);
        }
    }

    // Under the maximise button, kept on the screen.
    function placeHover(): void {
        const button = hoverButton;
        const area = KWin.Workspace.clientArea(maximizeArea, flyout.target);
        flyout.place(Math.max(area.x + 8, Math.min(button.x + button.width / 2 - flyout.panelWidth / 2, area.x + area.width - flyout.panelWidth - 8)),
                     Math.max(area.y + 8, Math.min(button.y + button.height + 6, area.y + area.height - flyout.panelHeight - 8)));
    }

    function showHoverFlyout(): void {
        const window = hoverWindow;
        flyout.mode = "hover";
        flyout.target = window;
        flyout.output = window.output;
        flyout.grid.clear();
        placeHover();
        flyout.visible = true;
    }

    function showDragFlyout(output: var): void {
        const area = areaFor(output);
        flyout.mode = "drag";
        flyout.target = dragWindow;
        flyout.output = output;
        flyout.grid.clear();
        flyout.options = false;
        // Another screen than the one asked about as the drag began.
        if (arrangeWindow !== dragWindow || arrangeOutput !== output) {
            readArrange(dragWindow, output, null);
        }
        flyout.place(area.x + (area.width - flyout.panelWidth) / 2, area.y + 12);
        flyout.visible = true;
    }

    function trackDrag(p: point): void {
        const output = KWin.Workspace.screenAt(p);
        if (!output) {
            return;
        }
        const area = areaFor(output);
        // KWin maximises a window released within 5px of the top; the
        // picker opens on the same gesture and sits just below that band.
        const atTop = p.y <= area.y + 5;
        const showing = flyout.visible && flyout.mode === "drag" && flyout.output === output;
        if (!showing) {
            if (!atTop) {
                return;
            }
            showDragFlyout(output);
        } else if (!atTop && !inside(p, flyout.globalRect(), 24)) {
            hideFlyout();
            return;
        }
        lightDrag(flyout.hitAtGlobal(p.x, p.y));
    }

    // Lights what a drag is over and remembers it for the drop. The cog and
    // the back arrow cannot be dropped on, so resting on one turns the panel
    // over.
    function lightDrag(hit: var): void {
        if (JSON.stringify(hit) === JSON.stringify(dragHit)) {
            return;
        }
        dragHit = hit;
        flyout.active = hit?.name ?? "";
        flyout.arrangeActive = hit?.kind ?? "";
        if (flyout.active === "cog" || flyout.active === "back") {
            turnTimer.restart();
        } else {
            turnTimer.stop();
        }
        if (hit?.zone === undefined) {
            flyout.grid.clear();
            zonePreview.hide();
            return;
        }
        flyout.grid.select(hit.layout, hit.zone);
        const area = areaFor(flyout.output);
        const appearing = !zonePreview.visible;
        zonePreview.showAt(previewRect(Layouts.layouts[hit.layout].zones[hit.zone], area), area);
        // The preview spans the work area, so the picker the pointer is on
        // stays above it.
        if (appearing) {
            flyout.raise();
        }
    }

    Timer {
        id: turnTimer
        interval: 450
        onTriggered: {
            if (flyout.visible && flyout.mode === "drag" && effect.dragHit !== null) {
                flyout.options = effect.dragHit.name === "cog";
                effect.lightDrag(null);
            }
        }
    }

    // The zone on screen, held 10px off the screen's edges and 4px off the
    // neighbouring zones, as Snap.dc draws it.
    function previewRect(zone: var, area: rect): rect {
        const r = Layouts.zoneRect(zone, area);
        const left = zone[0] < 0.001 ? 10 : 4;
        const top = zone[1] < 0.001 ? 10 : 4;
        const right = zone[0] + zone[2] > 0.999 ? 10 : 4;
        const bottom = zone[1] + zone[3] > 0.999 ? 10 : 4;
        return Qt.rect(r.x + left, r.y + top, r.width - left - right, r.height - top - bottom);
    }

    ZonePreview {
        id: zonePreview
    }

    function trackHover(p: point): void {
        if (flyout.visible && flyout.mode === "hover") {
            if (inside(p, hoverButton, 2) || inside(p, flyout.globalRect(), 8)) {
                leaveTimer.stop();
            } else if (!leaveTimer.running) {
                leaveTimer.start();
            }
            return;
        }
        const window = KWin.Workspace.windowAt(p, 1)[0] ?? null;
        const button = anchorRectFor(window);
        if (button.width > 0 && inside(p, button, 0)) {
            if (hoverWindow !== window || !dwellTimer.running) {
                hoverWindow = window;
                hoverButton = button;
                dwellTimer.restart();
                readArrange(window, window.output, null);
            }
        } else if (dwellTimer.running) {
            dwellTimer.stop();
            hoverWindow = null;
        }
    }

    Timer {
        id: dwellTimer
        interval: 450
        onTriggered: {
            const p = KWin.Workspace.cursorPos;
            if (effect.eligible(effect.hoverWindow) && effect.inside(p, effect.hoverButton, 0)) {
                effect.showHoverFlyout();
            }
        }
    }

    Timer {
        id: leaveTimer
        interval: 300
        onTriggered: effect.hideFlyout()
    }

    Flyout {
        id: flyout
        canArrange: effect.canArrange
        arrangeLayout: effect.arrangeLayout
        canFloat: target !== null && target.desktops.length === 1
        onDismissed: effect.hideFlyout()
        onArrangeChosen: kind => {
            const window = flyout.target;
            effect.hideFlyout();
            effect.arrangeWith(window, window ? window.output : null, kind);
        }
        onModeChosen: arrange => {
            const window = flyout.target;
            effect.hideFlyout();
            effect.setArranged(window, window ? window.output : null, arrange);
        }
        onFloatChosen: {
            const window = flyout.target;
            effect.hideFlyout();
            effect.toggleFloat(window);
        }
        onSettingsChosen: {
            effect.hideFlyout();
            effect.openSettings();
        }
        // The cog's side is taller, and so may be the other layouts.
        onPanelHeightChanged: {
            if (visible && mode === "hover") {
                effect.placeHover();
            }
        }
        onZoneChosen: (layoutIndex, zoneIndex) => {
            const window = flyout.target;
            effect.hideFlyout();
            effect.snap(window, layoutIndex, zoneIndex, window ? window.output : null);
        }
    }

    Connections {
        target: KWin.Workspace

        function onCursorPosChanged(): void {
            if (effect.visible || !effect.showLayouts) {
                return;
            }
            const p = KWin.Workspace.cursorPos;
            const active = KWin.Workspace.activeWindow;
            if (active && active.move && effect.eligible(active)) {
                if (effect.dragWindow !== active) {
                    effect.hideFlyout();
                    effect.dragWindow = active;
                    effect.readArrange(active, KWin.Workspace.screenAt(p), null);
                }
                effect.trackDrag(p);
                return;
            }
            // A drag that ended without KWin reporting it, for instance when
            // the window closed mid-move, must not leave the picker behind.
            if (effect.dragWindow !== null) {
                effect.dragWindow = null;
                effect.hideFlyout();
            }
            effect.trackHover(p);
        }

        function onWindowRemoved(window: var): void {
            if (window === effect.arrangeWindow) {
                effect.arrangeWindow = null;
            }
            if (window === flyout.target || window === effect.hoverWindow) {
                effect.hideFlyout();
                effect.hoverWindow = null;
            }
            if (window === effect.target) {
                effect.close();
            }
            if (effect.mode === "assist" && effect.assistWindows.includes(window)) {
                effect.assistWindows = effect.assistWindows.filter(w => w !== window);
                effect.assistIndex = Math.min(effect.assistIndex, effect.assistWindows.length - 1);
                if (effect.assistWindows.length === 0) {
                    effect.close();
                }
            }
        }

        function onWindowActivated(): void {
            if (flyout.visible && flyout.mode === "hover") {
                effect.hideFlyout();
            }
        }

        // Assist offers the windows of one desktop; another desktop has
        // others, and a picker belongs to a window that has gone from view.
        function onCurrentDesktopChanged(): void {
            if (effect.mode === "assist" || (effect.target && !effect.onCurrentDesktop(effect.target))) {
                effect.close();
            }
            if (flyout.visible && flyout.mode === "hover") {
                effect.hideFlyout();
            }
            effect.rereadArrange();
        }

        function onScreensChanged(): void {
            effect.seedTiles();
        }
    }

    // A hover picker belongs to where the button was; if the window moves or
    // changes size (the maximise button was clicked, say) it goes away.
    Connections {
        target: flyout.mode === "hover" ? flyout.target : null

        function onFrameGeometryChanged(): void {
            effect.hideFlyout();
        }
    }

    Connections {
        target: effect.dragWindow

        function onInteractiveMoveResizeFinished(): void {
            const window = effect.dragWindow;
            const hit = effect.dragHit;
            const output = flyout.output;
            const arranged = effect.canArrange && effect.arrangeLayout !== "Off";
            effect.dragWindow = null;
            effect.hideFlyout();
            if (hit === null) {
                return;
            }
            if (hit.kind !== undefined) {
                effect.arrangeWith(window, output, hit.kind);
            } else if (hit.zone !== undefined) {
                effect.snap(window, hit.layout, hit.zone, output);
            } else if (hit.name === (arranged ? "snap" : "arrange")) {
                effect.setArranged(window, output, !arranged);
            }
        }
    }

    // KWin's own default for the tile editor (Meta+T) is three columns at
    // 25/50/25, which suits ultrawide screens but leaves a narrow strip on
    // ordinary ones. Screens that still have that untouched default get two
    // halves instead; anything a person has set up is left alone. Tile
    // layouts are stored per monitor, so this cannot be shipped as config.
    function seedTiles(): void {
        const near = (a, b) => Math.abs(a - b) < 0.01;
        for (const output of KWin.Workspace.screens) {
            const manager = KWin.Workspace.tilingForScreen(output);
            if (!manager || !manager.rootTile) {
                continue;
            }
            const tiles = manager.rootTile.tiles;
            if (tiles.length !== 3 || tiles.some(t => t.tiles.length > 0)) {
                continue;
            }
            const g = tiles.map(t => t.relativeGeometry);
            const untouched = near(g[0].x, 0) && near(g[0].width, 0.25)
                && near(g[1].x, 0.25) && near(g[1].width, 0.5)
                && near(g[2].x, 0.75) && near(g[2].width, 0.25)
                && g.every(r => near(r.y, 0) && near(r.height, 1));
            const geometry = output.geometry;
            if (untouched && geometry.width / geometry.height < 2) {
                tiles[1].remove();
            }
        }
    }

    Component.onCompleted: seedTiles()
}
