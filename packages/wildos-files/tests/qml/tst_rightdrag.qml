import QtQuick
import QtTest
import WildOS.Files

// A file dragged with the right button says so where it lands, and one that
// hardly moved still gets its menu. See run.sh.
Item {
    id: root
    width: 700
    height: 400

    ListModel {
        id: files
        property string title: "Folder"
        property string kind: "folder"
        property string viewMode: ""
        property bool grouped: false
        property bool writable: true
        property bool loading: false
        property string searchText: ""
        property bool searching: false
        property bool canOpenAsAdmin: false
        property string errorText: ""
        property string errorDetail: ""
        property url url: "file:///folder"
        property int currentIndex: -1
        property int selectedCount: 1
        property int selectionRevision: 0
        property int sortColumn: 0
        property bool sortDescending: false
        property var columnTitles: ["Name", "Date modified", "Type", "Size"]
        property var extraColumns: []
        property int picked: -1
        function select(index, modifiers) {
            picked = index;
        }
        function clearSelection() {
        }
        function activate(index) {
        }
        function selectedUrls() {
            return picked < 0 ? [] : [get(picked).url];
        }

        Component.onCompleted: {
            for (let i = 0; i < 4; ++i) {
                append({
                    name: "File " + i, fileName: "File " + i, iconName: "", url: "file:///folder/" + i, isDir: i === 2, isDrive: false,
                    col2: "", col3: "", sizeText: "", selected: false, preview: false, modified: 0, faded: false, subtitle: "",
                    usage: -1, group: "", collapsed: false, extra: ""
                });
            }
        }
    }

    QtObject {
        id: window
        property var folder: files
        property bool keyboardUsed: false
        property bool contentFocused: false
        property bool pointSelecting: false
        property bool backgroundPressed: false
        property bool menuOpen: false
        property bool renamingItem: false
        readonly property string rightDragFormat: "application/x-wildos-right-drag"
        property var drops: []
        property int menus: 0
        function focusContent() {
        }
        function openItemMenu(item, x, y) {
            ++menus;
        }
        function openFolderMenu(item, x, y) {
        }
        function wheelLayout(event) {
        }
        function newTab(url, background) {
        }
        function dropUrls(drop, target) {
            drops.push({ right: drop.formats.indexOf(rightDragFormat) >= 0, urls: drop.urls.map(u => u.toString()), target: target.toString() });
            drop.accept(Qt.CopyAction);
        }
    }

    Component {
        id: iconsComponent
        IconsView {
            folder: files
            view: window
            mode: "icons"
        }
    }

    // The rest of the drag, from the event loop the drag itself runs.
    Timer {
        id: hand
        property var steps: []
        interval: 60
        repeat: true
        onTriggered: {
            const step = steps.shift();
            if (step) {
                step();
            } else {
                stop();
            }
        }
    }

    TestCase {
        id: test
        name: "RightDrag"
        when: windowShown

        function init() {
            window.drops = [];
            window.menus = 0;
            files.picked = -1;
        }

        function centre(item, index) {
            for (const child of item.children) {
                if (child instanceof Flickable && child.count > 0) {
                    const cell = child.itemAtIndex(index);
                    verify(cell);
                    return cell.mapToItem(item, cell.width / 2, 40);
                }
            }
            return null;
        }

        function drag(item, from, to, button) {
            hand.steps = [
                () => test.mouseMove(item, to.x - 2, to.y, -1, button),
                () => test.mouseMove(item, to.x, to.y, -1, button),
                () => test.mouseRelease(item, to.x, to.y, button)
            ];
            mousePress(item, from.x, from.y, button);
            hand.start();
            for (let i = 4; i <= 24; i += 4) {
                mouseMove(item, from.x + i, from.y, -1, button);
            }
            tryVerify(() => !hand.running);
            wait(50);
        }

        function test_drag_data() {
            return [
                { tag: "left", button: Qt.LeftButton, right: false },
                { tag: "right", button: Qt.RightButton, right: true }
            ];
        }

        function test_drag(data) {
            const item = createTemporaryObject(iconsComponent, root, { width: root.width, height: root.height });
            wait(50);
            const from = centre(item, 1);
            drag(item, from, centre(item, 2), data.button);
            compare(window.drops.length, 1);
            compare(window.drops[0].right, data.right);
            compare(window.drops[0].urls, ["file:///folder/1"]);
            compare(window.drops[0].target, "file:///folder/2");
            drag(item, from, Qt.point(root.width - 30, root.height - 30), data.button);
            compare(window.drops.length, 2);
            compare(window.drops[1].target, "file:///folder");
            compare(window.menus, 0);
            // And the next click is a click again.
            mouseClick(item, from.x, from.y, Qt.RightButton);
            compare(window.menus, 1);
        }

        function test_shaky_click() {
            const item = createTemporaryObject(iconsComponent, root, { width: root.width, height: root.height });
            wait(50);
            const at = centre(item, 1);
            mousePress(item, at.x, at.y, Qt.RightButton);
            mouseMove(item, at.x + 3, at.y + 2, -1, Qt.RightButton);
            mouseRelease(item, at.x + 3, at.y + 2, Qt.RightButton);
            compare(window.menus, 1);
            compare(window.drops.length, 0);
        }

        function test_middle_never_drags() {
            const item = createTemporaryObject(iconsComponent, root, { width: root.width, height: root.height });
            wait(50);
            const at = centre(item, 1);
            mousePress(item, at.x, at.y, Qt.MiddleButton);
            for (let i = 4; i <= 40; i += 4) {
                mouseMove(item, at.x + i, at.y, -1, Qt.MiddleButton);
            }
            mouseRelease(item, at.x + 40, at.y, Qt.MiddleButton);
            compare(window.drops.length, 0);
        }
    }
}
