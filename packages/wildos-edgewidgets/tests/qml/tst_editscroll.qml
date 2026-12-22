import QtQuick
import QtTest
import org.wildos.edgewidgets

// Edit mode with more widgets on an edge than it has room for: every edge
// scrolls by the wheel and a touchpad, a drag near an end scrolls on, and
// the last widget can be taken out and a new one put after it (#436).
Item {
    id: root
    width: 1280
    height: 900

    Component {
        id: ownerComponent
        ScreenWidgets {
        }
    }

    TestCase {
        id: test
        name: "EditScroll"
        when: windowShown

        property var owner: null
        property var overlay: null

        // Opens edit mode with twelve widgets on the edge.
        function open(edge) {
            const ids = [];
            for (let i = 0; i < 12; ++i) {
                ids.push("w" + i);
            }
            const layout = {};
            layout[edge] = ids;
            EdgeConfig.saved = layout;
            EdgeApp.editing = true;
            owner = createTemporaryObject(ownerComponent, root, { screen: root.Screen });
            owner.use(EdgeConfig.layout(""));
            overlay = owner.editor.object;
            verify(overlay);
            overlay.width = 1280;
            overlay.height = 900;
            verify(waitForRendering(overlay.contentItem));
        }

        function cleanup() {
            EdgeApp.editing = false;
        }

        function flick(edge) {
            for (const child of overlay.stackFor(edge).children) {
                if (child instanceof Flickable) {
                    return child;
                }
            }
            return null;
        }

        function end(edge) {
            const list = flick(edge);
            return EdgeMetrics.vertical(edge) ? list.contentHeight - list.height : list.contentWidth - list.width;
        }

        function at(edge) {
            return EdgeMetrics.vertical(edge) ? flick(edge).contentY : flick(edge).contentX;
        }

        // The widget's place in the window, and whether all of it shows.
        function rect(id) {
            return (function find(item) {
                if (item.widgetId === id && item.edge.length > 0 && item.editing) {
                    return item.mapToItem(overlay.contentItem, 0, 0, item.width, item.height);
                }
                for (const child of item.children) {
                    const found = find(child);
                    if (found) {
                        return found;
                    }
                }
                return null;
            })(overlay.contentItem);
        }

        function edges() {
            return EdgeMetrics.edges.map(edge => ({ tag: edge, edge: edge }));
        }

        // As Wayland sends them, a mouse's wheel is a touchpad's too.
        function test_devices() {
            open("right");
            let handlers = 0;
            for (const handler of flick("right").contentItem.resources.concat(Array.from(flick("right").contentItem.data))) {
                if (handler instanceof WheelHandler) {
                    ++handlers;
                    verify(handler.acceptedDevices & PointerDevice.TouchPad);
                    verify(handler.acceptedDevices & PointerDevice.Mouse);
                }
            }
            verify(handlers > 0);
        }

        function test_wheel_data() {
            return edges();
        }

        // To the end, where the last widget is taken out, and back.
        function test_wheel(data) {
            open(data.edge);
            const stack = overlay.stackFor(data.edge);
            const x = stack.width / 2, y = stack.height / 2;
            verify(end(data.edge) > 0);
            compare(at(data.edge), 0);
            for (let i = 0; i < 30; ++i) {
                mouseWheel(stack, x, y, 0, -120);
            }
            compare(at(data.edge), end(data.edge));
            const last = rect("w11");
            mouseClick(overlay.contentItem, last.x + last.width - 15, last.y + 15);
            tryVerify(() => owner.ids(data.edge).length === 11);
            compare(owner.ids(data.edge).indexOf("w11"), -1);
            // Still at the end, not sent back to the start.
            tryVerify(() => at(data.edge) === end(data.edge) && at(data.edge) > 0);
            for (let i = 0; i < 30; ++i) {
                mouseWheel(stack, x, y, 0, 120);
            }
            compare(at(data.edge), 0);
        }

        function test_drag_data() {
            return edges();
        }

        // The first widget, held at the far end until the edge has scrolled
        // all the way, goes last; held at the near end, it goes first again.
        function test_drag(data) {
            open(data.edge);
            const stack = overlay.stackFor(data.edge);
            const area = stack.mapToItem(overlay.contentItem, stack.frame.x, stack.frame.y, stack.frame.width, stack.frame.height);
            const middle = Qt.point(area.x + area.width / 2, area.y + area.height / 2);
            const far = stack.vertical ? Qt.point(middle.x, area.y + area.height - 4) : Qt.point(area.x + area.width - 4, middle.y);
            const near = stack.vertical ? Qt.point(middle.x, area.y + 4) : Qt.point(area.x + 4, middle.y);
            for (const [to, index] of [[far, 11], [near, 0]]) {
                const from = rect("w0");
                const x = from.x + from.width / 2, y = from.y + from.height / 2;
                mousePress(overlay.contentItem, x, y);
                mouseMove(overlay.contentItem, x + 6, y + 6);
                mouseMove(overlay.contentItem, middle.x, middle.y);
                // Nothing pulls in the middle.
                compare(stack.pull, 0);
                mouseMove(overlay.contentItem, to.x, to.y);
                tryVerify(() => at(data.edge) === (index > 0 ? end(data.edge) : 0), 8000);
                compare(overlay.dropIndex, index);
                mouseRelease(overlay.contentItem, to.x, to.y);
                tryVerify(() => owner.ids(data.edge).indexOf("w0") === index);
                compare(owner.ids(data.edge).length, 12);
                // And it shows where it went.
                tryVerify(() => {
                    const r = rect("w0");
                    return r && (stack.vertical ? r.y >= area.y && r.y + r.height <= area.y + area.height
                                                : r.x >= area.x && r.x + r.width <= area.x + area.width);
                });
            }
        }
    }
}
