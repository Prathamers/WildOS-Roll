import QtQuick
import org.kde.kwin as KWin

// A Windows app opens where it was last time (board 9.11). Wayland leaves
// placing windows to the compositor, so this script does it for wildos-rdp:
// the client keeps each app's place between sessions (Placements and
// SavePlacement on org.wildos.RemoteApp), and this puts the app's first
// window there as it opens and reports where it is moved to. Only a place
// the person chose counts: one dragged to, not one a maximise, a tile or an
// arranged desktop gave it.
//
// The loading window an app opens in while Windows gets it ready comes up
// in the middle of the screen the person is using, where they clicked.
//
// Every other window goes where Windows has it, as it would on Windows: an
// app that lays out windows of its own (a bar along the top, panels below)
// looks as it does there. wildos-rdp offers each window as it shows
// (TakePlacement, by app id and size), and hears where it is after every
// move (Placed), so Windows always has it in the same place.
Item {
    id: root

    property var places: ({})
    property bool loaded: false
    property var waiting: []
    // KWin's window id to wildos-rdp's key for it.
    property var keys: ({})

    function appOf(window) {
        const id = String(window.desktopFileName || window.resourceClass || "");
        // Windows apps the agent knows (wildos-winmode-*) and ones it does
        // not (windows-*, named after their program by wildos-rdp).
        return id.startsWith("wildos-winmode-") || id.startsWith("windows-") ? id : "";
    }

    function placeable(window) {
        // A full screen window has no place of its own: it is the screen.
        return window && !window.deleted && window.normalWindow && !window.transient && !window.fullScreen && root.appOf(window) !== "";
    }

    function openFor(app, except) {
        return KWin.Workspace.windows.some(w => w !== except && !w.deleted && root.appOf(w) === app && w.normalWindow);
    }

    Component {
        id: callComponent
        KWin.DBusCall {
            service: "org.wildos.RemoteApp"
            path: "/org/wildos/RemoteApp"
            dbusInterface: "org.wildos.RemoteApp"
        }
    }

    function call(method, args, done) {
        const c = callComponent.createObject(root, { method: method, arguments: args });
        c.finished.connect(values => {
            if (done) {
                done(values);
            }
            c.destroy();
        });
        c.failed.connect(() => c.destroy());
        c.call();
    }

    function windowsApp(window) {
        return window && !window.deleted && window.normalWindow && root.appOf(window) !== "";
    }

    function clamped(window, x, y) {
        const g = window.frameGeometry;
        const area = KWin.Workspace.clientArea(KWin.Workspace.PlacementArea, window);
        if (area && area.width > 0) {
            x = Math.max(area.x, Math.min(x, area.x + area.width - Math.min(g.width, area.width)));
            y = Math.max(area.y, Math.min(y, area.y + area.height - Math.min(g.height, area.height)));
        }
        return Qt.point(x, y);
    }

    function report(window) {
        const key = root.keys[String(window.internalId)];
        if (key === undefined || window.deleted || window.fullScreen) {
            return;
        }
        const g = window.frameGeometry;
        root.call("Placed", [key, Math.round(g.x), Math.round(g.y)]);
    }

    function place(window) {
        const p = root.places[root.appOf(window)];
        if (!p || root.openFor(root.appOf(window), window)) {
            return;
        }
        const g = window.frameGeometry;
        // Never off screen: a monitor that has gone since brings it back.
        const at = root.clamped(window, p.x, p.y);
        window.frameGeometry = Qt.rect(at.x, at.y, g.width, g.height);
    }

    function remember(window) {
        if (!root.placeable(window) || window.maximizeMode !== 0 || window.tile) {
            return;
        }
        const g = window.frameGeometry;
        const app = root.appOf(window);
        root.places[app] = { x: Math.round(g.x), y: Math.round(g.y) };
        root.call("SavePlacement", [app, Math.round(g.x), Math.round(g.y)]);
    }

    function centre(window) {
        const g = window.frameGeometry;
        const area = KWin.Workspace.clientArea(KWin.Workspace.PlacementArea, KWin.Workspace.activeScreen, KWin.Workspace.currentDesktop);
        if (!area || area.width <= 0) {
            return;
        }
        const x = area.x + Math.max(0, (area.width - g.width) / 2);
        const y = area.y + Math.max(0, (area.height - g.height) / 2);
        window.frameGeometry = Qt.rect(Math.round(x), Math.round(y), g.width, g.height);
    }

    function track(window) {
        // Every change goes to Windows, so the app there is where it is here;
        // only the person's own moves are kept as the app's place.
        window.frameGeometryChanged.connect(() => {
            if (window.move || window.resize || window.deleted) {
                return;
            }
            Qt.callLater(() => root.report(window));
        });
        window.interactiveMoveResizeFinished.connect(() => {
            root.remember(window);
            root.report(window);
        });
    }

    // The app's first window at its remembered place.
    function arrive(window) {
        if (!root.placeable(window)) {
            return;
        }
        if (root.loaded) {
            root.place(window);
            return;
        }
        root.waiting.push(window);
        root.call("Placements", [], values => {
            try {
                root.places = JSON.parse(values[0]);
            } catch (e) {
                root.places = {};
            }
            root.loaded = true;
            const pending = root.waiting;
            root.waiting = [];
            pending.forEach(w => {
                if (!w.deleted) {
                    root.place(w);
                }
            });
        });
    }

    Connections {
        target: KWin.Workspace

        function onWindowAdded(window) {
            if (!root.windowsApp(window)) {
                return;
            }
            root.track(window);
            const g = window.frameGeometry;
            root.call("TakePlacement", [root.appOf(window), Math.round(g.width), Math.round(g.height)], values => {
                let offer = null;
                try {
                    offer = values[0] ? JSON.parse(values[0]) : null;
                } catch (e) {
                    offer = null;
                }
                if (window.deleted) {
                    return;
                }
                if (offer && offer.key !== undefined) {
                    root.keys[String(window.internalId)] = String(offer.key);
                }
                if (offer && offer.tray) {
                    // A tray icon's menu: on top, and no app of its own.
                    window.skipTaskbar = true;
                    window.skipSwitcher = true;
                    window.skipPager = true;
                    window.keepAbove = true;
                }
                if (offer && offer.loading) {
                    root.centre(window);
                } else if (offer && offer.x !== undefined && !window.fullScreen) {
                    const at = root.clamped(window, offer.x, offer.y);
                    const now = window.frameGeometry;
                    window.frameGeometry = Qt.rect(at.x, at.y, now.width, now.height);
                } else if (!offer || !offer.tray) {
                    root.arrive(window);
                }
                Qt.callLater(() => root.report(window));
            });
        }

        function onWindowRemoved(window) {
            delete root.keys[String(window.internalId)];
        }
    }
}
