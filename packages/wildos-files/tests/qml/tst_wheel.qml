import QtQuick
import QtTest
import WildOS.Files

// The mouse wheel over the files scrolls every layout (#431). See run.sh.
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
        property int selectedCount: 0
        property int selectionRevision: 0
        property int sortColumn: 0
        property bool sortDescending: false
        property var columnTitles: ["Name", "Date modified", "Type", "Size"]
        property var extraColumns: []

        Component.onCompleted: {
            for (let i = 0; i < 300; ++i) {
                append({
                    name: "File " + i, fileName: "File " + i, iconName: "", url: "file:///folder/" + i, isDir: false, isDrive: false,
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
        property real layoutTravel: 0
        function wheelLayout(event) {
            layoutTravel += event.angleDelta.y;
        }
    }

    Component {
        id: iconsComponent
        IconsView {
            folder: files
            view: window
        }
    }

    Component {
        id: detailsComponent
        DetailsView {
            folder: files
            view: window
        }
    }

    Component {
        id: contentComponent
        ContentView {
            folder: files
            view: window
        }
    }

    TestCase {
        name: "Wheel"
        when: windowShown

        function flickable(item) {
            for (const child of item.children) {
                if (child instanceof Flickable && child.count > 0) {
                    return child;
                }
            }
            return null;
        }

        function test_scrolls_data() {
            const rows = [];
            for (const compact of [false, true]) {
                for (const mode of ["xlarge", "large", "icons", "small", "list", "tiles", "details", "content"]) {
                    rows.push({ tag: mode + (compact ? " compact" : ""), mode: mode, compact: compact });
                }
            }
            return rows;
        }

        function test_scrolls(data) {
            Settings.compactView = data.compact;
            const component = data.mode === "details" ? detailsComponent : data.mode === "content" ? contentComponent : iconsComponent;
            const properties = { width: root.width, height: root.height };
            if (component === iconsComponent) {
                properties.mode = data.mode;
            }
            const item = createTemporaryObject(component, root, properties);
            verify(item);
            const list = flickable(item);
            verify(list);
            const axis = data.mode === "list" ? "contentX" : "contentY";
            const start = list[axis];
            // Over a file, then over the end of the view, where in some
            // layouts there is only the space behind the files.
            mouseWheel(item, 60, 60, 0, -120);
            tryVerify(() => list[axis] > start);
            tryVerify(() => !list.moving);
            const once = list[axis];
            mouseWheel(item, root.width - 20, root.height - 20, 0, -120);
            tryVerify(() => list[axis] > once);
            tryVerify(() => !list.moving);
            for (let i = 0; i < 4; ++i) {
                mouseWheel(item, 60, 60, 0, 120);
            }
            tryVerify(() => list[axis] === start);
        }

        function test_list_ends() {
            Settings.compactView = false;
            const item = createTemporaryObject(iconsComponent, root, { width: root.width, height: root.height, mode: "list" });
            const list = flickable(item);
            mouseWheel(item, 60, 60, 0, 120);
            compare(list.contentX, 0);
            mouseWheel(item, 60, 60, 0, -120);
            compare(list.contentX, list.cellWidth);
            for (let i = 0; i < 100; ++i) {
                mouseWheel(item, 60, 60, 0, -120);
            }
            compare(list.contentX, list.contentWidth - list.width);
        }

        function test_ctrl_changes_layout() {
            const item = createTemporaryObject(iconsComponent, root, { width: root.width, height: root.height, mode: "list" });
            const list = flickable(item);
            window.layoutTravel = 0;
            mouseWheel(item, 60, 60, 0, -120, Qt.NoButton, Qt.ControlModifier);
            compare(window.layoutTravel, -120);
            compare(list.contentX, 0);
        }
    }
}
