import QtQuick
import QtQuick.Templates as T
import WildOS.UI as UI
import org.wildos.edgewidgets

// One edge's stack on one display, outside edit mode: a thin layer-shell
// surface below windows, so the desktop keeps every click outside the
// widgets themselves.
Window {
    id: window

    required property var owner
    required property string edge

    readonly property var ids: owner.ids(edge)
    readonly property bool shown: EdgeConfig.enabled && !EdgeApp.editing && ids.length > 0
    readonly property bool vertical: EdgeMetrics.vertical(edge)
    readonly property int thickness: EdgeMetrics.thickness(edge)

    screen: owner.screen
    flags: Qt.FramelessWindowHint | Qt.WindowDoesNotAcceptFocus
    color: "transparent"
    title: qsTr("Widgets")
    visible: false
    // Qt moves a window to the display under the middle of its geometry, so
    // a thin strip left at 0,0 went to the leftmost display. Starting it on
    // its own display keeps it there; the compositor still places it.
    x: screen ? screen.virtualX : 0
    y: screen ? screen.virtualY : 0
    width: vertical ? thickness + EdgeMetrics.bleed : (screen ? screen.width : 800)
    height: vertical ? (screen ? screen.height : 600) : thickness + EdgeMetrics.bleed

    // Shown only once the surface is set up (StackSurface needs that).
    Component.onCompleted: visible = Qt.binding(() => window.shown)

    StackSurface {
        id: surface
        window: window
        edge: window.edge === "top" ? StackSurface.Top : window.edge === "bottom" ? StackSurface.Bottom
            : window.edge === "left" ? StackSurface.Left : StackSurface.Right
        exclusiveZone: EdgeConfig.reserve ? window.thickness : 0
        // A side stack starts below a top stack and ends above a bottom one.
        // When windows stop at the widgets the strips' reserved space does
        // that already.
        marginStart: window.vertical && !EdgeConfig.reserve && window.owner.stackShown("top") ? EdgeMetrics.stripHeight : 0
        marginEnd: window.vertical && !EdgeConfig.reserve && window.owner.stackShown("bottom") ? EdgeMetrics.stripHeight : 0
        inputRect: {
            const f = stack.frame;
            const used = Math.max(1, Math.round(stack.usedLength));
            return window.vertical ? Qt.rect(f.x, 0, f.width, used) : Qt.rect(0, f.y, used, f.height);
        }
    }

    Stack {
        id: stack
        anchors.fill: parent
        visible: window.shown
        edge: window.edge
        ids: window.ids
        bare: EdgeConfig.bare
        showing: !EdgeApp.locked && !EdgeApp.gaming && surface.exposed && window.shown
        animate: showing && !UI.Style.reducedMotion
        controller: window
    }

    property string menuId: ""

    // `point` is in the stack's coordinates.
    function openMenu(host, point) {
        menuId = host ? host.widgetId : "";
        const entries = [{ text: qsTr("Edit widgets"), icon: "pencil", run: () => EdgeApp.edit() }];
        if (host) {
            entries.push({ text: qsTr("Remove"), icon: "menu-uninstall", danger: true, run: () => window.removeWidget(window.edge, window.menuId) });
        }
        menu.close();
        menu.entries = entries;
        menu.popup(stack, point.x, point.y);
    }

    function removeWidget(edge, id) {
        owner.removeWidget(edge, id);
    }

    UI.Menu {
        id: menu
        popupType: T.Popup.Window
        minimumWidth: 180
    }
}
