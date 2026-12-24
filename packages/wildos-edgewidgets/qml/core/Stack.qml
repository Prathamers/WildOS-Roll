import QtQuick
import QtQuick.Shapes
import WildOS.UI as UI
import org.wildos.edgewidgets

// One edge's widgets in their saved order: cards down a side, strips along
// the top or bottom. A stack longer than the screen scrolls.
//
// The item is the stack's thickness plus the shadow bleed on its inner
// side; `frame` is the stack itself. In edit mode it draws the dashed drop
// area and, while something is dragged over it, the marker where the
// widget will land.
Item {
    id: stack

    property string edge: "right"
    property var ids: []
    property bool animate: false
    property bool showing: animate
    property bool editing: false
    property bool bare: false
    property var controller: null
    // Drag feedback, set by the edit overlay: the widget being dragged out
    // of this stack (hidden here) and where a drop would put it, counted
    // without it. -1 shows no marker.
    property string draggedId: ""
    property int dropIndex: -1
    property bool hot: false

    readonly property bool vertical: EdgeMetrics.vertical(edge)
    readonly property int thickness: EdgeMetrics.thickness(edge)
    readonly property int pad: EdgeMetrics.padding
    readonly property int inner: edge === "right" || edge === "bottom" ? EdgeMetrics.bleed : 0
    // The stack inside the item, in the item's coordinates.
    readonly property rect frame: vertical ? Qt.rect(inner, 0, thickness, height) : Qt.rect(0, inner, width, thickness)
    // How much of the frame the widgets fill, for the window's input region.
    readonly property real usedLength: Math.min(vertical ? height : width, vertical ? flick.contentHeight : flick.contentWidth)
    // Widgets in the stack, leaving out the one being dragged out of it.
    readonly property int shownCount: ids.filter(id => id !== draggedId).length

    // Where a widget dropped at `point` (in this item's coordinates) would
    // go: its index in the list without the dragged widget.
    function indexAt(point) {
        let index = 0;
        for (let i = 0; i < slots.count; ++i) {
            const slot = slots.itemAt(i);
            if (!slot || slot.collapsed) {
                continue;
            }
            if (slot.visible) {
                const r = slot.hostItem.mapToItem(stack, 0, 0, slot.hostItem.width, slot.hostItem.height);
                if (vertical ? point.y < r.y + r.height / 2 : point.x < r.x + r.width / 2) {
                    return index;
                }
            }
            ++index;
        }
        return index;
    }
    // How far the widgets can scroll, and where edit mode has them. Taking
    // a widget out or putting one in builds the others again, which sends
    // the list back to its start; it then returns to here. At the end it is
    // Infinity, so that a widget added there shows.
    readonly property real furthest: Math.max(0, vertical ? flick.contentHeight - flick.height : flick.contentWidth - flick.width)
    property real offset: 0
    onFurthestChanged: if (editing) Qt.callLater(show)

    signal scrolled()

    function show() {
        const at = Math.max(0, Math.min(furthest, offset));
        if (vertical) {
            flick.contentY = at;
        } else {
            flick.contentX = at;
        }
    }
    function scrollBy(distance) {
        const from = vertical ? flick.contentY : flick.contentX;
        offset = from + distance >= furthest ? Infinity : Math.max(0, from + distance);
        show();
    }

    // A widget held near either end of a full edge scrolls it that way,
    // faster the nearer the end.
    property real pull: 0
    function pullFrom(point) {
        const zone = 48;
        const at = vertical ? point.y - frame.y : point.x - frame.x;
        const length = vertical ? frame.height : frame.width;
        pull = at < zone ? at / zone - 1 : at > length - zone ? 1 - (length - at) / zone : 0;
    }
    FrameAnimation {
        running: stack.pull !== 0 && stack.hot
        onTriggered: stack.scrollBy(stack.pull * 700 * Math.min(frameTime, 0.05))
    }

    function frameContains(point) {
        return point.x >= frame.x && point.x <= frame.x + frame.width && point.y >= frame.y && point.y <= frame.y + frame.height;
    }

    // The dashed drop area (the model's `#st.edit .rail`).
    Rectangle {
        visible: stack.editing
        x: stack.frame.x + 4
        y: stack.frame.y + 4
        width: stack.frame.width - 8
        height: stack.frame.height - 8
        radius: 14
        color: Qt.alpha(UI.Style.accent, stack.hot ? 0.18 : 0.07)

        DashedOutline {
            anchors.fill: parent
            radius: 14
            strokeWidth: 1.5
            color: Qt.alpha(UI.Style.accent, 0.7)
        }
    }

    UI.Label {
        visible: stack.editing && stack.shownCount === 0 && stack.dropIndex < 0
        anchors.centerIn: frameArea
        rotation: stack.vertical ? 90 : 0
        text: qsTr("Drop widgets here")
        size: 12.5
        color: UI.Style.inkMuted
    }

    Item {
        id: frameArea
        x: stack.frame.x
        y: stack.frame.y
        width: stack.frame.width
        height: stack.frame.height
    }

    Flickable {
        id: flick
        anchors.fill: parent
        clip: true
        flickableDirection: stack.vertical ? Flickable.VerticalFlick : Flickable.HorizontalFlick
        boundsBehavior: Flickable.StopAtBounds
        // Dragging in edit mode moves widgets, not the stack; the wheel
        // still scrolls it.
        interactive: !stack.editing && (stack.vertical ? contentHeight > height : contentWidth > width)
        contentWidth: stack.vertical ? width : line.width + 2 * stack.pad
        contentHeight: stack.vertical ? line.height + 2 * stack.pad : height
        onContentXChanged: stack.scrolled()
        onContentYChanged: stack.scrolled()

        // On Wayland Qt calls every wheel a touchpad, a mouse's too, and a
        // handler left at its default takes only a mouse's (#436).
        //
        // In edit mode, and over a strip at any time, as a mouse has no
        // sideways wheel.
        WheelHandler {
            enabled: stack.editing || !stack.vertical
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => stack.scrollBy(-(event.pixelDelta.y || event.angleDelta.y))
        }
        // Fingers moving sideways, which the strip takes itself outside edit
        // mode.
        WheelHandler {
            enabled: stack.editing && !stack.vertical
            orientation: Qt.Horizontal
            acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
            onWheel: event => stack.scrollBy(-(event.pixelDelta.x || event.angleDelta.x))
        }

        // Each slot carries the gap before it, so the slot of a widget
        // being dragged can shrink to nothing while its handle keeps the
        // pointer (hiding it would end the drag).
        Grid {
            id: line
            x: stack.vertical ? stack.inner + stack.pad : stack.pad
            y: stack.vertical ? stack.pad : stack.inner + stack.pad
            columns: stack.vertical ? 1 : Math.max(1, slots.count + 1)

            Repeater {
                id: slots
                model: stack.ids

                Item {
                    id: slot

                    required property string modelData
                    required property int index
                    readonly property Item hostItem: host
                    readonly property bool collapsed: modelData === stack.draggedId
                    // Its index in the list without the dragged widget.
                    readonly property int shownIndex: {
                        let n = 0;
                        for (let i = 0; i < index; ++i) {
                            if (stack.ids[i] !== stack.draggedId) {
                                ++n;
                            }
                        }
                        return n;
                    }
                    readonly property bool marked: !collapsed && stack.dropIndex >= 0 && stack.dropIndex === shownIndex
                    // The gap goes only after a widget that is showing: one
                    // this PC can't offer (Graphics without a graphics
                    // card, Battery on a desktop) left a gap at the top.
                    readonly property bool afterShown: {
                        for (let i = 0; i < index; ++i) {
                            const before = slots.itemAt(i);
                            if (stack.ids[i] !== stack.draggedId && (!before || before.hostItem.available)) {
                                return true;
                            }
                        }
                        return false;
                    }
                    readonly property real lead: afterShown ? EdgeMetrics.spacing : 0
                    readonly property real markerLength: marked ? (stack.vertical ? marker.height : marker.width) + EdgeMetrics.spacing : 0
                    readonly property real length: collapsed ? 0 : lead + markerLength + (stack.vertical ? host.height : host.width)

                    visible: host.available
                    clip: collapsed
                    width: stack.vertical ? host.width : length
                    height: stack.vertical ? length : host.height

                    DropMarker {
                        id: marker
                        visible: slot.marked
                        vertical: stack.vertical
                        x: stack.vertical ? 0 : slot.lead
                        y: stack.vertical ? slot.lead : 0
                    }

                    WidgetHost {
                        id: host
                        x: stack.vertical ? 0 : slot.lead + slot.markerLength
                        y: stack.vertical ? slot.lead + slot.markerLength : 0
                        width: implicitWidth
                        height: implicitHeight
                        widgetId: slot.modelData
                        edge: stack.edge
                        shape: stack.vertical ? "card" : "strip"
                        animate: stack.animate
                        showing: stack.showing
                        editing: stack.editing
                        bare: stack.bare
                        controller: stack.controller
                    }
                }
            }

            // The marker after the last widget.
            Item {
                readonly property real lead: stack.shownCount > 0 ? EdgeMetrics.spacing : 0
                visible: stack.dropIndex >= 0 && stack.dropIndex >= stack.shownCount
                width: stack.vertical ? endMarker.width : lead + endMarker.width
                height: stack.vertical ? lead + endMarker.height : endMarker.height

                DropMarker {
                    id: endMarker
                    x: stack.vertical ? 0 : parent.lead
                    y: stack.vertical ? parent.lead : 0
                    vertical: stack.vertical
                }
            }
        }
    }

    function hostAt(point) {
        for (let i = 0; i < slots.count; ++i) {
            const slot = slots.itemAt(i);
            if (slot && slot.visible && slot.hostItem.contains(slot.hostItem.mapFromItem(stack, point))) {
                return slot.hostItem;
            }
        }
        return null;
    }

    // The right-click menu, on a widget or between two. One handler for
    // both: with another on each widget one click reached the two of them,
    // and the second closed the menu the first had just opened (#459).
    TapHandler {
        enabled: !stack.editing && stack.controller !== null
        acceptedButtons: Qt.RightButton
        onTapped: (point) => stack.controller.openMenu(stack.hostAt(point.position), point.position)
    }
}
