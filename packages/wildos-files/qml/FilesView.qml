pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import WildOS.Files
import WildOS.UI as UI

// Everything inside the Files window, laid out as Main.dc.html and
// FilesDetails.dc.html: title bar with tabs, navigation row, command bar,
// places and content, status bar. Each tab is a FolderModel.
Item {
    id: root

    property var startUrls: []
    property var startTabs: []
    // Set when another app asked Files to format a drive.
    property string formatUdi: ""
    // The window's WindowFrame, so maximising goes through it.
    property var frame: null
    property var tabs: []
    property int currentIndex: 0
    readonly property var folder: tabs.length > 0 ? tabs[Math.min(currentIndex, tabs.length - 1)] : null
    readonly property string title: folder ? folder.title : qsTr("Files")
    property bool keyboardUsed: false
    // Whether the keyboard is in the files, not the address bar or a menu.
    readonly property bool contentFocused: content.item !== null && content.item.activeFocus
    // For pointing to select (ItemBase): a name being edited, a menu open
    // or a selection box being drawn holds the selection still.
    readonly property bool renamingItem: content.item !== null && (content.item.renameRow ?? -1) >= 0
    readonly property bool menuOpen: menu.visible || shareMenu.visible
    property bool backgroundPressed: false
    // Set while pointing selects an item, so the view does not scroll to
    // it: an item half in view would scroll, put the next one under the
    // pointer and creep the list along.
    property bool pointSelecting: false
    property alias menu: menu
    // While someone is searching, the command bar offers Search options
    // and Close search, as File Explorer's does.
    property bool searchMenuShown: false
    readonly property bool searchActive: !!folder && folder.kind !== "computer" && (folder.searchText.length > 0 || nav.search.activeFocus || searchMenuShown)
    // Rewind's timeline is open: the folder as it was, read-only.
    property bool rewinding: false
    // The Rewind submenu of the open file menu, filled in again when the
    // backup drive answers.
    property int rewindMenuAt: -1
    property url rewindMenuUrl
    // New windows and tabs open on Home, as File Explorer's do.
    readonly property url home: "wildos:home"

    signal closeWindow()

    RewindFolder {
        id: timeline
        folder: root.rewinding && root.folder ? root.folder.url : ""
    }

    function startRewind(url) {
        if (url && url.toString().length > 0 && root.folder && url.toString() !== root.folder.url.toString()) {
            root.folder.openUrl(url);
        }
        rewinding = true;
        focusContent();
    }

    function stopRewind() {
        rewinding = false;
        focusContent();
    }

    function canRewind(f) {
        return f && f.kind === "folder" && Rewind.available && Rewind.covers(f.url);
    }

    // Leaving for somewhere Rewind can't show closes the timeline.
    Connections {
        target: root.folder
        function onUrlChanged() {
            if (root.rewinding && !root.canRewind(root.folder)) {
                root.rewinding = false;
            }
        }
    }
    onCurrentIndexChanged: if (rewinding && !canRewind(folder)) rewinding = false

    // A file's earlier versions, as the Rewind submenu lists them: Now
    // first, then each saved version with what can be done with it.
    function rewindEntries(url, name) {
        const versions = Rewind.versions(url);
        const sub = [{ header: qsTr("Saved versions of %1").arg(name) }];
        sub.push({ text: qsTr("Now"), icon: "clock", bold: true, run: () => {} });
        for (const v of versions) {
            const version = v;
            sub.push({
                text: version.label,
                shortcut: version.sizeText,
                submenuWidth: 220,
                submenu: [
                    { text: qsTr("Open"), icon: "open", run: () => Rewind.open(version, url) },
                    { text: qsTr("Put back as a copy"), icon: "duplicate", run: () => Rewind.putBackCopy(version, url) },
                    { text: qsTr("Put back"), icon: "restore", run: () => Rewind.putBack(version, url) }
                ]
            });
        }
        if (Rewind.fetching(url)) {
            sub.push({ text: qsTr("Looking on the backup drive…"), enabled: false });
        } else if (versions.length === 0) {
            sub.push({ text: qsTr("No earlier versions yet."), enabled: false });
            sub.push({ text: Rewind.emptyText(), enabled: false });
        }
        return sub;
    }

    Connections {
        target: Rewind
        function onVersionsChanged(url) {
            if (!menu.visible || root.rewindMenuAt < 0 || url.toString() !== root.rewindMenuUrl.toString()) {
                return;
            }
            const sub = menu.menuAt(root.rewindMenuAt);
            if (sub) {
                const row = root.folder.rowForUrl(url);
                sub.entries = root.rewindEntries(url, row >= 0 ? root.folder.nameAt(row) : url.toString().split("/").pop());
            }
        }
    }

    Component {
        id: folderComponent
        FolderModel {}
    }

    // What each tab's model is wired to in this window, so a tab moved to
    // another window can be unwired from this one.
    property var tabHooks: new Map()

    function attachTab(model) {
        const hooks = {
            rename: row => {
                if (model === root.folder && content.item) {
                    content.item.startRename(row);
                }
            },
            failed: message => root.showError(message)
        };
        model.renameRequested.connect(hooks.rename);
        model.failed.connect(hooks.failed);
        tabHooks.set(model, hooks);
    }

    function newTab(url, activate) {
        const model = folderComponent.createObject(root);
        attachTab(model);
        model.openUrl(url && url.toString().length > 0 ? url : root.home);
        const list = tabs.slice();
        const at = tabs.length === 0 ? 0 : currentIndex + 1;
        list.splice(at, 0, model);
        tabs = list;
        if (activate !== false) {
            currentIndex = at;
            focusContent();
        } else if (at <= currentIndex) {
            currentIndex = currentIndex + 1;
        }
        return model;
    }

    // The folders of the tabs closed in this window, latest last, for
    // Ctrl+Shift+T.
    property var closedTabs: []

    function reopenTab() {
        if (closedTabs.length === 0) {
            return;
        }
        const closed = closedTabs.slice();
        const url = closed.pop();
        closedTabs = closed;
        newTab(url);
    }

    function moveTab(from, to) {
        if (from === to || from < 0 || to < 0 || from >= tabs.length || to >= tabs.length) {
            return;
        }
        const current = tabs[currentIndex];
        const list = tabs.slice();
        list.splice(to, 0, list.splice(from, 1)[0]);
        tabs = list;
        currentIndex = list.indexOf(current);
    }

    // Takes a tab out without closing it, for another window to show. A
    // window left with no tabs goes away.
    function releaseTab(model) {
        const index = tabs.indexOf(model);
        if (index < 0) {
            return false;
        }
        const hooks = tabHooks.get(model);
        if (hooks) {
            model.renameRequested.disconnect(hooks.rename);
            model.failed.disconnect(hooks.failed);
            tabHooks.delete(model);
        }
        const list = tabs.slice();
        list.splice(index, 1);
        if (index < currentIndex || (index === currentIndex && currentIndex === list.length)) {
            currentIndex = Math.max(0, currentIndex - 1);
        }
        tabs = list;
        if (rewinding && !canRewind(folder)) {
            rewinding = false;
        }
        if (list.length === 0) {
            closeWindow();
        } else {
            focusContent();
        }
        return true;
    }

    // A tab from another window joins this one at `index` and is shown.
    function adoptTab(model, index) {
        TabDrag.adopt(model, root);
        attachTab(model);
        const at = index >= 0 && index <= tabs.length ? index : tabs.length;
        const list = tabs.slice();
        list.splice(at, 0, model);
        tabs = list;
        currentIndex = at;
        focusContent();
    }

    function showTab(index) {
        if (index >= 0 && index < tabs.length) {
            currentIndex = index;
            focusContent();
        }
    }

    // With "Reopen tabs next time" on, the window's tabs are kept when it
    // closes; Settings ignores this otherwise.
    function saveTabs() {
        // A window whose last tab joined another window has nothing to keep.
        if (tabs.length === 0) {
            return;
        }
        Settings.saveTabs(tabs.map(tab => tab.url), currentIndex);
    }

    function closeTab(index) {
        if (tabs.length <= 1) {
            closeWindow();
            return;
        }
        const list = tabs.slice();
        const removed = list.splice(index, 1)[0];
        const closed = closedTabs.concat([removed.url]);
        closedTabs = closed.slice(-10);
        if (index < currentIndex || (index === currentIndex && currentIndex === list.length)) {
            currentIndex = Math.max(0, currentIndex - 1);
        }
        tabs = list;
        tabHooks.delete(removed);
        removed.destroy();
        focusContent();
    }

    function closeOtherTabs(index) {
        const keep = tabs[index];
        if (!keep) {
            return;
        }
        for (let i = tabs.length - 1; i >= 0; --i) {
            if (tabs[i] !== keep) {
                closeTab(i);
            }
        }
    }

    function closeTabsToRight(index) {
        for (let i = tabs.length - 1; i > index && i > 0; --i) {
            closeTab(i);
        }
    }

    // The copy opens beside its tab and takes over, as in File Explorer.
    function duplicateTab(index) {
        if (index >= 0 && index < tabs.length) {
            currentIndex = index;
            newTab(tabs[index].url);
        }
    }

    // Takes the keyboard from whatever inside the view holds it first, so a
    // click anywhere closes an open name editor and keeps the new name, as
    // clicking away does on Windows. forceActiveFocus() alone hands focus
    // straight back to the editor: each view is a FocusScope.
    function focusContent() {
        const view = content.item;
        if (!view) {
            return;
        }
        const w = root.Window.window;
        const held = w ? w.activeFocusItem : null;
        if (held && held !== view) {
            held.focus = false;
        }
        view.forceActiveFocus();
    }

    function showError(message, detail) {
        if (detail && detail.length > 0) {
            detailDialog.text = message;
            detailDialog.detail = detail;
            detailDialog.shown = false;
            detailDialog.open();
            return;
        }
        errorDialog.text = message;
        errorDialog.open();
    }

    function showMessage(message) {
        toast.show(message);
    }

    Component.onCompleted: {
        if (startTabs && startTabs.length > 0) {
            for (const model of startTabs) {
                adoptTab(model, tabs.length);
            }
            currentIndex = 0;
            return;
        }
        let urls = startUrls && startUrls.length > 0 ? startUrls : [];
        let first = 0;
        if (urls.length === 0 && formatUdi.length === 0) {
            urls = Array.from(Settings.takeSavedTabs());
            first = Math.max(0, Math.min(urls.length - 1, Settings.savedTab()));
        }
        if (urls.length === 0) {
            urls = [home];
        }
        for (const url of urls) {
            newTab(url);
        }
        currentIndex = first;
        if (formatUdi.length > 0) {
            Qt.callLater(() => root.formatDrive(root.formatUdi, ""));
        }
    }

    function formatDrive(udi, name) {
        if (!DriveFormat.canFormat(udi)) {
            showError(qsTr("Files only formats removable drives, such as USB sticks and SD cards, and never the drive Wild OS runs from."));
            return;
        }
        // A blank drive is named for what it needs; the dialog says it.
        formatDialog.show(udi, name.replace(qsTr(" (needs formatting)"), ""));
    }

    Connections {
        target: FileOps
        function onCreated(folderUrl, urls, rename) {
            if (FileOps.activeWindow !== root.Window.window || !root.folder) {
                return;
            }
            if (root.folder.url.toString().replace(/\/$/, "") === folderUrl.toString().replace(/\/$/, "")) {
                root.folder.selectWhenListed(urls, rename);
            }
        }
        function onShowFolder(folderUrl) {
            if (FileOps.activeWindow === root.Window.window) {
                root.newTab(folderUrl, true);
            }
        }
        function onFailed(message) {
            if (FileOps.activeWindow === root.Window.window) {
                root.showError(message);
            }
        }
        function onFailedInDetail(message, detail) {
            if (FileOps.activeWindow === root.Window.window) {
                root.showError(message, detail);
            }
        }
        function onNeedsFormat(udi, name) {
            if (FileOps.activeWindow === root.Window.window) {
                needsFormatDialog.udi = udi;
                needsFormatDialog.kind = name.replace(qsTr(" (needs formatting)"), "");
                needsFormatDialog.open();
            }
        }
        function onChooseAppRequested(urls) {
            if (FileOps.activeWindow === root.Window.window) {
                root.chooseApp(urls);
            }
        }
        // Opening a mapped drive whose password is not known, or no longer
        // works: asked for as File Explorer does.
        function onNetworkDriveResult(share, state, message, folder) {
            if (state === "password" && !mapDriveDialog.visible && FileOps.activeWindow === root.Window.window) {
                mapDriveDialog.askPassword(share, message);
            }
        }
        function onNotice(message) {
            if (FileOps.activeWindow === root.Window.window) {
                root.showMessage(message);
            }
        }
    }

    // Commands shared by the command bar, the menus and the keyboard.

    function selection() {
        return folder ? folder.selectedUrls() : [];
    }

    function copy() {
        FileOps.copy(selection());
    }

    function cut() {
        FileOps.cut(selection());
    }

    function paste() {
        if (folder && folder.writable) {
            FileOps.paste(folder.url);
        }
    }

    function rename() {
        if (!folder || folder.selectedCount !== 1 || !folder.writable || folder.kind !== "folder") {
            return;
        }
        let row = folder.currentIndex;
        if (!folder.isSelected(row)) {
            row = folder.rowForUrl(selection()[0]);
        }
        if (row >= 0 && content.item) {
            content.item.startRename(row);
        }
    }

    function remove(forGood) {
        const urls = selection();
        if (urls.length === 0 || folder.kind === "computer") {
            return;
        }
        if (forGood || folder.kind === "bin") {
            FileOps.deleteForGood(urls);
        } else {
            FileOps.trash(urls);
        }
    }

    function restore() {
        if (folder.selectedCount > 0) {
            FileOps.restore(selection());
        } else {
            folder.selectAll();
            FileOps.restore(selection());
        }
    }

    function openSelection() {
        if (!folder || folder.selectedCount === 0) {
            return;
        }
        if (folder.selectedCount === 1) {
            let row = folder.currentIndex;
            if (!folder.isSelected(row)) {
                row = folder.rowForUrl(selection()[0]);
            }
            folder.activate(row);
            return;
        }
        const files = [];
        for (const url of selection()) {
            const row = folder.rowForUrl(url);
            if (folder.isDirAt(row)) {
                newTab(url, false);
            } else {
                files.push(url);
            }
        }
        FileOps.open(files);
    }

    function properties(urls) {
        const list = urls && urls.length > 0 ? urls
            : folder.selectedCount > 0 ? selection()
            : folder.kind === "computer" || folder.kind === "gallery" ? []
            : [folder.url];
        if (list.length === 0) {
            return;
        }
        // Each Properties is a window of its own, as on Windows, kept above
        // the Files window it came from. It needs an owner: with none, the
        // JavaScript garbage collector deleted it moments after it opened.
        const window = propertiesComponent.createObject(root,{ view: root, urls: list, transientParent: root.Window.window });
        window.show();
    }

    function chooseApp(urls) {
        openWithDialog.show(urls);
    }

    // A web address dragged out of a browser becomes a shortcut to the page
    // instead of a copy of it.
    function dropWeb(drop, target) {
        const data = {};
        for (const format of FileOps.webFormats()) {
            if (drop.formats.indexOf(format) >= 0) {
                data[format] = drop.getDataAsArrayBuffer(format);
            }
        }
        if (Object.keys(data).length === 0 || !FileOps.dropWeb(data, target)) {
            return false;
        }
        drop.accept(Qt.CopyAction);
        return true;
    }

    readonly property var dropWindow: root.Window.window
    onDropWindowChanged: FileOps.watchDrops(dropWindow)

    // Dragged with the right button, here or on the desktop: Windows asks
    // what to do. Where the drag ends has no other way to know, so it is
    // said along with what is dragged.
    readonly property string rightDragFormat: "application/x-wildos-right-drag"

    function askDrop(urls, target) {
        const at = root.mapFromItem(null, FileOps.dropPoint());
        const can = FileOps.dropChoices(urls, target);
        const moveHere = { text: qsTr("Move here"), icon: "cut", enabled: can.move, bold: can.preferred === "move", run: () => FileOps.drop(urls, target, Qt.MoveAction) };
        const entries = can.bin ? [moveHere] : [
            { text: qsTr("Copy here"), icon: "copy", enabled: can.copy, bold: can.preferred === "copy", run: () => FileOps.drop(urls, target, Qt.CopyAction) },
            moveHere,
            { text: qsTr("Create shortcuts here"), icon: "external", enabled: can.link, run: () => FileOps.createShortcuts(urls, target) }
        ];
        entries.push({ separator: true }, { text: qsTr("Cancel"), icon: "close", run: () => {} });
        // The menu closes when its window stops being the active one, and a
        // drag from elsewhere ends in a window that never was.
        root.Window.window.requestActivate();
        // Once the drag itself is over: it still holds the pointer here.
        Qt.callLater(() => openMenu(entries, root, false, at.x, at.y, 220));
    }

    function dropUrls(drop, target) {
        if (drop.formats.indexOf(rightDragFormat) >= 0 && drop.urls.length > 0) {
            drop.accept(Qt.CopyAction);
            askDrop(Array.from(drop.urls), target);
            return;
        }
        if (dropWeb(drop, target)) {
            return;
        }
        const urls = drop.urls;
        if (!urls || urls.length === 0) {
            return;
        }
        const action = FileOps.dropAction(urls, target, 0);
        drop.accept(action);
        FileOps.drop(urls, target, action);
    }

    // Menus

    // The layouts in the order and with the keys Windows uses.
    readonly property var layouts: [
        { mode: "xlarge", text: qsTr("Extra large icons"), icon: "view-xlarge" },
        { mode: "large", text: qsTr("Large icons"), icon: "view-large" },
        { mode: "icons", text: qsTr("Medium icons"), icon: "view-medium" },
        { mode: "small", text: qsTr("Small icons"), icon: "view-small" },
        { mode: "list", text: qsTr("List"), icon: "view-list" },
        { mode: "details", text: qsTr("Details"), icon: "list" },
        { mode: "tiles", text: qsTr("Tiles"), icon: "view-tiles" },
        { mode: "content", text: qsTr("Content"), icon: "view-content" }
    ]

    // This computer and Home each have one layout of their own.
    function fixedLayout() {
        return !folder || folder.kind === "computer" || folder.kind === "home";
    }

    // Gallery comes in the four picture sizes only, as on Windows.
    readonly property var galleryLayouts: ["xlarge", "large", "icons", "small"]

    function setLayout(index) {
        if (folder && folder.kind === "gallery" && index >= 0 && index < layouts.length && galleryLayouts.indexOf(layouts[index].mode) < 0) {
            return;
        }
        if (!fixedLayout() && index >= 0 && index < layouts.length) {
            folder.viewMode = layouts[index].mode;
        }
    }

    // Ctrl and the mouse wheel step through the layouts, larger as the
    // wheel rolls away from you, as in File Explorer. A touchpad sends many
    // small movements, so they add up to a notch first, every 40 px of
    // finger. The change waits for the wheel event to finish, because it
    // replaces the view the event came through.
    property real wheelTravel: 0

    function wheelLayout(event) {
        if (fixedLayout()) {
            return;
        }
        wheelTravel += event.pixelDelta.y * 3 || event.angleDelta.y;
        if (Math.abs(wheelTravel) < 120) {
            return;
        }
        const step = wheelTravel > 0 ? -1 : 1;
        wheelTravel = 0;
        const at = layouts.findIndex(l => l.mode === folder.viewMode);
        const last = folder.kind === "gallery" ? galleryLayouts.length - 1 : layouts.length - 1;
        const next = Math.max(0, Math.min(last, at + step));
        if (at >= 0 && next !== at) {
            Qt.callLater(() => root.setLayout(next));
        }
    }

    // This computer has one layout, its folders and drive cards, so the
    // layouts are shown but cannot be picked there.
    function viewEntries() {
        const mode = folder.viewMode;
        const fixed = fixedLayout();
        const gallery = folder.kind === "gallery";
        return layouts.map((l, i) => ({
            text: l.text,
            icon: l.icon,
            radio: true,
            enabled: !fixed && (!gallery || galleryLayouts.indexOf(l.mode) >= 0),
            checked: !fixed && mode === l.mode,
            shortcut: qsTr("Ctrl+Shift+%1").arg(i + 1),
            run: () => root.setLayout(i)
        }));
    }

    function showEntries() {
        return [
            { text: qsTr("Compact view"), icon: "view-list", checked: Settings.compactView, run: () => Settings.compactView = !Settings.compactView },
            { text: qsTr("Navigation pane"), icon: "split-right", checked: Settings.navigationPane, run: () => Settings.navigationPane = !Settings.navigationPane },
            { text: qsTr("Details pane"), icon: "pane", shortcut: "Alt+Shift+P", checked: Settings.detailsPane, run: () => Settings.detailsPane = !Settings.detailsPane },
            { text: qsTr("Preview pane"), icon: "eye", shortcut: "Alt+P", checked: Settings.previewPane, run: () => Settings.previewPane = !Settings.previewPane },
            { text: qsTr("Item check boxes"), icon: "checkmark", checked: Settings.itemCheckBoxes, run: () => Settings.itemCheckBoxes = !Settings.itemCheckBoxes },
            { text: qsTr("File name extensions"), icon: "extension", checked: Settings.showExtensions, run: () => Settings.showExtensions = !Settings.showExtensions },
            { text: qsTr("Hidden items"), icon: "hidden", shortcut: "Ctrl+H", checked: Settings.showHidden, run: () => Settings.showHidden = !Settings.showHidden },
            // In Folder Options on Windows; Files has no such dialog, so it
            // sits with the other things that can be shown.
            { text: qsTr("Status bar"), icon: "taskbar", checked: Settings.statusBar, run: () => Settings.statusBar = !Settings.statusBar },
            { separator: true },
            // Windows' navigation pane options.
            { text: qsTr("Expand to open folder"), checked: NavigationPane.expandToOpen, run: () => NavigationPane.expandToOpen = !NavigationPane.expandToOpen },
            { text: qsTr("Show all folders"), checked: NavigationPane.showAll, run: () => NavigationPane.showAll = !NavigationPane.showAll }
        ];
    }

    function sortEntries() {
        const titles = folder.columnTitles;
        const entries = [];
        for (let i = 0; i < titles.length; ++i) {
            const column = i;
            entries.push({ text: titles[i], radio: true, checked: folder.sortColumn === i, run: () => root.folder.sortColumn = column });
        }
        entries.push({ separator: true });
        entries.push({ text: qsTr("Ascending"), radio: true, checked: !folder.sortDescending, run: () => root.folder.sortDescending = false });
        entries.push({ text: qsTr("Descending"), radio: true, checked: folder.sortDescending, run: () => root.folder.sortDescending = true });
        if (folder.kind === "folder") {
            entries.push({ separator: true });
            entries.push({ text: qsTr("Group by"), icon: "group", submenu: groupEntries() });
        }
        return entries;
    }

    // Group by, as in File Explorer. Groups show in Details, so picking one
    // in another layout switches to it.
    function groupEntries() {
        const by = folder.groupBy;
        const choices = [qsTr("(None)"), qsTr("Name"), qsTr("Date modified"), qsTr("Type"), qsTr("Size")];
        const entries = choices.map((text, i) => ({ text: text, radio: true, checked: by === i, run: () => root.folder.groupBy = i }));
        // As in File Explorer, the columns added to Details can group too.
        const added = [{ id: "rating", text: qsTr("Rating"), by: 5 }, { id: "tags", text: qsTr("Tags"), by: 6 }];
        for (const a of added) {
            if (folder.extraColumns.includes(a.id) || by === a.by) {
                entries.push({ text: a.text, radio: true, checked: by === a.by, run: () => root.folder.groupBy = a.by });
            }
        }
        entries.push({ separator: true });
        entries.push({ text: qsTr("Ascending"), radio: true, enabled: by > 0, checked: by > 0 && !folder.groupDescending, run: () => root.folder.groupDescending = false });
        entries.push({ text: qsTr("Descending"), radio: true, enabled: by > 0, checked: by > 0 && folder.groupDescending, run: () => root.folder.groupDescending = true });
        return entries;
    }

    // A right click on the column titles: the columns Details can show.
    // sizing: the entries for sizing columns to fit, which go first, as in
    // File Explorer.
    function openColumnMenu(anchorItem, x, y, sizing) {
        if (!folder || folder.kind === "home") {
            return;
        }
        const entries = (sizing || []).concat(folder.columnChoices().map(c => ({
            text: c.title,
            checked: c.checked,
            enabled: !c.fixed,
            run: () => root.folder.toggleColumn(c.id)
        })));
        openMenu(entries, anchorItem, false, x, y, 220);
    }

    function newEntries() {
        const entries = [
            { text: qsTr("Folder"), icon: "new-folder", shortcut: qsTr("Ctrl+Shift+N"), run: () => FileOps.newFolder(root.folder.url) },
            { text: qsTr("Shortcut"), icon: "link", run: () => shortcutDialog.show(root.folder.url) },
            { separator: true }
        ];
        for (const type of FileOps.newFileTypes()) {
            const id = type.id;
            entries.push({ text: type.text, themeIcon: type.icon + ",text-x-generic", run: () => FileOps.newFile(root.folder.url, id) });
        }
        return entries;
    }

    // Each menu has the width File Explorer gives it, wider with larger
    // text or longer names. A menu opened from the keyboard starts on its
    // first row, as Explorer's does.
    function openMenu(entries, anchorItem, below, x, y, width, quickActions) {
        const w = Math.round((width || 248) * Math.max(1, UI.Style.textScale));
        menu.close();
        menu.minimumWidth = w;
        menu.maximumWidth = Math.max(380, w);
        // Ticks and dots get their own column only in menus that have them.
        menu.markColumn = entries.some(e => e.checked !== undefined);
        menu.quickActions = quickActions || [];
        menu.entries = entries;
        if (below) {
            menu.popup(anchorItem, 0, anchorItem.height + 4);
        } else {
            menu.popup(anchorItem, x, y);
        }
        if (keyboardUsed) {
            for (let i = 0; i < entries.length; ++i) {
                if (!entries[i].separator && entries[i].enabled !== false) {
                    menu.currentIndex = i;
                    break;
                }
            }
        }
    }

    function openNewMenu(anchorItem) {
        openMenu(newEntries(), anchorItem, true);
    }

    function openSortMenu(anchorItem) {
        openMenu(sortEntries(), anchorItem, true, 0, 0, 200);
    }

    function openViewMenu(anchorItem) {
        const entries = viewEntries();
        entries.push({ separator: true });
        entries.push({ text: qsTr("Show"), icon: "hidden", submenu: showEntries() });
        entries.push({ separator: true });
        entries.push({ text: qsTr("Apply to all folders"), icon: "check", enabled: !fixedLayout(), run: () => Settings.applyViewToAll(root.folder.url, root.folder.viewMode) });
        entries.push({ text: qsTr("Reset all folders"), icon: "undo", run: () => Settings.resetViews() });
        openMenu(entries, anchorItem, true, 0, 0, 296);
    }

    function openMoreMenu(anchorItem) {
        const entries = [
            { text: qsTr("Select all"), icon: "select-all", shortcut: "Ctrl+A", run: () => root.folder.selectAll() },
            { text: qsTr("Select none"), icon: "select-none", enabled: folder.selectedCount > 0, run: () => root.folder.clearSelection() },
            { text: qsTr("Invert selection"), icon: "invert", run: () => root.folder.invertSelection() },
            { separator: true },
            { text: qsTr("Copy as path"), icon: "link", enabled: folder.kind === "folder", run: () => FileOps.copyPaths(root.folder.selectedCount > 0 ? root.selection() : [root.folder.url]) }
        ];
        if (folder.url.toString().startsWith("file:")) {
            entries.push({ text: qsTr("Open in Terminal"), icon: "terminal", run: () => FileOps.openTerminal(root.folder.url) });
        }
        entries.push({ text: qsTr("Open new window"), icon: "new-window", shortcut: "Ctrl+N", run: () => App.openWindow([root.folder.url]) });
        if (folder.kind === "computer") {
            entries.push({ text: qsTr("Map network drive…"), icon: "server", run: () => mapDriveDialog.show() });
            entries.push({ text: qsTr("Add a cloud drive…"), icon: "cloud", run: () => cloudDriveDialog.show() });
        }
        entries.push({ separator: true });
        entries.push({ text: qsTr("Properties"), icon: "info", shortcut: qsTr("Alt+Enter"), enabled: folder.kind !== "computer" || folder.selectedCount > 0, run: () => root.properties() });
        entries.push({ separator: true });
        entries.push({ text: qsTr("Reopen closed tab"), icon: "restore", shortcut: "Ctrl+Shift+T", enabled: closedTabs.length > 0, run: () => root.reopenTab() });
        entries.push({ text: qsTr("Reopen tabs next time"), icon: "new-tab", checked: Settings.restoreTabs, run: () => Settings.restoreTabs = !Settings.restoreTabs });
        // Folder Options' Click items as follows and Privacy on Windows.
        entries.push({ text: qsTr("Click items as follows"), icon: "pointer", submenu: clickEntries(), submenuWidth: Math.round(440 * Math.max(1, UI.Style.textScale)) });
        entries.push({ text: qsTr("Privacy"), icon: "shield", submenu: privacyEntries() });
        entries.push({ separator: true });
        entries.push({ text: qsTr("Report a problem"), icon: "warning", run: () => Qt.openUrlExternally("wildos-report:files") });
        openMenu(entries, anchorItem, true, 0, 0, 252);
    }

    // Search options, as File Explorer has them while searching. Each
    // choice writes its filter into the search box, replacing one already
    // there for the same property.
    function addSearchFilter(field, value) {
        nav.search.text = Search.withFilter(nav.search.text, field, value);
        // After the menu has handed focus back.
        if (value.length === 0) {
            Qt.callLater(() => {
                nav.search.forceActiveFocus();
                nav.search.cursorPosition = nav.search.text.length;
            });
        }
    }

    function searchEntries() {
        const kinds = [
            [qsTr("Calendar"), "calendar"], [qsTr("Contact"), "contact"], [qsTr("Document"), "document"], [qsTr("Email"), "email"],
            [qsTr("Folder"), "folder"], [qsTr("Link"), "link"], [qsTr("Music"), "music"], [qsTr("Picture"), "picture"],
            [qsTr("Playlist"), "playlist"], [qsTr("Program"), "program"], [qsTr("Video"), "video"]
        ];
        const dates = [
            [qsTr("Today"), "today"], [qsTr("Yesterday"), "yesterday"], [qsTr("This week"), "this week"], [qsTr("Last week"), "last week"],
            [qsTr("This month"), "this month"], [qsTr("Last month"), "last month"], [qsTr("This year"), "this year"], [qsTr("Last year"), "last year"]
        ];
        const sizes = [
            [qsTr("Empty (0 KB)"), "empty"], [qsTr("Tiny (0 to 16 KB)"), "tiny"], [qsTr("Small (16 KB to 1 MB)"), "small"],
            [qsTr("Medium (1 to 128 MB)"), "medium"], [qsTr("Large (128 MB to 1 GB)"), "large"], [qsTr("Huge (1 to 4 GB)"), "huge"],
            [qsTr("Gigantic (over 4 GB)"), "gigantic"]
        ];
        const others = [[qsTr("Type"), "type"], [qsTr("Name"), "name"], [qsTr("Folder path"), "folderpath"], [qsTr("Tags"), "tags"]];
        const recent = Home.showRecent ? Search.history.slice(0, 10) : [];
        const recentEntries = recent.map(text => ({ text: text, run: () => { nav.search.text = text; Search.remember(text); } }));
        if (recentEntries.length > 0) {
            recentEntries.push({ separator: true });
        }
        recentEntries.push({ text: qsTr("Clear search history"), icon: "delete", enabled: recent.length > 0, run: () => Search.clearHistory() });
        return [
            { text: qsTr("Date modified"), icon: "calendar", submenu: dates.map(d => ({ text: d[0], run: () => root.addSearchFilter("datemodified", d[1]) })) },
            { text: qsTr("Kind"), icon: "document", submenu: kinds.map(k => ({ text: k[0], run: () => root.addSearchFilter("kind", "=" + k[1]) })) },
            { text: qsTr("Size"), icon: "storage", submenu: sizes.map(z => ({ text: z[0], run: () => root.addSearchFilter("size", z[1]) })), submenuWidth: 240 },
            { text: qsTr("Other properties"), icon: "properties", submenu: others.map(o => ({ text: o[0], run: () => root.addSearchFilter(o[1], "") })) },
            { separator: true },
            { text: qsTr("Recent searches"), icon: "clock", enabled: Home.showRecent, submenu: recentEntries, submenuWidth: 260 },
            { separator: true },
            { text: qsTr("Advanced options"), icon: "options", submenu: [
                { text: qsTr("File contents"), checked: Search.fileContents, run: () => Search.fileContents = !Search.fileContents },
                { separator: true },
                { text: qsTr("Change indexed locations"), icon: "cog", run: () => Search.openIndexSettings() }
            ], submenuWidth: 260 }
        ];
    }

    function openSearchMenu(anchorItem) {
        root.searchMenuShown = true;
        openMenu(searchEntries(), anchorItem, true, 0, 0, 220);
    }

    function closeSearch() {
        nav.search.text = "";
        root.focusContent();
    }

    // A cloud drive's own commands: Disconnect stops it and keeps the
    // account, so opening it connects it again; Remove forgets the account.
    function cloudDriveEntries(entries, udi) {
        if (CloudDrives.isConnected(udi)) {
            entries.push({ text: qsTr("Disconnect"), icon: "eject", run: () => CloudDrives.disconnectDrive(udi) });
        } else {
            entries.push({ text: qsTr("Connect"), icon: "cloud", run: () => PlacesModel.mount(udi) });
        }
        entries.push({ text: qsTr("Remove"), icon: "delete", run: () => { removeCloudDialog.udi = udi; removeCloudDialog.open(); } });
    }

    // The same choice as Settings > Mouse; the desktop and KDE apps follow
    // it too. The underline choices only count with one click to open, as
    // in Folder Options.
    function clickEntries() {
        const single = Settings.singleClick;
        return [
            { text: qsTr("Single-click to open an item (point to select)"), radio: true, checked: single, run: () => Settings.singleClick = true },
            { text: qsTr("Underline icon titles only when I point at them"), radio: true, enabled: single, checked: single && Settings.underlineTitles === "hover", run: () => Settings.underlineTitles = "hover" },
            { text: qsTr("Always underline icon titles"), radio: true, enabled: single, checked: single && Settings.underlineTitles === "always", run: () => Settings.underlineTitles = "always" },
            { separator: true },
            { text: qsTr("Double-click to open an item (single-click to select)"), radio: true, checked: !single, run: () => Settings.singleClick = false }
        ];
    }

    function privacyEntries() {
        return [
            { text: qsTr("Show recently used files"), checked: Home.showRecent, run: () => Home.showRecent = !Home.showRecent },
            { text: qsTr("Show frequently used folders"), checked: Home.showFrequent, run: () => Home.showFrequent = !Home.showFrequent },
            { separator: true },
            { text: qsTr("Clear Files history"), icon: "delete", run: () => clearHistoryDialog.open() }
        ];
    }

    function openTabMenu(index, anchorItem, x, y) {
        if (index < 0 || index >= tabs.length) {
            return;
        }
        openMenu([
            { text: qsTr("Close tab"), icon: "close", shortcut: "Ctrl+W", run: () => root.closeTab(index) },
            { text: qsTr("Close other tabs"), enabled: tabs.length > 1, run: () => root.closeOtherTabs(index) },
            { text: qsTr("Close tabs to the right"), enabled: index < tabs.length - 1, run: () => root.closeTabsToRight(index) },
            { separator: true },
            { text: qsTr("Duplicate tab"), icon: "duplicate", run: () => root.duplicateTab(index) },
            { text: qsTr("Move tab to new window"), icon: "new-window", enabled: tabs.length > 1, run: () => TabDrag.moveToNewWindow(root, root.tabs[index]) },
            { text: qsTr("Reopen closed tab"), icon: "restore", shortcut: "Ctrl+Shift+T", enabled: closedTabs.length > 0, run: () => root.reopenTab() }
        ], anchorItem, false, x, y, 260);
    }

    function openShareMenu(anchorItem) {
        const targets = FileOps.shareTargets(selection());
        const entries = targets.map(t => ({ text: t.name, themeIcon: t.icon + ",document-share", run: () => FileOps.share(t.row) }));
        if (entries.length > 0) {
            entries.push({ separator: true });
        }
        entries.push({ text: qsTr("Copy as path"), icon: "link", run: () => FileOps.copyPaths(root.selection()) });
        openMenu(entries, anchorItem, true, 0, 0, 240);
    }

    function openItemMenu(item, x, y) {
        const f = folder;
        const urls = selection();
        const one = f.selectedCount === 1;
        const row = one && urls.length > 0 ? f.rowForUrl(urls[0]) : -1;
        const isDir = one && f.isDirAt(row);
        const entries = [];

        if (f.kind === "bin") {
            entries.push({ text: qsTr("Restore"), icon: "restore", run: () => FileOps.restore(urls) });
            entries.push({ text: qsTr("Delete for good"), icon: "delete", danger: true, shortcut: qsTr("Delete"), run: () => FileOps.deleteForGood(urls) });
            entries.push({ separator: true });
            entries.push({ text: qsTr("Properties"), icon: "info", shortcut: qsTr("Alt+Enter"), run: () => root.properties(urls) });
            openMenu(entries, item, false, x, y, 236);
            return;
        }

        if (f.kind === "home") {
            openHomeItemMenu(item, x, y, urls);
            return;
        }

        if (f.kind === "computer") {
            // Drives are not in the selection's URLs; the current card is.
            const at = f.currentIndex;
            const udi = f.udiAt(at);
            const driveUrl = f.urlAt(at);
            const opened = driveUrl.toString().length > 0;
            entries.push({ text: qsTr("Open"), icon: "open", run: () => f.activate(at) });
            entries.push({ text: qsTr("Open in new tab"), icon: "new-tab", enabled: opened, run: () => root.newTab(driveUrl, false) });
            if (FileOps.isNetworkDrive(udi)) {
                entries.push({ text: qsTr("Disconnect"), icon: "eject", run: () => FileOps.disconnectNetworkDrive(udi) });
            }
            if (CloudDrives.isCloudDrive(udi)) {
                root.cloudDriveEntries(entries, udi);
            }
            if (udi.length > 0 && f.isRemovableAt(at)) {
                entries.push({ text: qsTr("Eject"), icon: "eject", enabled: opened, run: () => FileOps.ejectDrive(udi) });
                if (DriveFormat.canFormat(udi)) {
                    const name = f.nameAt(at);
                    entries.push({ text: qsTr("Format…"), icon: "drive", run: () => root.formatDrive(udi, name) });
                }
            }
            entries.push({ separator: true });
            entries.push({ text: qsTr("Properties"), icon: "info", enabled: opened, run: () => root.properties([driveUrl]) });
            openMenu(entries, item, false, x, y, 236);
            return;
        }

        // DialogFileMenu.dc.html: the everyday actions as icons along the
        // top, as in Windows 11, then Open, Open with, Extract here (for
        // archives), Compress to, Send to, Copy as path, Pin to Start and
        // Properties.
        const local = urls.length > 0 && urls.every(u => u.toString().startsWith("file:"));
        const quick = [
            { icon: "cut", tip: qsTr("Cut (Ctrl+X)"), enabled: f.writable || f.kind === "gallery", run: () => root.cut() },
            { icon: "copy", tip: qsTr("Copy (Ctrl+C)"), run: () => root.copy() },
            { icon: "rename", tip: qsTr("Rename (F2)"), enabled: one && f.writable, run: () => root.rename() },
            { icon: "share", tip: qsTr("Share"), enabled: !f.selectionHasFolders(), run: () => root.openShareMenuAt(item, x, y) },
            { icon: "delete", tip: qsTr("Delete (Delete)"), enabled: f.writable || f.kind === "gallery", run: () => root.remove(false) }
        ];
        // A disc image's first item is Mount, as in File Explorer.
        const image = one && !isDir && f.isDiscImageAt(row);
        entries.push({ text: image ? qsTr("Mount") : qsTr("Open"), icon: one && !isDir ? "" : "open", themeIcon: one && !isDir ? f.iconAt(row) : undefined, shortcut: qsTr("Enter"), run: () => root.openSelection() });
        if (isDir) {
            entries.push({ text: qsTr("Open in new tab"), icon: "new-tab", run: () => root.newTab(urls[0], false) });
            entries.push({ text: qsTr("Open in new window"), icon: "new-window", run: () => App.openWindow(urls) });
        } else if (one) {
            // The default app first, Windows apps from App Bridge labelled as
            // such, as the board shows.
            const apps = FileOps.appsFor(urls[0]).map(a => ({
                text: a.name,
                themeIcon: a.icon + ",application-x-executable",
                shortcut: a.isDefault ? qsTr("Default") : a.windows ? qsTr("Windows app") : "",
                run: () => FileOps.openWith(urls, a.id, false)
            }));
            if (apps.length > 0) {
                apps.push({ separator: true });
            }
            apps.push({ text: qsTr("Choose another app…"), run: () => root.chooseApp(urls) });
            entries.push({ text: qsTr("Open with"), icon: "open-with", submenu: apps });
            // An app shortcut or a program such as an AppImage, on a PC with
            // two graphics cards.
            const target = urls[0].toString();
            if (local && UI.System.twoGraphicsCards() && UI.System.canChooseGraphics(target)) {
                const dedicated = UI.System.dedicatedGraphics(target);
                entries.push({ text: qsTr("Dedicated graphics card"), checked: dedicated,
                    run: () => UI.System.setDedicatedGraphics(target, !dedicated) });
            }
            // Advanced protection's Safe box, while it is switched on.
            if (local && FileOps.safeBoxPlan(urls[0]).ok) {
                entries.push({ text: qsTr("Open in safe box"), icon: "sandbox", run: () => FileOps.openInSafeBox(urls[0]) });
            }
        }
        // Files On-Demand, as File Explorer offers it in OneDrive.
        if (local && CloudDrives.inCloud(urls)) {
            const pinned = CloudDrives.allPinned(urls);
            entries.push({ text: qsTr("Always keep on this device"), icon: "cloud", checked: pinned, run: () => CloudDrives.keepOnDevice(urls, !pinned) });
            entries.push({ text: qsTr("Free up space"), icon: "cloud", run: () => CloudDrives.freeUpSpace(urls) });
        }
        // Extracting is built in, so a ZIP opens without the Archive app
        // too. Extract to asks for the folder, as Windows' Extract all
        // does; Extract here puts it beside the archive without asking.
        if (local && FileOps.areArchives(urls)) {
            if (one) {
                entries.push({ text: qsTr("Extract to…"), icon: "zip", run: () => extractDialog.show(urls[0]) });
            }
            entries.push({ text: qsTr("Extract here"), icon: "zip", enabled: FileOps.canWriteIn(f.url), run: () => FileOps.extractHere(urls) });
        }
        if (local) {
            // Compress to, as Windows 11 has it since 24H2. Additional
            // options is Archive's New archive, for passwords, other formats
            // and split archives.
            const writable = FileOps.canWriteIn(f.url);
            const formats = [
                { text: qsTr("ZIP File"), enabled: writable, run: () => FileOps.compressAs(urls, "zip") },
                { text: qsTr("7z File"), enabled: writable, run: () => FileOps.compressAs(urls, "7z") },
                { text: qsTr("TAR File"), enabled: writable, run: () => FileOps.compressAs(urls, "tar") }
            ];
            if (FileOps.canUseArchive()) {
                formats.push({ separator: true });
                formats.push({ text: qsTr("Additional options"), run: () => FileOps.compressWith(urls) });
            }
            entries.push({ text: qsTr("Compress to"), icon: "zip", submenu: formats });
            // Advanced protection's Remove personal details, while it is
            // switched on, for the kinds of file it can clean.
            if (FileOps.canRemoveDetails(urls)) {
                entries.push({ text: qsTr("Remove personal details"), icon: "eye-off", run: () => FileOps.removeDetails(urls) });
            }
            const targets = FileOps.sendTargets(urls).map(t => ({
                text: t.text,
                icon: t.icon ?? "",
                themeIcon: t.themeIcon,
                enabled: t.enabled ?? true,
                run: () => t.kind === "nearby" ? nearbyDialog.show(urls) : FileOps.sendTo(urls, t.kind, t.target ?? "")
            }));
            if (targets.length > 0) {
                entries.push({ text: qsTr("Send to"), icon: "send", submenu: targets });
            }
        }
        if (f.kind === "gallery") {
            entries.push({ text: qsTr("Open file location"), icon: "open-folder", enabled: one, run: () => root.folder.openUrl(urls[0]) });
        }
        entries.push({ text: qsTr("Copy as path"), icon: "link", shortcut: qsTr("Ctrl+Shift+C"), run: () => FileOps.copyPaths(urls) });
        // Beside the original, with no questions, as on Windows.
        if (f.kind === "folder") {
            entries.push({ text: qsTr("Create shortcut"), icon: "external", enabled: f.writable, run: () => FileOps.createShortcuts(urls) });
        }
        if (local && FileOps.canPinToStart()) {
            entries.push({ text: qsTr("Pin to Start"), icon: "pin", run: () => FileOps.pinToStart(urls) });
        }
        // Network folders (a NAS share) pin too; canPin says which.
        if (isDir) {
            if (PlacesModel.isPinned(urls[0])) {
                entries.push({ text: qsTr("Unpin from sidebar"), icon: "unpin", run: () => PlacesModel.unpin(urls[0]) });
            } else if (PlacesModel.canPin(urls[0])) {
                entries.push({ text: qsTr("Pin to sidebar"), icon: "pin", run: () => PlacesModel.pin(urls[0]) });
            }
        }
        if (Home.canFavourite(urls)) {
            if (urls.every(u => Home.isFavourite(u))) {
                entries.push({ text: qsTr("Remove from Favourites"), icon: "star", run: () => Home.removeFavourites(urls) });
            } else {
                entries.push({ text: qsTr("Add to Favourites"), icon: "star", run: () => Home.addFavourites(urls) });
            }
        }
        if (isDir && local) {
            entries.push({ text: qsTr("Open in Terminal"), icon: "terminal", run: () => FileOps.openTerminal(urls[0]) });
        }
        root.rewindMenuAt = -1;
        if (one && local && Rewind.available && Rewind.covers(urls[0])) {
            const target = urls[0];
            if (isDir) {
                entries.push({ text: qsTr("Rewind"), icon: "restore", run: () => root.startRewind(target) });
            } else {
                Rewind.fetch(target);
                root.rewindMenuAt = entries.length;
                root.rewindMenuUrl = target;
                entries.push({ text: qsTr("Rewind"), icon: "restore", submenuWidth: 300, submenu: rewindEntries(target, f.nameAt(row)) });
            }
        }
        entries.push({ separator: true });
        entries.push({ text: qsTr("Properties"), icon: "properties", shortcut: qsTr("Alt+Enter"), run: () => root.properties(urls) });
        addAppEntries(entries, urls);
        openMenu(entries, item, false, x, y, 270, quick);
    }

    // What other apps add to the menu (Open with Code, Install for a font,
    // Set as Wallpaper), below Files' own entries as Windows 11 lists them.
    function addAppEntries(entries, urls) {
        const extra = appEntries(AppActions.entriesFor(urls));
        if (extra.length > 0) {
            entries.push({ separator: true });
            for (const entry of extra) {
                entries.push(entry);
            }
        }
    }

    function appEntries(list) {
        return list.map(e => {
            if (e.separator) {
                return { separator: true };
            }
            if (e.submenu) {
                return { text: e.text, themeIcon: e.themeIcon, enabled: e.enabled, submenu: appEntries(e.submenu) };
            }
            const action = e.action;
            return { text: e.text, themeIcon: e.themeIcon, enabled: e.enabled, checked: e.checked, run: () => AppActions.trigger(action) };
        });
    }

    // A file on Home: open it, go to where it is, star it, or take it off
    // the list, as on File Explorer's Home.
    function openHomeItemMenu(item, x, y, urls) {
        const f = folder;
        if (urls.length === 0) {
            return;
        }
        const one = urls.length === 1;
        const row = f.rowForUrl(urls[0]);
        const starred = urls.filter(u => Home.isFavourite(u));
        const recent = urls.filter(u => !Home.isFavourite(u));
        const entries = [];
        entries.push({ text: qsTr("Open"), themeIcon: one ? f.iconAt(row) : undefined, icon: one ? "" : "open", shortcut: qsTr("Enter"), run: () => root.openSelection() });
        if (one) {
            const apps = FileOps.appsFor(urls[0]).map(a => ({
                text: a.name,
                themeIcon: a.icon + ",application-x-executable",
                shortcut: a.isDefault ? qsTr("Default") : a.windows ? qsTr("Windows app") : "",
                run: () => FileOps.openWith(urls, a.id, false)
            }));
            if (apps.length > 0) {
                apps.push({ separator: true });
            }
            apps.push({ text: qsTr("Choose another app…"), run: () => root.chooseApp(urls) });
            entries.push({ text: qsTr("Open with"), icon: "open-with", submenu: apps });
        }
        entries.push({ text: qsTr("Open file location"), icon: "open-folder", enabled: one, run: () => root.folder.openUrl(urls[0]) });
        entries.push({ separator: true });
        if (recent.length > 0 && Home.canFavourite(recent)) {
            entries.push({ text: qsTr("Add to Favourites"), icon: "star", run: () => Home.addFavourites(recent) });
        }
        if (starred.length > 0) {
            entries.push({ text: qsTr("Remove from Favourites"), icon: "star", run: () => Home.removeFavourites(starred) });
        }
        if (recent.length > 0) {
            entries.push({ text: qsTr("Remove from list"), icon: "close", run: () => Home.forget(recent) });
        }
        entries.push({ text: qsTr("Copy as path"), icon: "link", shortcut: qsTr("Ctrl+Shift+C"), run: () => FileOps.copyPaths(urls) });
        entries.push({ separator: true });
        entries.push({ text: qsTr("Properties"), icon: "properties", shortcut: qsTr("Alt+Enter"), run: () => root.properties(urls) });
        const quick = [
            { icon: "copy", tip: qsTr("Copy (Ctrl+C)"), run: () => root.copy() },
            { icon: "share", tip: qsTr("Share"), run: () => root.openShareMenuAt(item, x, y) },
            { icon: "delete", tip: qsTr("Delete (Delete)"), run: () => root.remove(false) }
        ];
        openMenu(entries, item, false, x, y, 270, quick);
    }

    // A folder in Quick access. Pinned folders unpin, Desktop and the
    // other standard ones too, as on Windows; the ones there only because
    // they are opened often can be pinned or taken off.
    function openQuickAccessMenu(item, x, y, tile) {
        const url = tile.url;
        const entries = [
            { text: qsTr("Open"), icon: "open", bold: true, run: () => root.folder.openUrl(url) },
            { text: qsTr("Open in new tab"), icon: "new-tab", run: () => root.newTab(url, false) },
            { text: qsTr("Open in new window"), icon: "new-window", run: () => App.openWindow([url]) },
            { separator: true }
        ];
        if (tile.userPinned) {
            entries.push({ text: qsTr("Unpin from Quick access"), icon: "unpin", run: () => PlacesModel.unpin(url) });
        } else if (!tile.pinned) {
            if (PlacesModel.canPin(url)) {
                entries.push({ text: qsTr("Pin to Quick access"), icon: "pin", run: () => PlacesModel.pin(url) });
            }
            entries.push({ text: qsTr("Remove from Quick access"), icon: "close", run: () => Home.forgetFolder(url) });
        }
        if (url.toString().startsWith("file:")) {
            entries.push({ text: qsTr("Open in Terminal"), icon: "terminal", run: () => FileOps.openTerminal(url) });
        }
        entries.push({ text: qsTr("Copy as path"), icon: "link", run: () => FileOps.copyPaths([url]) });
        entries.push({ separator: true });
        entries.push({ text: qsTr("Properties"), icon: "properties", run: () => root.properties([url]) });
        openMenu(entries, item, false, x, y, 260);
    }

    // A folder in the address bar, or the bar itself for the folder open.
    function openAddressMenu(item, x, y, url) {
        // Home, This PC and the like are pages, not places with a path.
        if (url.toString().startsWith("wildos:")) {
            return;
        }
        openMenu([
            { text: qsTr("Copy as path"), icon: "link", run: () => FileOps.copyPaths([url]) },
            { separator: true },
            { text: qsTr("Open in new tab"), icon: "new-tab", run: () => root.newTab(url, false) },
            { text: qsTr("Open in new window"), icon: "new-window", run: () => App.openWindow([url]) }
        ], item, false, x, y, 260);
    }

    // Share from the row of icons at the top of the file menu. It has a
    // menu of its own, so it opens at once while the file menu fades out,
    // and only once the click on the icon is over: the file menu reopened
    // as the share list vanished when its fade ended (#241).
    function openShareMenuAt(item, x, y) {
        const urls = selection();
        Qt.callLater(() => {
            const targets = FileOps.shareTargets(urls);
            const entries = targets.map(t => ({ text: t.name, themeIcon: t.icon + ",document-share", run: () => FileOps.share(t.row) }));
            if (entries.length > 0) {
                entries.push({ separator: true });
            }
            entries.push({ text: qsTr("Copy as path"), icon: "link", run: () => FileOps.copyPaths(urls) });
            const w = Math.round(240 * Math.max(1, UI.Style.textScale));
            shareMenu.minimumWidth = w;
            shareMenu.maximumWidth = Math.max(380, w);
            shareMenu.entries = entries;
            shareMenu.popup(item, x, y);
        });
    }

    // MenusApps.dc "Files, empty space in a folder": new items and Paste
    // first, then View and Sort by, then Terminal and Properties. New holds
    // the file types and Shortcut, as New folder has a row of its own.
    function openFolderMenu(item, x, y) {
        const f = folder;
        if (f.kind === "folder") {
            const types = FileOps.newFileTypes().map(type => {
                const id = type.id;
                return { text: type.text, themeIcon: type.icon + ",text-x-generic", run: () => FileOps.newFile(root.folder.url, id) };
            });
            if (types.length > 0) {
                types.push({ separator: true });
            }
            types.push({ text: qsTr("Shortcut"), icon: "link", run: () => shortcutDialog.show(root.folder.url) });
            const local = f.url.toString().startsWith("file:");
            const rows = [
                { text: qsTr("New folder"), icon: "new-folder", shortcut: qsTr("Ctrl+Shift+N"), enabled: f.writable, run: () => FileOps.newFolder(root.folder.url) },
                { text: qsTr("New"), icon: "plus", enabled: f.writable, submenu: types, submenuWidth: 168 },
                { text: qsTr("Create shortcut"), icon: "external", enabled: f.writable, run: () => shortcutDialog.show(root.folder.url) },
                { text: qsTr("Paste"), icon: "menu-paste", shortcut: "Ctrl+V", enabled: FileOps.canPaste && f.writable, run: () => root.paste() },
                { text: FileOps.undoText, icon: "undo", shortcut: "Ctrl+Z", enabled: FileOps.canUndo, run: () => FileOps.undo() }
            ];
            // Redo shows only once something has been undone, as on Windows.
            if (FileOps.canRedo) {
                rows.push({ text: FileOps.redoText, shortcut: "Ctrl+Y", run: () => FileOps.redo() });
            }
            rows.push(
                { separator: true },
                { text: qsTr("View"), icon: "desktop-view", submenu: viewEntries() },
                { text: qsTr("Sort by"), icon: "menu-sort", submenu: sortEntries() },
                { text: qsTr("Group by"), icon: "group", submenu: groupEntries() },
                { separator: true }
            );
            if (local) {
                rows.push({ text: qsTr("Open in Terminal"), icon: "terminal", run: () => FileOps.openTerminal(root.folder.url) });
            }
            rows.push({ text: qsTr("Copy as path"), icon: "link", run: () => FileOps.copyPaths([root.folder.url]) });
            if (PlacesModel.isPinned(f.url)) {
                rows.push({ text: qsTr("Unpin from sidebar"), icon: "unpin", run: () => PlacesModel.unpin(root.folder.url) });
            } else if (PlacesModel.canPin(f.url)) {
                rows.push({ text: qsTr("Pin to sidebar"), icon: "pin", run: () => PlacesModel.pin(root.folder.url) });
            }
            rows.push({ text: qsTr("Properties"), icon: "properties", shortcut: qsTr("Alt+Enter"), run: () => root.properties([root.folder.url]) });
            if (local) {
                addAppEntries(rows, [root.folder.url]);
            }
            openMenu(rows, item, false, x, y, 236);
            return;
        }
        const entries = [
            { text: qsTr("View"), icon: "view", enabled: !fixedLayout(), submenu: viewEntries() },
            { text: qsTr("Sort by"), icon: "sort", enabled: !fixedLayout() && f.kind !== "gallery", submenu: sortEntries() },
            { text: qsTr("Refresh"), icon: "refresh", shortcut: "F5", run: () => root.folder.refresh() },
            { separator: true }
        ];
        if (f.kind === "computer") {
            entries.push({ text: qsTr("Map network drive…"), icon: "server", run: () => mapDriveDialog.show() });
            entries.push({ text: qsTr("Add a cloud drive…"), icon: "cloud", run: () => cloudDriveDialog.show() });
        }
        if (f.kind === "home") {
            entries.push({ text: qsTr("Privacy"), icon: "shield", submenu: privacyEntries() });
        }
        if (f.kind === "gallery") {
            entries.push({ text: qsTr("Manage collection"), icon: "options", run: () => galleryDialog.open() });
        }
        if (f.kind === "bin") {
            entries.push({ text: qsTr("Empty Recycle Bin"), icon: "bin", enabled: FileOps.binCount > 0, run: () => FileOps.emptyBin() });
            entries.push({ text: qsTr("Restore all"), icon: "restore", enabled: f.count > 0, run: () => root.restore() });
        }
        if (entries[entries.length - 1].separator) {
            entries.pop();
        }
        openMenu(entries, item, false, x, y, 280);
    }

    // MenusApps.dc "Files, sidebar folder" and MenusShell.dc "Bin". Every
    // pinned folder has "Unpin from sidebar", Desktop and the other
    // standard ones too, as in Quick access on Windows; pinning one again
    // puts it back. The Recycle Bin has no Properties of its own.
    function openPlaceMenu(item, x, y, place) {
        if (place.kind === "folder") {
            openTreeFolderMenu(item, x, y, place);
            return;
        }
        const entries = [];
        const hasUrl = place.url.toString().length > 0;
        entries.push({ text: qsTr("Open"), icon: "open", bold: true, run: () => sidebar.open(place, false) });
        if (place.expandable) {
            const row = place.index;
            entries.push({ text: place.expanded ? qsTr("Collapse") : qsTr("Expand"), icon: place.expanded ? "chevron-up" : "chevron-down", run: () => sidebar.toggleRow(row) });
        }
        if (place.kind === "bin") {
            entries.push({ separator: true });
            entries.push({ text: qsTr("Empty Recycle Bin"), icon: "menu-uninstall", danger: true, enabled: FileOps.binCount > 0, run: () => FileOps.emptyBin() });
            openMenu(entries, item, false, x, y, 280);
            return;
        }
        if (hasUrl) {
            entries.push({ text: qsTr("Open in new window"), icon: "menu-window", run: () => App.openWindow([place.url]) });
        }
        entries.push({ text: qsTr("Open in new tab"), icon: "plus", run: () => sidebar.open(place, true) });
        const formattable = place.removable && place.udi.length > 0 && DriveFormat.canFormat(place.udi);
        if ((place.removable && hasUrl) || formattable) {
            entries.push({ separator: true });
        }
        if (place.removable && hasUrl) {
            entries.push({ text: qsTr("Eject"), icon: "eject", run: () => FileOps.ejectDrive(place.udi) });
        }
        if (place.kind === "drive" && FileOps.isNetworkDrive(place.udi)) {
            const udi = place.udi;
            entries.push({ separator: true });
            entries.push({ text: qsTr("Disconnect"), icon: "eject", run: () => FileOps.disconnectNetworkDrive(udi) });
        }
        if (place.kind === "drive" && CloudDrives.isCloudDrive(place.udi)) {
            entries.push({ separator: true });
            root.cloudDriveEntries(entries, place.udi);
        }
        if (formattable) {
            entries.push({ text: qsTr("Format…"), icon: "drive", run: () => root.formatDrive(place.udi, place.name) });
        }
        if (place.kind === "pinned") {
            const pinned = place.url;
            entries.push({ separator: true });
            entries.push({ text: qsTr("Unpin from sidebar"), icon: "unpin", run: () => PlacesModel.unpin(pinned) });
            // The keyboard's way to rearrange the pins, which the mouse
            // drags up and down.
            const at = PlacesModel.rowFor(pinned) - PlacesModel.firstPinRow();
            entries.push({ text: qsTr("Move up"), icon: "chevron-up", enabled: at > 0, run: () => PlacesModel.movePin(at, at - 1) });
            entries.push({ text: qsTr("Move down"), icon: "chevron-down", enabled: at < PlacesModel.pinCount() - 1, run: () => PlacesModel.movePin(at, at + 1) });
        }
        if (place.kind === "place" || place.kind === "pinned" || (place.kind === "drive" && hasUrl)) {
            const target = place.url;
            entries.push({ separator: true });
            if (hasUrl && !target.toString().startsWith("wildos:")) {
                entries.push({ text: qsTr("Copy as path"), icon: "link", run: () => FileOps.copyPaths([target]) });
            }
            entries.push({ text: qsTr("Properties"), icon: "properties", run: () => root.properties([target]) });
        }
        openMenu(entries, item, false, x, y, 280);
    }

    // A folder opened under a place in the sidebar: the folder's own menu
    // from the file view, with Expand or Collapse as on Windows.
    function openTreeFolderMenu(item, x, y, place) {
        const url = place.url;
        const urls = [url];
        const row = place.index;
        const local = url.toString().startsWith("file:");
        const target = { kind: place.kind, url: url, udi: place.udi };
        const entries = [
            { text: qsTr("Open"), icon: "open", bold: true, run: () => sidebar.open(target, false) }
        ];
        if (place.expandable) {
            entries.push({ text: place.expanded ? qsTr("Collapse") : qsTr("Expand"), icon: place.expanded ? "chevron-up" : "chevron-down", run: () => sidebar.toggleRow(row) });
        }
        entries.push({ text: qsTr("Open in new tab"), icon: "new-tab", run: () => root.newTab(url, false) });
        entries.push({ text: qsTr("Open in new window"), icon: "new-window", run: () => App.openWindow(urls) });
        entries.push({ separator: true });
        entries.push({ text: qsTr("Copy as path"), icon: "link", shortcut: qsTr("Ctrl+Shift+C"), run: () => FileOps.copyPaths(urls) });
        if (PlacesModel.isPinned(url)) {
            entries.push({ text: qsTr("Unpin from sidebar"), icon: "unpin", run: () => PlacesModel.unpin(url) });
        } else if (PlacesModel.canPin(url)) {
            entries.push({ text: qsTr("Pin to sidebar"), icon: "pin", run: () => PlacesModel.pin(url) });
        }
        if (local) {
            entries.push({ text: qsTr("Open in Terminal"), icon: "terminal", run: () => FileOps.openTerminal(url) });
        }
        if (local && Rewind.available && Rewind.covers(url)) {
            entries.push({ text: qsTr("Rewind"), icon: "restore", run: () => root.startRewind(url) });
        }
        entries.push({ separator: true });
        entries.push({ text: qsTr("Properties"), icon: "properties", shortcut: qsTr("Alt+Enter"), run: () => root.properties(urls) });
        const quick = [
            { icon: "cut", tip: qsTr("Cut (Ctrl+X)"), run: () => FileOps.cut(urls) },
            { icon: "copy", tip: qsTr("Copy (Ctrl+C)"), run: () => FileOps.copy(urls) },
            { icon: "delete", tip: qsTr("Delete (Delete)"), run: () => FileOps.trash(urls) }
        ];
        openMenu(entries, item, false, x, y, 270, quick);
    }

    // Gallery's Collection button: all the folders, one of them, or
    // Manage collection to change which folders there are.
    function openCollectionMenu(anchorItem) {
        const chosen = Gallery.collection.toString();
        const entries = [
            { text: qsTr("All collections"), radio: true, checked: chosen.length === 0, run: () => Gallery.collection = "" }
        ];
        for (const f of Gallery.folders) {
            const url = f.url;
            entries.push({ text: f.name, radio: true, checked: chosen === url.toString(), run: () => Gallery.collection = url });
        }
        entries.push({ separator: true });
        entries.push({ text: qsTr("Manage collection"), icon: "options", run: () => galleryDialog.open() });
        openMenu(entries, anchorItem, true, 0, 0, 260);
    }

    function showScope(anchorItem) {
        scopeCard.title = folder.scope;
        scopeCard.detail = folder.scopeDetail;
        const p = anchorItem.mapToItem(root, anchorItem.width, anchorItem.height + 6);
        scopeCard.anchorX = p.x;
        scopeCard.anchorY = p.y;
        scopeCard.shown = true;
        scopeCard.forceActiveFocus();
    }

    // Keyboard, as in Explorer.

    property string typed: ""
    Timer {
        id: typedTimer
        interval: 1000
        onTriggered: root.typed = ""
    }

    function handleKey(event, view) {
        const f = folder;
        if (!f) {
            return;
        }
        const mods = event.modifiers;
        const ctrl = mods & Qt.ControlModifier;
        const shift = mods & Qt.ShiftModifier;
        const alt = mods & Qt.AltModifier;
        const cols = view.columns();
        const across = view.across ? view.across() : (cols > 1 ? 1 : 0);
        const n = f.count;
        const cur = f.currentIndex;
        const move = row => {
            keyboardUsed = true;
            if (n > 0) {
                f.moveCurrent(Math.max(0, Math.min(n - 1, row)), mods);
            }
        };
        switch (event.key) {
        case Qt.Key_Left:
            if (across > 0 && !alt) {
                move(cur < 0 ? 0 : cur - across);
            } else {
                return;
            }
            break;
        case Qt.Key_Right:
            if (across > 0 && !alt) {
                move(cur < 0 ? 0 : cur + across);
            } else {
                return;
            }
            break;
        case Qt.Key_Up:
            if (alt) {
                return;
            }
            move(cur < 0 ? 0 : cur - cols);
            break;
        case Qt.Key_Down:
            move(cur < 0 ? 0 : cur + cols);
            break;
        case Qt.Key_Home:
            move(0);
            break;
        case Qt.Key_End:
            move(n - 1);
            break;
        case Qt.Key_PageUp:
            move(cur - view.pageRows());
            break;
        case Qt.Key_PageDown:
            move(cur + view.pageRows());
            break;
        case Qt.Key_Return:
        case Qt.Key_Enter:
            if (alt) {
                properties();
            } else {
                openSelection();
            }
            break;
        case Qt.Key_Backspace:
            f.back();
            break;
        case Qt.Key_Delete:
            remove(shift);
            break;
        case Qt.Key_F2:
            rename();
            break;
        case Qt.Key_Escape:
            f.clearSelection();
            break;
        case Qt.Key_Space:
            // Ctrl+Space toggles the item, as in Explorer; a space in the
            // middle of typing a name is part of the name; otherwise Space
            // is Quick Look.
            if (ctrl && cur >= 0) {
                f.select(cur, Qt.ControlModifier);
            } else if (root.typed.length > 0) {
                typeAhead(" ");
            } else if (f.kind === "computer") {
                if (cur >= 0 && !f.isSelected(cur)) {
                    f.select(cur, 0);
                }
            } else {
                quickLook();
            }
            break;
        case Qt.Key_Menu:
            openContextAtCurrent(view);
            break;
        case Qt.Key_F10:
            if (shift) {
                openContextAtCurrent(view);
            } else {
                return;
            }
            break;
        case Qt.Key_A:
            if (ctrl) {
                f.selectAll();
            } else {
                typeAhead(event.text);
            }
            break;
        case Qt.Key_C:
            if (ctrl) {
                copy();
            } else {
                typeAhead(event.text);
            }
            break;
        case Qt.Key_X:
            if (ctrl) {
                cut();
            } else {
                typeAhead(event.text);
            }
            break;
        case Qt.Key_V:
            if (ctrl) {
                paste();
            } else {
                typeAhead(event.text);
            }
            break;
        case Qt.Key_Z:
            if (ctrl) {
                FileOps.undo();
            } else {
                typeAhead(event.text);
            }
            break;
        case Qt.Key_Y:
            if (ctrl) {
                FileOps.redo();
            } else {
                typeAhead(event.text);
            }
            break;
        default:
            if (ctrl || alt || event.text.length === 0 || event.text.charCodeAt(0) < 32) {
                return;
            }
            typeAhead(event.text);
            break;
        }
        event.accepted = true;
    }

    // Typing a name jumps to it, as in Explorer.
    function typeAhead(text) {
        if (text.length === 0) {
            return;
        }
        const f = folder;
        const repeat = typed.length === 1 && text.toLowerCase() === typed.toLowerCase();
        typed = repeat ? typed : typed + text;
        typedTimer.restart();
        const from = repeat || typed.length === 1 ? f.currentIndex + 1 : Math.max(0, f.currentIndex);
        const row = f.findPrefix(typed, Math.max(0, from));
        if (row >= 0) {
            keyboardUsed = true;
            f.select(row, 0);
        }
    }

    // Quick Look shows the item with the keyboard focus when it is selected,
    // the first selected item otherwise. With nothing selected, Space picks
    // the focused item first, as it did before Quick Look.
    property var quickLookWindow: null

    function quickLook() {
        const f = folder;
        let row = f.currentIndex;
        if (row < 0 || !f.isSelected(row)) {
            if (f.selectedCount > 0) {
                row = f.rowForUrl(selection()[0]);
            } else if (row >= 0) {
                f.select(row, 0);
            }
        }
        if (row < 0) {
            return;
        }
        if (!quickLookWindow) {
            quickLookWindow = quickLookComponent.createObject(root, { transientParent: root.Window.window });
        }
        quickLookWindow.show(f.urlAt(row));
    }

    // The arrow keys while Quick Look is open: Left and Right step through
    // the items in order whatever the layout, Up and Down by a row.
    function quickLookStep(delta, vertical) {
        const f = folder;
        if (!f || f.count === 0) {
            return;
        }
        const rowSize = vertical && content.item ? content.item.columns() : 1;
        const cur = f.currentIndex < 0 ? 0 : f.currentIndex;
        keyboardUsed = true;
        f.moveCurrent(Math.max(0, Math.min(f.count - 1, cur + delta * rowSize)), 0);
    }

    function openContextAtCurrent(view) {
        if (folder.selectedCount === 0) {
            openFolderMenu(view, 24, 24);
            return;
        }
        const r = view.itemRect(folder.currentIndex >= 0 ? folder.currentIndex : 0);
        openItemMenu(view, r.x + 24, r.y + r.height / 2);
    }

    // Layout

    Column {
        anchors.fill: parent

        TitleBar {
            id: titleBar
            width: parent.width
            view: root
            frame: root.frame
        }

        NavBar {
            id: nav
            width: parent.width
            folder: root.folder
            view: root
        }

        CommandBar {
            width: parent.width
            folder: root.folder
            view: root
        }

        RewindBar {
            id: rewindBar
            width: parent.width
            visible: root.rewinding
            timeline: timeline
            onBackToNow: root.stopRewind()
        }

        // Network, on a network the firewall treats as public: why no other
        // PC or NAS shows up here.
        Loader {
            id: publicNote
            readonly property bool needed: !!item && item.needed
            width: parent.width
            height: needed ? item.implicitHeight : 0
            visible: needed
            active: !!root.folder && /^(remote|network|smb):\/*$/.test(root.folder.url.toString())
            sourceComponent: Item {
                readonly property bool needed: noteText.needed
                implicitHeight: noteText.implicitHeight + 16

                UI.PublicNetworkNote {
                    id: noteText
                    anchors.left: parent.left
                    anchors.leftMargin: (sidebar.visible ? sidebar.width : 0) + 22
                    anchors.right: parent.right
                    anchors.rightMargin: 22
                    anchors.verticalCenter: parent.verticalCenter
                }
            }
        }

        Item {
            width: parent.width
            height: parent.height - titleBar.height - nav.height - Metrics.commandHeight - (status.visible ? status.height : 0)
                    - (root.rewinding ? rewindBar.height + rewindDock.height : 0) - publicNote.height

            Sidebar {
                id: sidebar
                visible: Settings.navigationPane
                height: parent.height
                // Above the files, so the grip on its edge can be caught
                // from either side of the line.
                z: 1
                folder: root.folder
                view: root
            }

            Loader {
                id: content
                anchors.left: sidebar.visible ? sidebar.right : parent.left
                anchors.right: pane.visible ? pane.left : parent.right
                height: parent.height
                focus: true
                sourceComponent: !root.folder ? null : root.rewinding ? rewindComponent : root.folder.kind === "computer" ? computerComponent : root.folder.kind === "gallery" ? galleryComponent : root.folder.viewMode === "details" ? detailsComponent : root.folder.viewMode === "content" ? contentComponent : iconsComponent
                onLoaded: if (root.Window.window && root.Window.window.active) item.forceActiveFocus()
                // A folder opened rises a few pixels as it fades in, as
                // Settings pages do. It is quick and only moves what is
                // already drawn, so the files never wait for it.
                transform: UI.Reveal {
                    item: content
                    key: root.folder ? root.folder.url.toString() : ""
                    dy: UI.Style.travelSmall
                    duration: UI.Style.motionFast
                }
            }

            // The Details pane or the Preview pane, whichever is on, in one
            // place on the right whose edge drags like the sidebar's.
            Item {
                id: pane
                readonly property bool open: (Settings.detailsPane || Settings.previewPane) && parent.width > 640
                // The width while its edge is being dragged; 0 otherwise.
                property int dragWidth: 0
                readonly property int widest: Math.max(200, Math.min(900, parent.width - (sidebar.visible ? sidebar.width : 0) - 280))
                visible: open
                anchors.right: parent.right
                width: dragWidth > 0 ? dragWidth : Math.min(Settings.paneWidth, widest)
                height: parent.height

                Loader {
                    anchors.fill: parent
                    active: pane.open
                    sourceComponent: Settings.previewPane ? previewPaneComponent : detailsPaneComponent
                }

                MouseArea {
                    id: paneGrip
                    anchors.left: parent.left
                    anchors.leftMargin: -3
                    width: 7
                    height: parent.height
                    hoverEnabled: true
                    cursorShape: Qt.SplitHCursor
                    Accessible.role: Accessible.Separator
                    Accessible.name: qsTr("Pane width")
                    property real startX
                    property int startWidth

                    onPressed: mouse => {
                        startX = mapToItem(null, mouse.x, 0).x;
                        startWidth = pane.width;
                    }
                    onPositionChanged: mouse => {
                        if (pressed) {
                            pane.dragWidth = Math.max(200, Math.min(pane.widest, Math.round(startWidth - (mapToItem(null, mouse.x, 0).x - startX))));
                        }
                    }
                    onReleased: {
                        if (pane.dragWidth > 0) {
                            Settings.paneWidth = pane.dragWidth;
                            pane.dragWidth = 0;
                        }
                    }
                    onDoubleClicked: Settings.paneWidth = 264

                    Rectangle {
                        anchors.horizontalCenter: parent.horizontalCenter
                        width: paneGrip.pressed ? 2 : 1
                        height: parent.height
                        color: UI.Style.accent
                        opacity: paneGrip.pressed ? 1 : paneGrip.containsMouse ? 0.6 : 0
                        Behavior on opacity {
                            NumberAnimation { duration: UI.Style.hoverDuration }
                        }
                    }
                }
            }
        }

        RewindDock {
            id: rewindDock
            width: parent.width
            visible: root.rewinding
            timeline: timeline
            current: root.rewinding && content.item && content.item.current !== undefined ? content.item.current : -1
            onPutBack: Rewind.putBack(timeline.version(current), timeline.liveUrl(current))
            onPutBackCopy: Rewind.putBackCopy(timeline.version(current), timeline.liveUrl(current))
        }

        StatusBar {
            id: status
            visible: Settings.statusBar
            width: parent.width
            folder: root.folder
        }
    }

    // The window's edge takes the accent while the timeline is open, so the
    // past is never mistaken for the folder as it is.
    Rectangle {
        anchors.fill: parent
        visible: root.rewinding
        color: "transparent"
        border.width: 2
        border.color: UI.Style.accent
        z: 10
    }

    Component {
        id: rewindComponent
        RewindView {
            timeline: timeline
            onOpenRow: row => {
                const entry = timeline.entries[row];
                const live = timeline.liveUrl(row);
                if (entry.dir) {
                    if (entry.status !== "deleted") {
                        root.folder.openUrl(live);
                    }
                } else if (timeline.position >= timeline.moments.length - 1) {
                    FileOps.open([live]);
                } else {
                    Rewind.open(timeline.version(row), live);
                }
            }
        }
    }

    Shortcut {
        sequences: ["Escape"]
        enabled: root.rewinding && root.contentFocused
        onActivated: root.stopRewind()
    }

    Component {
        id: detailsPaneComponent
        DetailsPane {
            folder: root.folder
        }
    }

    Component {
        id: previewPaneComponent
        PreviewPane {
            folder: root.folder
        }
    }

    Component {
        id: detailsComponent
        DetailsView {
            folder: root.folder
            view: root
        }
    }

    Component {
        id: iconsComponent
        IconsView {
            folder: root.folder
            view: root
            mode: root.folder ? root.folder.viewMode : "icons"
        }
    }

    Component {
        id: computerComponent
        ComputerView {
            folder: root.folder
            view: root
        }
    }

    Component {
        id: galleryComponent
        GalleryView {
            folder: root.folder
            view: root
        }
    }

    Component {
        id: contentComponent
        ContentView {
            folder: root.folder
            view: root
        }
    }

    Shortcut {
        sequences: ["Alt+Shift+P"]
        onActivated: Settings.detailsPane = !Settings.detailsPane
    }
    // Ctrl+Shift+1 to 8 pick the layouts, as in File Explorer.
    Shortcut {
        sequences: ["Ctrl+Shift+1"]
        onActivated: root.setLayout(0)
    }
    Shortcut {
        sequences: ["Ctrl+Shift+2"]
        onActivated: root.setLayout(1)
    }
    Shortcut {
        sequences: ["Ctrl+Shift+3"]
        onActivated: root.setLayout(2)
    }
    Shortcut {
        sequences: ["Ctrl+Shift+4"]
        onActivated: root.setLayout(3)
    }
    Shortcut {
        sequences: ["Ctrl+Shift+5"]
        onActivated: root.setLayout(4)
    }
    Shortcut {
        sequences: ["Ctrl+Shift+6"]
        onActivated: root.setLayout(5)
    }
    Shortcut {
        sequences: ["Ctrl+Shift+7"]
        onActivated: root.setLayout(6)
    }
    Shortcut {
        sequences: ["Ctrl+Shift+8"]
        onActivated: root.setLayout(7)
    }

    // Window-wide keys. Keys that act on files live in the views, so they
    // never fire while typing in the address bar or a name.
    Shortcut {
        sequences: ["Ctrl+T"]
        onActivated: root.newTab(root.home)
    }
    Shortcut {
        sequences: ["Ctrl+W", "Ctrl+F4"]
        onActivated: root.closeTab(root.currentIndex)
    }
    Shortcut {
        sequences: ["Ctrl+Tab", "Ctrl+PgDown"]
        onActivated: root.currentIndex = (root.currentIndex + 1) % root.tabs.length
    }
    Shortcut {
        sequences: ["Ctrl+Shift+Tab", "Ctrl+PgUp"]
        onActivated: root.currentIndex = (root.currentIndex + root.tabs.length - 1) % root.tabs.length
    }
    Shortcut {
        sequences: ["Ctrl+Shift+T"]
        onActivated: root.reopenTab()
    }
    // Ctrl+Shift+Page Up and Page Down move the tab along the bar, and
    // Ctrl+1 to 8 pick a tab by its place, Ctrl+9 the last, as browsers do.
    Shortcut {
        sequences: ["Ctrl+Shift+PgUp"]
        onActivated: root.moveTab(root.currentIndex, root.currentIndex - 1)
    }
    Shortcut {
        sequences: ["Ctrl+Shift+PgDown"]
        onActivated: root.moveTab(root.currentIndex, root.currentIndex + 1)
    }
    Shortcut {
        sequences: ["Ctrl+1"]
        onActivated: root.showTab(0)
    }
    Shortcut {
        sequences: ["Ctrl+2"]
        onActivated: root.showTab(1)
    }
    Shortcut {
        sequences: ["Ctrl+3"]
        onActivated: root.showTab(2)
    }
    Shortcut {
        sequences: ["Ctrl+4"]
        onActivated: root.showTab(3)
    }
    Shortcut {
        sequences: ["Ctrl+5"]
        onActivated: root.showTab(4)
    }
    Shortcut {
        sequences: ["Ctrl+6"]
        onActivated: root.showTab(5)
    }
    Shortcut {
        sequences: ["Ctrl+7"]
        onActivated: root.showTab(6)
    }
    Shortcut {
        sequences: ["Ctrl+8"]
        onActivated: root.showTab(7)
    }
    Shortcut {
        sequences: ["Ctrl+9"]
        onActivated: root.showTab(root.tabs.length - 1)
    }
    Shortcut {
        sequences: ["Ctrl+N"]
        onActivated: App.openWindow([root.folder.url])
    }
    Shortcut {
        sequences: ["Ctrl+Shift+N"]
        onActivated: if (root.folder.writable && !root.rewinding) FileOps.newFolder(root.folder.url)
    }
    Shortcut {
        sequences: ["Ctrl+L", "Alt+D", "F4"]
        onActivated: nav.address.edit()
    }
    Shortcut {
        sequences: ["Ctrl+F", "Ctrl+E", "F3"]
        onActivated: {
            nav.search.forceActiveFocus();
            nav.search.selectAll();
        }
    }
    Shortcut {
        sequences: ["Alt+Left"]
        onActivated: root.folder.back()
    }
    Shortcut {
        sequences: ["Alt+Right"]
        onActivated: root.folder.forward()
    }
    Shortcut {
        sequences: ["Alt+Up"]
        onActivated: root.folder.up()
    }
    Shortcut {
        sequences: ["F5", "Ctrl+R"]
        onActivated: root.folder.refresh()
    }
    Shortcut {
        sequences: ["Ctrl+Shift+C"]
        onActivated: if (root.folder && root.folder.selectedCount > 0) FileOps.copyPaths(root.selection())
    }
    Shortcut {
        sequences: ["Ctrl+H"]
        onActivated: Settings.showHidden = !Settings.showHidden
    }
    Shortcut {
        sequences: ["Alt+P"]
        onActivated: Settings.previewPane = !Settings.previewPane
    }
    Shortcut {
        sequences: ["Alt+Shift+P"]
        onActivated: Settings.detailsPane = !Settings.detailsPane
    }
    // F6 moves the keyboard between the places and the files, as in
    // File Explorer.
    Shortcut {
        sequences: ["F6", "Shift+F6"]
        onActivated: sidebar.focused || !sidebar.visible ? root.focusContent() : sidebar.takeFocus()
    }

    // Mouse back and forward buttons. A handler, not a MouseArea over
    // everything: every MouseArea claims the pointer shape where it lies,
    // so one on top kept the arrow over the column and pane dividers.
    TapHandler {
        acceptedButtons: Qt.BackButton | Qt.ForwardButton
        onTapped: (point, button) => button === Qt.BackButton ? root.folder.back() : root.folder.forward()
    }

    // Overlays

    UI.Menu {
        id: menu
        markColumn: true
        onClosed: root.searchMenuShown = false
    }

    UI.Menu {
        id: shareMenu
        onClosed: root.focusContent()
    }

    FocusScope {
        id: scopeCard
        property string title
        property string detail
        property real anchorX
        property real anchorY
        property bool shown: false
        anchors.fill: parent
        // Stays until it has faded out.
        visible: shown || scopeFade.running
        z: 950
        Keys.onEscapePressed: shown = false
        onShownChanged: if (!shown) root.focusContent()

        MouseArea {
            anchors.fill: parent
            enabled: scopeCard.shown
            onPressed: scopeCard.shown = false
        }

        UI.BoxShadow {
            x: Math.max(8, scopeCard.anchorX - width)
            y: scopeCard.anchorY
            width: 300
            height: scopeColumn.implicitHeight + 32
            radius: UI.Style.radiusMd
            surfaceColor: UI.Style.glassMenu
            borderWidth: 1
            borderColor: UI.Style.borderMenu
            opacity: scopeCard.shown ? 1 : 0
            Behavior on opacity {
                NumberAnimation {
                    id: scopeFade
                    duration: UI.Style.motionFast
                    easing: UI.Style.easeOut
                }
            }
            color: UI.Style.shadowMenu
            verticalOffset: 12
            blur: 1.0
            blurMax: 32

            Column {
                id: scopeColumn
                x: 16
                y: 16
                width: parent.width - 32
                spacing: 8

                Row {
                    spacing: 8
                    UI.Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: "shield"
                        size: 16
                        strokeWidth: 2
                        color: UI.Style.accent
                    }
                    UI.Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: scopeCard.title
                        font.weight: UI.Style.weightSemiBold
                    }
                }
                UI.Label {
                    width: parent.width
                    text: scopeCard.detail
                    color: UI.Style.inkMuted
                    wrapMode: Text.Wrap
                    elide: Text.ElideNone
                    lineHeight: 1.3
                }
            }
        }
    }

    UI.Dialog {
        id: errorDialog
        title: qsTr("That did not work")
        onClosed: root.focusContent()
        buttons: [
            UI.Button {
                kind: "primary"
                text: qsTr("Close")
                onClicked: errorDialog.close()
            }
        ]
    }

    // A failure Files has only a general sentence for: what the system
    // reported waits behind "Details", for whoever is asked to help.
    UI.Dialog {
        id: detailDialog
        property string detail
        property bool shown: false
        title: qsTr("That did not work")
        onClosed: root.focusContent()

        UI.LinkButton {
            Layout.alignment: Qt.AlignLeft
            Layout.leftMargin: -4
            visible: !detailDialog.shown
            text: qsTr("Details")
            onClicked: detailDialog.shown = true
        }

        UI.Label {
            Layout.fillWidth: true
            visible: detailDialog.shown
            text: detailDialog.detail
            size: 12
            color: UI.Style.inkMuted
            wrapMode: Text.Wrap
            elide: Text.ElideNone
        }

        buttons: [
            UI.Button {
                kind: "primary"
                text: qsTr("Close")
                onClicked: detailDialog.close()
            }
        ]
    }

    PromptDialog {
        mine: FileOps.activeWindow === root.Window.window
        onClosed: root.focusContent()
    }

    Component {
        id: propertiesComponent
        PropertiesWindow {}
    }

    Component {
        id: quickLookComponent
        QuickLook {
            view: root
        }
    }

    // Folder Options' Clear on Windows: the recent files list, here and in
    // Start, and the folders Home has seen opened.
    UI.Dialog {
        id: clearHistoryDialog
        title: qsTr("Clear Files history?")
        text: qsTr("Home will forget the files you opened recently and the folders you open most. Start's recommended files and recent searches are cleared too. Your files and favourites stay as they are.")
        onClosed: root.focusContent()
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: clearHistoryDialog.close()
            },
            UI.Button {
                kind: "primary"
                text: qsTr("Clear")
                onClicked: {
                    clearHistoryDialog.close();
                    Home.clearHistory();
                    Search.clearHistory();
                }
            }
        ]
    }

    // As OneDrive's "Unlink this PC" asks first: the files stay in the cloud,
    // but the sign-in and the copies kept on this PC go.
    UI.Dialog {
        id: removeCloudDialog
        property string udi
        title: qsTr("Remove this cloud drive?")
        text: qsTr("Files will sign out of it and forget the copies kept on this PC. Everything stays in the cloud, and you can add the drive again at any time.")
        onClosed: root.focusContent()
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: removeCloudDialog.close()
            },
            UI.Button {
                kind: "primary"
                text: qsTr("Remove")
                onClicked: {
                    removeCloudDialog.close();
                    CloudDrives.removeDrive(removeCloudDialog.udi);
                }
            }
        ]
    }

    // Opening a blank drive, as Windows asks "You need to format the disk
    // before you can use it".
    UI.Dialog {
        id: needsFormatDialog
        property string udi
        property string kind
        readonly property string lower: /^(USB|SD) /.test(kind) ? kind : kind.charAt(0).toLowerCase() + kind.slice(1)
        title: qsTr("Format this %1?").arg(lower)
        text: qsTr("This %1 has nothing on it Wild OS can read, so it needs formatting before it can be used. Formatting erases anything on it.").arg(lower)
        onClosed: root.focusContent()
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: needsFormatDialog.close()
            },
            UI.Button {
                kind: "primary"
                text: qsTr("Format…")
                onClicked: {
                    needsFormatDialog.close();
                    root.formatDrive(needsFormatDialog.udi, needsFormatDialog.kind);
                }
            }
        ]
    }

    FormatDialog {
        id: formatDialog
        onClosed: root.focusContent()
        onOpenDrive: path => root.folder.openUrl("file://" + path)
    }

    GalleryCollectionDialog {
        id: galleryDialog
        hostWindow: root.Window.window
    }

    ShortcutDialog {
        id: shortcutDialog
        hostWindow: root.Window.window
        onClosed: root.focusContent()
    }

    ExtractDialog {
        id: extractDialog
        hostWindow: root.Window.window
        onClosed: root.focusContent()
    }

    NearbyDialog {
        id: nearbyDialog
        onClosed: root.focusContent()
    }

    MapDriveDialog {
        id: mapDriveDialog
        onClosed: root.focusContent()
        onMapped: address => root.folder.openUrl(address)
    }

    CloudDriveDialog {
        id: cloudDriveDialog
        onClosed: root.focusContent()
        onAdded: folder => root.folder.openUrl(folder)
    }

    OpenWithDialog {
        id: openWithDialog
        onClosed: root.focusContent()
    }

    UI.Toast {
        id: toast
        z: 800
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: Metrics.statusHeight + 16
    }
}
