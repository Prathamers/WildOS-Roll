import QtQuick
import QtTest
import WildOS.Files

// A middle click opens a folder in a new tab wherever one is shown, and is
// left alone over a file, where it scrolls instead (autoscroll asks what is
// there, wildos-ui's middleclick.cpp). The sidebar's is in sidebar_test.cpp.
// See run.sh.
Item {
    id: root
    width: 900
    height: 600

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
        property string iconName: ""
        property int currentIndex: -1
        property int selectedCount: 0
        property int selectionRevision: 0
        property int sortColumn: 0
        property bool sortDescending: false
        property var columnTitles: ["Name", "Date modified", "Type", "Size"]
        property var extraColumns: []
        property var crumbs: [{ name: "One", url: "file:///one" }, { name: "Two", url: "file:///one/two" }]
        function select(index, modifiers) {
        }
        function clearSelection() {
        }

        Component.onCompleted: {
            const rows = [["Folder", true, false, "file:///folder/0"], ["File", false, false, "file:///folder/1"],
                          ["Drive", true, true, "file:///drive"], ["Not mounted", true, true, ""]];
            for (const row of rows) {
                append({
                    name: row[0], fileName: row[0], iconName: "", url: row[3], isDir: row[1], isDrive: row[2],
                    col2: "", col3: "", sizeText: "", selected: false, preview: false, modified: 0, faded: false, subtitle: "",
                    usage: -1, group: "", collapsed: false, extra: "", chip: "", removable: false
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
        property var tabs: []
        function focusContent() {
        }
        function wheelLayout(event) {
        }
        function newTab(url, activate) {
            tabs = tabs.concat([url.toString()]);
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

    Component {
        id: computerComponent
        ComputerView {
            folder: files
            view: window
        }
    }

    Component {
        id: addressComponent
        AddressBar {
            folder: files
            view: window
        }
    }

    TestCase {
        id: test
        name: "MiddleClick"
        when: windowShown

        function init() {
            window.tabs = [];
        }

        // The label showing the text, wherever it is.
        function label(item, text) {
            if (item.text === text && item.visible && item.width > 0) {
                return item;
            }
            for (const child of item.children) {
                const found = label(child, text);
                if (found) {
                    return found;
                }
            }
            return null;
        }

        function middleClick(text) {
            const target = label(root, text);
            verify(target, text);
            mouseClick(target, target.width / 2, target.height / 2, Qt.MiddleButton);
        }

        function test_items() {
            createTemporaryObject(iconsComponent, root, { width: root.width, height: root.height });
            wait(50);
            middleClick("Folder");
            compare(window.tabs, ["file:///folder/0"]);
            middleClick("File");
            middleClick("Not mounted");
            compare(window.tabs.length, 1);
            middleClick("Drive");
            compare(window.tabs, ["file:///folder/0", "file:///drive"]);
        }

        function test_computer() {
            createTemporaryObject(computerComponent, root, { width: root.width, height: root.height });
            wait(50);
            middleClick("Music");
            compare(window.tabs.length, 1);
            verify(window.tabs[0].startsWith("file:///"), window.tabs[0]);
            middleClick("Not mounted");
            compare(window.tabs.length, 1);
            middleClick("Drive");
            compare(window.tabs[1], "file:///drive");
        }

        function test_address() {
            createTemporaryObject(addressComponent, root, { width: root.width, height: 40 });
            wait(50);
            middleClick("One");
            compare(window.tabs, ["file:///one"]);
        }
    }
}
