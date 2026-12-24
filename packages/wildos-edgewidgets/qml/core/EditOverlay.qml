import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// Edit mode on one display: one surface above windows over the space the
// taskbar leaves, drawing all four edges as drop areas and the tray of
// widgets not in use, so a drag never has to cross from one surface to
// another. The edge stacks are hidden meanwhile and come back with the new
// layout when editing ends.
Window {
    id: overlay

    required property var owner

    screen: owner.screen
    flags: Qt.FramelessWindowHint
    color: "transparent"
    title: qsTr("Edit widgets")
    visible: false
    // Qt moves a window to the display under the middle of its geometry, so
    // a thin strip left at 0,0 went to the leftmost display. Starting it on
    // its own display keeps it there; the compositor still places it.
    x: screen ? screen.virtualX : 0
    y: screen ? screen.virtualY : 0
    width: screen ? screen.width : 800
    height: screen ? screen.height : 600

    Component.onCompleted: visible = true

    StackSurface {
        window: overlay
        edge: StackSurface.Whole
        above: true
        keyboard: true
    }

    // The drag in progress: { id, from, title, offset }.
    property var drag: null
    property point dragPoint
    property string dropEdge: ""
    property int dropIndex: -1
    readonly property bool animate: !UI.Style.reducedMotion && !EdgeApp.locked && !EdgeApp.gaming

    // The four drop areas differ only in place and edge.
    component EditStack: Stack {
        ids: overlay.owner.ids(edge)
        sizeOf: id => overlay.owner.sizeOn(id, edge)
        editing: true
        bare: EdgeConfig.bare
        animate: overlay.animate
        controller: overlay
        draggedId: overlay.drag && overlay.drag.from === edge ? overlay.drag.id : ""
        dropIndex: overlay.dropEdge === edge ? overlay.dropIndex : -1
        // One from the tray arrives regular.
        dropSmall: overlay.drag !== null && overlay.drag.from.length > 0 && overlay.owner.sizeOn(overlay.drag.id, edge) === "small"
        hot: overlay.dropEdge === edge
        // The widgets move under a pointer that stays where it is.
        onScrolled: if (hot) overlay.moveDrag(overlay.dragPoint)
    }

    function stackFor(edge) {
        return edge === "top" ? topStack : edge === "bottom" ? bottomStack : edge === "left" ? leftStack : rightStack;
    }

    function beginDrag(id, from, item, pressedAt, title) {
        const origin = item.mapToItem(null, 0, 0);
        drag = {
            id: id,
            from: from,
            title: title || (item.title || ""),
            offset: Qt.point(pressedAt.x, pressedAt.y)
        };
        ghost.width = Math.min(item.width, 240);
        ghost.x = origin.x;
        ghost.y = origin.y;
    }

    function moveDrag(point) {
        if (!drag) {
            return;
        }
        dragPoint = point;
        ghost.x = point.x - Math.min(drag.offset.x, ghost.width - 12);
        ghost.y = point.y - Math.min(drag.offset.y, ghost.height - 12);
        let edge = "";
        for (const e of EdgeMetrics.edges) {
            const stack = stackFor(e);
            if (stack.frameContains(stack.mapFromItem(null, point.x, point.y))) {
                edge = e;
                break;
            }
        }
        dropEdge = edge;
        if (edge.length === 0) {
            dropIndex = -1;
            return;
        }
        const stack = stackFor(edge);
        const at = stack.mapFromItem(null, point.x, point.y);
        dropIndex = stack.indexAt(at);
        stack.pullFrom(at);
    }

    function endDrag() {
        if (drag && dropEdge.length > 0) {
            owner.place(drag.id, drag.from, dropEdge, dropIndex);
        }
        cancelDrag();
    }

    function cancelDrag() {
        drag = null;
        dropEdge = "";
        dropIndex = -1;
    }

    function openMenu(host, point) {
        const from = EdgeMetrics.edges.map(edge => stackFor(edge)).find(stack => host ? stack.edge === host.edge : false);
        if (from) {
            menu.openFor(from, host, point);
        }
    }

    WidgetMenu {
        id: menu
        owner: overlay.owner
    }

    function removeWidget(edge, id) {
        owner.removeWidget(edge, id);
    }

    Item {
        id: content
        anchors.fill: parent
        focus: true
        Keys.onEscapePressed: overlay.drag ? overlay.cancelDrag() : EdgeApp.finishEditing()

        // Windows stay where they are under the overlay; a light dim keeps
        // the edges and the tray readable over them.
        Rectangle {
            anchors.fill: parent
            color: UI.Style.scrim
            opacity: 0.6
        }

        // The model's layout() in edit mode: strips the full width along
        // the top and bottom, the sides between them.
        EditStack {
            id: topStack
            x: 0
            y: 0
            width: parent.width
            height: EdgeMetrics.stripHeight + EdgeMetrics.bleed
            edge: "top"
        }
        EditStack {
            id: bottomStack
            x: 0
            y: parent.height - height
            width: parent.width
            height: EdgeMetrics.stripHeight + EdgeMetrics.bleed
            edge: "bottom"
        }
        EditStack {
            id: leftStack
            x: 0
            y: EdgeMetrics.stripHeight
            width: EdgeMetrics.stackWidth + EdgeMetrics.bleed
            height: parent.height - 2 * EdgeMetrics.stripHeight
            edge: "left"
        }
        EditStack {
            id: rightStack
            x: parent.width - width
            y: EdgeMetrics.stripHeight
            width: EdgeMetrics.stackWidth + EdgeMetrics.bleed
            height: parent.height - 2 * EdgeMetrics.stripHeight
            edge: "right"
        }

        Tray {
            id: tray
            anchors.centerIn: parent
            width: Math.min(560, parent.width - 2 * (EdgeMetrics.stackWidth + 24))
            owner: overlay.owner
            controller: overlay
        }

        // What follows the pointer (the model's `.ghost`).
        Rectangle {
            id: ghost
            visible: overlay.drag !== null
            z: 10
            height: ghostLabel.implicitHeight + 20
            radius: 12
            color: UI.Style.glassFloat
            border.width: 1
            border.color: UI.Style.borderGlass
            opacity: 0.9
            rotation: UI.Style.reducedMotion ? 0 : -1.5
            scale: UI.Style.reducedMotion ? 1 : 1.03

            UI.Label {
                id: ghostLabel
                anchors.fill: parent
                anchors.leftMargin: 14
                anchors.rightMargin: 14
                text: overlay.drag ? overlay.drag.title : ""
                size: 14
            }
        }
    }
}
