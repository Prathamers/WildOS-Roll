import QtQuick
import QtQuick.Shapes
import WildOS.UI as UI
import org.wildos.edgewidgets

// One edge's widgets in their saved order: cards down a side, strips along
// the top or bottom. Two small cards next to each other in the order share a
// row; one without such a neighbour keeps the left half. A stack longer than
// the screen scrolls.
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
    // Whether what is dragged is small on this edge.
    property bool dropSmall: false
    // The size of a widget here: "small", "regular" or "large".
    property var sizeOf: id => "regular"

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
    // go: its index in the list without the dragged widget. Something small
    // goes to either side of each half of a row; anything else goes above or
    // below the whole row.
    function indexAt(point) {
        const at = line.mapFromItem(stack, point.x, point.y);
        let index = 0;
        for (let i = 0; i < slots.count; ++i) {
            if (ids[i] === draggedId) {
                continue;
            }
            const place = plan.places[i];
            if (place) {
                const before = !vertical ? at.x < place.x + place.width / 2
                    : dropSmall && place.small ? at.y < place.y || (at.y < place.y + place.height && at.x < place.x + place.width / 2)
                    : at.y < place.y + place.height / 2;
                if (before) {
                    return index;
                }
            }
            ++index;
        }
        return index;
    }

    // Where everything goes along the edge: a place for each widget that
    // shows, by its position in `ids`, the marker's, and the empty halves
    // beside small cards on their own.
    readonly property var plan: {
        const gap = EdgeMetrics.spacing;
        const plan = { places: [], marker: null, gaps: [], length: 0 };
        // The row waiting for a second small card.
        let open = null;
        const put = (small, width, height) => {
            if (vertical && small && open) {
                const second = { x: EdgeMetrics.half + gap, y: open.y, width: width, height: height, small: true };
                open = null;
                return second;
            }
            const start = plan.length > 0 ? plan.length + gap : 0;
            const place = { x: vertical ? 0 : start, y: vertical ? start : 0, width: width, height: height, small: small };
            plan.length = start + (vertical ? height : width);
            if (vertical && open) {
                plan.gaps.push(open);
            }
            open = vertical && small ? place : null;
            return place;
        };
        const mark = () => {
            plan.marker = put(dropSmall, marker.width, marker.height);
        };
        let index = 0;
        for (let i = 0; i < ids.length; ++i) {
            const slot = built >= 0 ? slots.itemAt(i) : null;
            if (ids[i] === draggedId) {
                continue;
            }
            if (index === dropIndex) {
                mark();
            }
            ++index;
            if (slot && slot.hostItem.available) {
                plan.places[i] = put(slot.hostItem.size === "small", slot.hostItem.width, slot.hostItem.height);
            }
        }
        if (dropIndex >= index) {
            mark();
        }
        if (open) {
            plan.gaps.push(open);
        }
        return plan;
    }
    // Counts the widgets made, for the plan to follow.
    property int built: 0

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

        Item {
            id: line
            x: stack.vertical ? stack.inner + stack.pad : stack.pad
            y: stack.vertical ? stack.pad : stack.inner + stack.pad
            width: stack.vertical ? EdgeMetrics.stackWidth - 2 * stack.pad : stack.plan.length
            height: stack.vertical ? stack.plan.length : EdgeMetrics.stripTile

            // Room for another small card, to drop one into.
            Repeater {
                model: stack.editing ? stack.plan.gaps : []

                Rectangle {
                    required property var modelData
                    x: EdgeMetrics.half + EdgeMetrics.spacing
                    y: modelData.y
                    width: EdgeMetrics.half
                    height: modelData.height
                    radius: 12
                    color: Qt.alpha(UI.Style.accent, 0.05)

                    DashedOutline {
                        anchors.fill: parent
                        radius: 12
                        strokeWidth: 1.5
                        color: Qt.alpha(UI.Style.accent, 0.45)
                    }
                }
            }

            Repeater {
                id: slots
                model: stack.ids
                onItemAdded: ++stack.built
                onItemRemoved: ++stack.built

                Item {
                    id: slot

                    required property string modelData
                    required property int index
                    readonly property Item hostItem: host
                    readonly property var place: stack.plan.places[index] || null

                    // The one being dragged shrinks to nothing rather than
                    // being hidden, which would end the drag its handle has.
                    visible: host.available
                    clip: place === null
                    x: place ? place.x : 0
                    y: place ? place.y : 0
                    width: place ? place.width : 0
                    height: place ? place.height : 0

                    WidgetHost {
                        id: host
                        width: implicitWidth
                        height: implicitHeight
                        widgetId: slot.modelData
                        edge: stack.edge
                        shape: stack.vertical ? "card" : "strip"
                        size: stack.sizeOf(slot.modelData)
                        animate: stack.animate
                        showing: stack.showing
                        editing: stack.editing
                        bare: stack.bare
                        controller: stack.controller
                    }
                }
            }

            DropMarker {
                id: marker
                visible: stack.plan.marker !== null
                vertical: stack.vertical
                small: stack.dropSmall
                x: stack.plan.marker ? stack.plan.marker.x : 0
                y: stack.plan.marker ? stack.plan.marker.y : 0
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
        enabled: stack.controller !== null
        acceptedButtons: Qt.RightButton
        onTapped: (point) => stack.controller.openMenu(stack.hostAt(point.position), point.position)
    }
}
