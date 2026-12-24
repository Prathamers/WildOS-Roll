import QtQuick
import QtQuick.Templates as T
import WildOS.UI as UI
import "../widgets/registry.js" as Registry
import org.wildos.edgewidgets

// The right-click menu on an edge, on the desktop and in edit mode: the size
// of the widget under the pointer and Remove, and the way into edit mode.
UI.Menu {
    id: menu

    // The display's ScreenWidgets.
    required property var owner
    property string widgetId: ""

    popupType: T.Popup.Window
    minimumWidth: 180

    // `host` is the widget, or null between two; `point` is in the stack's
    // coordinates.
    function openFor(stack: Item, host: Item, point: point): void {
        const edge = stack.edge;
        const id = host ? host.widgetId : "";
        const rows = [];
        widgetId = id;
        if (!stack.editing) {
            rows.push({ text: qsTr("Edit widgets"), icon: "pencil", run: () => EdgeApp.edit() });
        }
        const sizes = host ? Registry.sizes(id, EdgeMetrics.vertical(edge)) : [];
        if (sizes.length > 0) {
            const names = { small: qsTr("Small"), regular: qsTr("Regular"), large: qsTr("Large") };
            const current = owner.sizeOn(id, edge);
            rows.push({
                text: qsTr("Size"),
                icon: "fullscreen",
                submenuWidth: 140,
                submenu: sizes.map(size => ({
                    text: names[size],
                    radio: true,
                    checked: size === current,
                    // Choosing the size it has keeps a large widget in a
                    // strip large for when it goes back to a side.
                    run: () => size !== current && menu.owner.setSize(id, size)
                }))
            });
        }
        if (host) {
            rows.push({ text: qsTr("Remove"), icon: "menu-uninstall", danger: true, run: () => menu.owner.removeWidget(edge, id) });
        }
        close();
        if (rows.length === 0) {
            return;
        }
        entries = rows;
        popup(stack, point.x, point.y);
    }
}
