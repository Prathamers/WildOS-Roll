import QtQuick
import WildOS.UI as UI
import "../widgets/registry.js" as Registry
import org.wildos.edgewidgets

// One widget, loaded by id from the registry, with what the core draws over
// it: the remove button and the pointer handling of edit mode. `controller` is the window that owns the
// stack (StackWindow or EditOverlay); the host calls it to drag and remove.
Item {
    id: host

    required property string widgetId
    property string edge: "right"
    property string shape: "card"
    property string size: "regular"
    property bool animate: false
    property bool showing: animate
    property bool editing: false
    property bool bare: false
    property var controller: null

    readonly property Item widget: loader.status === Loader.Ready ? loader.item : null
    readonly property bool ready: widget !== null
    readonly property bool available: ready && widget.available
    readonly property string title: ready ? widget.title : ""
    readonly property string iconName: ready ? widget.iconName : ""
    readonly property bool online: ready && widget.online

    implicitWidth: shape === "strip" ? (!ready ? 0 : size === "small" ? EdgeMetrics.stripTile : widget.stripWidth)
        : size === "small" ? EdgeMetrics.half : EdgeMetrics.stackWidth - 2 * EdgeMetrics.padding
    implicitHeight: shape === "strip" ? EdgeMetrics.stripTile
        : !ready ? 0 : size === "small" ? EdgeMetrics.tile : size === "large" ? widget.largeHeight : widget.implicitHeight

    // Made with the core's properties already set, so a widget never
    // starts out believing it is a card when it is a strip; the bindings
    // below keep them current.
    Loader {
        id: loader
        anchors.fill: parent
        Component.onCompleted: {
            const file = Registry.file(host.widgetId);
            if (file.length > 0) {
                setSource(Qt.resolvedUrl("../widgets/" + file), {
                    shape: host.shape,
                    size: host.size,
                    stackWidth: EdgeMetrics.stackWidth,
                    stripHeight: EdgeMetrics.stripHeight,
                    animate: false,
                    editing: host.editing,
                    bare: host.bare
                });
            }
        }
    }

    Binding { target: host.widget; when: host.ready; property: "shape"; value: host.shape }
    Binding { target: host.widget; when: host.ready; property: "size"; value: host.size }
    Binding { target: host.widget; when: host.ready; property: "stackWidth"; value: EdgeMetrics.stackWidth }
    Binding { target: host.widget; when: host.ready; property: "stripHeight"; value: EdgeMetrics.stripHeight }
    Binding { target: host.widget; when: host.ready; property: "animate"; value: host.animate && host.visible }
    Binding { target: host.widget; when: host.ready; property: "showing"; value: host.showing && host.visible }
    Binding { target: host.widget; when: host.ready; property: "editing"; value: host.editing }
    Binding { target: host.widget; when: host.ready; property: "bare"; value: host.bare }

    // Edit mode: the whole widget is a handle to drag it by.
    MouseArea {
        id: handle
        anchors.fill: parent
        visible: host.editing
        cursorShape: dragging ? Qt.ClosedHandCursor : Qt.OpenHandCursor
        preventStealing: true

        property point pressedAt
        property bool dragging: false

        onPressed: (mouse) => {
            pressedAt = Qt.point(mouse.x, mouse.y);
            dragging = false;
        }
        onPositionChanged: (mouse) => {
            if (!dragging && Math.hypot(mouse.x - pressedAt.x, mouse.y - pressedAt.y) > 4) {
                dragging = true;
                host.controller.beginDrag(host.widgetId, host.edge, host, pressedAt);
            }
            if (dragging) {
                host.controller.moveDrag(mapToItem(null, mouse.x, mouse.y));
            }
        }
        onReleased: {
            if (dragging) {
                dragging = false;
                host.controller.endDrag();
            }
        }
        onCanceled: {
            if (dragging) {
                dragging = false;
                host.controller.cancelDrag();
            }
        }
    }

    // The model's `.x`: 18px round, 6px in from the top right corner.
    Rectangle {
        visible: host.editing
        anchors.top: parent.top
        anchors.right: parent.right
        anchors.margins: 6
        width: 18
        height: 18
        radius: 9
        color: removeArea.containsMouse ? Qt.alpha(UI.Style.ink, 0.28) : Qt.alpha(UI.Style.ink, 0.16)

        UI.Icon {
            anchors.centerIn: parent
            name: "close"
            size: 10
            strokeWidth: 2.2
            color: UI.Style.ink
        }

        MouseArea {
            id: removeArea
            anchors.fill: parent
            hoverEnabled: true
            cursorShape: Qt.PointingHandCursor
            onClicked: host.controller.removeWidget(host.edge, host.widgetId)
        }

        Accessible.role: Accessible.Button
        Accessible.name: qsTr("Remove %1").arg(host.title)
        Accessible.onPressAction: host.controller.removeWidget(host.edge, host.widgetId)
    }
}
