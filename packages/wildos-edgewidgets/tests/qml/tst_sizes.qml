import QtQuick
import QtTest
import org.wildos.edgewidgets

// Small, regular and large widgets: how small ones pair up down a side, where
// a drop puts them, and the menu that sets the size.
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
        name: "Sizes"
        when: windowShown

        property var owner: null
        property var overlay: null

        function open(layout, sizes) {
            EdgeConfig.saved = Object.assign({}, layout, { sizes: sizes });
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

        function host(id) {
            return (function find(item) {
                if (item.widgetId === id && item.edge.length > 0 && item.editing) {
                    return item;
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

        // Where a widget is in its stack, from the first one's corner.
        function rect(id) {
            const item = host(id);
            return item.parent.parent.mapFromItem(item, 0, 0, item.width, item.height);
        }

        function drag(id, to) {
            const item = host(id);
            const from = item.mapToItem(overlay.contentItem, item.width / 2, item.height / 2);
            mousePress(overlay.contentItem, from.x, from.y);
            mouseMove(overlay.contentItem, from.x + 6, from.y + 6);
            mouseMove(overlay.contentItem, to.x, to.y);
            mouseMove(overlay.contentItem, to.x + 1, to.y);
            mouseRelease(overlay.contentItem, to.x + 1, to.y);
        }

        function at(id, x, y) {
            const item = host(id);
            return item.mapToItem(overlay.contentItem, item.width * x, item.height * y);
        }

        function test_pairs() {
            open({ right: ["w0", "w1", "w2", "w3", "w4"] }, { w0: "small", w1: "small", w2: "small", w4: "large" });
            const half = EdgeMetrics.half, tile = EdgeMetrics.tile;
            compare(rect("w0"), Qt.rect(0, 0, half, tile));
            compare(rect("w1"), Qt.rect(half + 8, 0, half, tile));
            compare(rect("w2"), Qt.rect(0, tile + 8, half, tile));
            compare(rect("w3"), Qt.rect(0, 2 * (tile + 8), 216, 100));
            compare(rect("w4"), Qt.rect(0, 2 * (tile + 8) + 108, 216, 200));
            // The half beside w2 is offered as a place to drop into.
            compare(overlay.stackFor("right").plan.gaps.length, 1);
        }

        function test_dropBeside() {
            open({ right: ["w0", "w1", "w2"] }, { w0: "small", w2: "small" });
            drag("w2", at("w0", 1.6, 0.5));
            tryVerify(() => JSON.stringify(owner.ids("right")) === '["w0","w2","w1"]');
            tryVerify(() => host("w2") && rect("w2").x > 0 && rect("w2").y === 0);
        }

        function test_dropBefore() {
            open({ right: ["w0", "w1", "w2"] }, { w0: "small", w2: "small" });
            drag("w2", at("w0", 0.2, 0.5));
            tryVerify(() => JSON.stringify(owner.ids("right")) === '["w2","w0","w1"]');
        }

        function test_pullOut() {
            open({ right: ["w0", "w1", "w2"] }, { w0: "small", w1: "small" });
            drag("w0", at("w2", 0.5, 0.9));
            tryVerify(() => JSON.stringify(owner.ids("right")) === '["w1","w2","w0"]');
            tryVerify(() => host("w1") && rect("w1").x === 0);
        }

        // A regular widget never lands inside a pair.
        function test_regularOverPair() {
            open({ right: ["w0", "w1", "w2"] }, { w0: "small", w1: "small" });
            drag("w2", at("w0", 0.9, 0.2));
            tryVerify(() => JSON.stringify(owner.ids("right")) === '["w2","w0","w1"]');
        }

        function test_strip() {
            open({ top: ["w0", "w1"], left: ["w3"] }, { w0: "small", w1: "large" });
            compare(rect("w0").width, EdgeMetrics.stripTile);
            compare(rect("w0").height, EdgeMetrics.stripTile);
            // Large shows as regular in a strip, and is large again on a side.
            compare(host("w1").size, "regular");
            drag("w1", at("w3", 0.5, 0.9));
            tryVerify(() => owner.ids("left").length === 2);
            tryVerify(() => host("w1") && host("w1").size === "large");
        }

        function test_fromTray() {
            open({ right: ["w0"] }, { w0: "small" });
            owner.removeWidget("right", "w0");
            tryVerify(() => owner.ids("right").length === 0);
            owner.add("w0");
            tryVerify(() => host("w0") && host("w0").size === "regular");
        }

        function menu() {
            return Array.from(overlay.data).find(item => item && item.entries !== undefined);
        }

        function test_menu_data() {
            return [
                { tag: "side", edge: "right", id: "w0", sizes: 3 },
                { tag: "strip", edge: "top", id: "w0", sizes: 2 },
                { tag: "one size", edge: "right", id: "w17", sizes: 0 }
            ];
        }

        // In edit mode: Size, with a mark on the current one, and Remove.
        function test_menu(data) {
            const layout = {};
            layout[data.edge] = [data.id];
            open(layout, { w0: "small" });
            const point = at(data.id, 0.5, 0.5);
            mouseClick(overlay.contentItem, point.x, point.y, Qt.RightButton);
            tryCompare(menu(), "opened", true);
            const rows = menu().entries;
            compare(rows.length, data.sizes > 0 ? 2 : 1);
            if (data.sizes > 0) {
                compare(rows[0].submenu.length, data.sizes);
                compare(rows[0].submenu.filter(row => row.checked).length, 1);
                verify(rows[0].submenu[0].checked);
                rows[0].submenu[1].run();
                tryVerify(() => owner.sizeOn("w0", data.edge) === "regular");
                compare(EdgeConfig.saved.sizes.w0, undefined);
            }
            menu().close();
            tryCompare(menu(), "visible", false);
        }
    }
}
