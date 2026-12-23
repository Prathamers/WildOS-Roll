import QtQuick
import QtTest
import org.wildos.edgewidgets

// The right-click menu stays open, with Remove when it was a widget that was
// clicked (#459).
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
        name: "RightClick"
        when: windowShown

        property var strip: null
        property var menu: null

        function init() {
            EdgeConfig.saved = { top: ["w0", "w1"] };
            const owner = createTemporaryObject(ownerComponent, root, { screen: root.Screen });
            owner.use(EdgeConfig.layout(""));
            strip = owner.topStack.object;
            verify(strip);
            strip.width = 1280;
            strip.height = 200;
            verify(waitForRendering(strip.contentItem));
            menu = Array.from(strip.data).find(item => item && item.entries !== undefined);
            verify(menu);
        }

        function test_menuStays_data() {
            return [
                { tag: "on a widget", x: 60, rows: 2, id: "w0" },
                { tag: "on the next one", x: 280, rows: 2, id: "w1" },
                { tag: "past the last one", x: 900, rows: 1, id: "" }
            ];
        }

        function test_menuStays(data) {
            mouseClick(strip.contentItem, data.x, 60, Qt.RightButton);
            tryCompare(menu, "opened", true);
            wait(600);
            verify(menu.opened);
            compare(menu.entries.length, data.rows);
            compare(strip.menuId, data.id);
            menu.close();
            tryCompare(menu, "visible", false);
        }
    }
}
