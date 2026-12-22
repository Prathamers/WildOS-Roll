pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Controls
import QtQuick.Layouts
import org.kde.plasma.private.clipboard as Klipper
import WildOS.UI as UI
import WildOS.Clipboard

// Clipboard history (ClipboardEmoji.dc, Win+V): text, pictures and file
// paths copied since the computer started, newest first, each with when and
// from which app, a button to delete it, a pin and a menu. Click one to
// paste it, or type to search. The history is Klipper's, the same model
// Plasma's clipboard widget uses; pins are kept by Pins so they outlast a
// restart. With the history turned off (History.on) only what is on the
// clipboard now stays in the model, so that it can still be pasted once the
// app it came from has closed.
Item {
    id: page

    required property string activeApp
    required property bool terminal
    // A pick goes straight into an app, rather than only on the clipboard.
    required property bool pastes

    // With the history off there is only the button to go to.
    KeyNavigation.tab: turnOn.visible && !turnOn.activeFocus ? turnOn : null

    // When each item arrived and what was in front then; Klipper keeps
    // neither for us.
    property var meta: ({})
    property var items: []
    property real now: Date.now()
    // The one the arrow keys reached, -1 before they are used.
    property int cursor: -1
    readonly property var words: search.text.toLowerCase().split(/\s+/).filter(w => w.length > 0)
    readonly property var shownItems: words.length === 0 ? items : items.filter(item => {
        const hay = haystack(item);
        return words.every(w => hay.includes(w));
    })

    onWordsChanged: {
        cursor = -1;
        list.positionViewAtBeginning();
    }

    // Shown afresh: the search box has the keyboard, so typing searches
    // while Enter, Delete and the arrow keys work the list.
    function start(): void {
        History.readChoice();
        search.clear();
        cursor = -1;
        rebuild();
        late.restart();
        list.positionViewAtBeginning();
        takeKeyboard();
    }

    function takeKeyboard(): void {
        if (search.visible) {
            search.forceActiveFocus();
        } else {
            page.forceActiveFocus();
        }
    }

    function haystack(item: var): string {
        const text = item.kind === "image" ? qsTr("Picture") : item.kind === "url" ? addresses(item.text).map(decoded).join(" ") : item.text.slice(0, 100000);
        return (text + " " + item.source).toLowerCase();
    }

    function moveCursor(step: int): void {
        const last = shownItems.length - 1;
        cursor = Math.min(last, Math.max(cursor < 0 ? -1 : 0, cursor + step));
        if (cursor >= 0) {
            list.positionViewAtIndex(cursor, ListView.Contain);
        }
    }

    // Klipper's roles (historymodel.h): Qt::UserRole + 1 is the item's id,
    // + 3 its type, + 4 a picture's file.
    readonly property int uuidRole: 257
    readonly property int typeRole: 259
    readonly property int imageRole: 260

    function rebuild(): void {
        const out = [];
        const keys = {};
        // Only what is still in the history: what was removed is forgotten
        // here as well.
        const meta = {};
        for (let i = 0; i < history.count; i++) {
            const index = history.index(i, 0);
            const uuid = String(history.data(index, uuidRole));
            const type = history.data(index, typeRole);
            let text = type === 4 ? "" : String(history.data(index, 0) || "");
            const image = String(history.data(index, imageRole));
            // Firefox's Copy image gives the picture's address as text with
            // it; an office app's text with a picture of it stays text.
            const kind = type === 8 ? "url" : type === 4 || (image.length > 0 && /^\s*(https?|data|file|blob):\S+\s*$/i.test(text)) ? "image" : "text";
            if (kind === "image") {
                text = "";
            }
            const m = page.meta[uuid] || { time: Date.now(), source: page.activeApp, key: "" };
            meta[uuid] = m;
            // A picture's key is made from its file, which Klipper has not
            // written yet when the picture arrives.
            if (m.key.length === 0 && (kind !== "image" || page.visible)) {
                m.key = Pins.keyFor(kind, text, image);
            }
            keys[m.key] = true;
            out.push({ uuid: uuid, kind: kind, text: text, image: image, time: m.time, source: m.source, key: m.key });
        }
        // Pins from before the last restart, which Klipper no longer has.
        const pins = Pins.items;
        for (let j = 0; j < pins.length; j++) {
            const p = pins[j];
            if (!keys[p.key]) {
                out.push({ uuid: "", kind: p.kind, text: p.text || "", image: p.image || "", time: p.time, source: p.source || "", key: p.key });
            }
        }
        page.meta = meta;
        // A new list starts at its top; this one is the same with a change.
        const y = list.contentY - list.originY;
        page.items = out;
        cursor = Math.min(cursor, shownItems.length - 1);
        list.forceLayout();
        list.contentY = list.originY + Math.max(0, Math.min(y, list.contentHeight - list.height));
    }

    // "9 Nov" or "Nov 9" as the regional format in Settings orders them,
    // from its long date with the weekday and year taken out.
    function dayAndMonth(when: var): string {
        const format = UI.RegionFormat.dayAndMonth.replace("MMMM", "MMM");
        return Qt.locale(qsTr("en_GB", "locale for day and month names")).toString(when, format);
    }

    function ago(time: real): string {
        const minutes = Math.floor((now - time) / 60000);
        if (minutes < 1) {
            return qsTr("Just now");
        }
        if (minutes < 60) {
            return qsTr("%1 min ago").arg(minutes);
        }
        const hours = Math.floor(minutes / 60);
        if (hours < 24) {
            return qsTr("%1 hr ago").arg(hours);
        }
        return hours < 48 ? qsTr("Yesterday") : dayAndMonth(new Date(time));
    }

    // Klipper joins the addresses of several files with spaces, and
    // percent-encodes any inside them.
    function addresses(text: string): var {
        return text.split(/\s+/).filter(l => l.length > 0);
    }

    function decoded(address: string): string {
        const path = address.replace(/^file:\/\//, "");
        try {
            return decodeURIComponent(path);
        } catch (e) {
            return path;
        }
    }

    // The picture for files whose first is a picture file on this computer.
    function fileThumb(text: string): string {
        const first = addresses(text)[0] || "";
        if (!/^file:\/\/\/.*\.(png|jpe?g|jfif|gif|bmp|webp|avif|hei[cf]|tiff?|jxl|ico)$/i.test(first)) {
            return "";
        }
        return "image://clipboardfile/" + encodeURIComponent(decoded(first));
    }

    // A file path as people read it: ~ for home, or only the name under its
    // picture, and how many more.
    function pathText(text: string): string {
        const files = addresses(text);
        if (files.length === 0) {
            return text;
        }
        let first = decoded(files[0]);
        const home = PanelApp.home;
        if (fileThumb(text).length > 0) {
            first = first.substring(first.lastIndexOf("/") + 1);
        } else if (home.length > 0 && first.startsWith(home + "/")) {
            first = "~" + first.substring(home.length);
        }
        return files.length > 1 ? qsTr("%1 and %n more", "", files.length - 1).arg(first) : first;
    }

    // Back on the clipboard, and first in the history.
    function take(item: var): void {
        if (item.uuid.length === 0) {
            Pins.restore(item.key);
        } else if (!History.copy(item.uuid)) {
            history.moveToTop(item.uuid);
        }
    }

    function paste(item: var): void {
        if (!item) {
            return;
        }
        take(item);
        PanelApp.pasteIntoApp(page.terminal);
    }

    function copyOnly(item: var): void {
        take(item);
        PanelApp.shown = false;
    }

    // Removing the newest item takes it off the clipboard, where the one
    // before it takes its place. That one goes there first: Klipper would
    // put it there too, but late and not if it is large, and with nothing
    // there it would bring the newest back.
    function remove(item: var): void {
        if (Pins.isPinned(item.key)) {
            Pins.unpin(item.key);
        }
        if (item.uuid.length > 0) {
            if (item.text.length > 0) {
                History.forgetSelection(item.text);
            }
            if (history.count > 1 && uuidAt(0) === item.uuid) {
                History.copy(uuidAt(1));
            }
            history.remove(item.uuid);
        }
        rebuild();
        takeKeyboard();
    }

    function uuidAt(row: int): string {
        return String(history.data(history.index(row, 0), uuidRole));
    }

    function togglePin(item: var): void {
        if (Pins.isPinned(item.key)) {
            Pins.unpin(item.key);
        } else {
            Pins.pin(item.kind, item.text, item.image, item.time, item.source);
        }
    }

    Klipper.HistoryModel {
        id: history
    }

    Connections {
        target: history
        function onRowsInserted() {
            page.rebuild();
            if (page.visible) {
                late.restart();
            }
            // Not from inside the model's own insertion.
            Qt.callLater(page.afterCopy);
        }
        function onRowsRemoved() {
            page.rebuild();
            History.tidy();
        }
        function onRowsMoved() { page.rebuild(); }
        function onModelReset() {
            page.rebuild();
            History.tidy();
        }
        function onDataChanged() { page.rebuild(); }
    }

    // Klipper says when the picture of something copied as only a picture is
    // on disk, but not when it came with text, as from Firefox.
    Timer {
        id: late
        interval: 500
        onTriggered: page.rebuild()
    }

    // Item by item, because Klipper's own clearHistory() asks first in a
    // dialog of its own, which takes the keyboard from this panel and closes
    // it, and which the lock screen would hide until sign-in.
    function emptyHistory(): void {
        for (let i = history.count - 1; i >= 0; i--) {
            history.remove(uuidAt(i));
        }
    }

    function afterCopy(): void {
        History.readChoice();
        keepOnlyNewest();
    }

    function keepOnlyNewest(): void {
        if (History.on) {
            return;
        }
        for (let i = history.count - 1; i > 0; i--) {
            history.remove(uuidAt(i));
        }
    }

    // "Clear all", as on Windows: everything copied goes at once, what is
    // on the clipboard now included, and pinned items stay.
    function clearAll(): void {
        emptyHistory();
        PanelApp.clearClipboard();
    }

    // The history goes first: Klipper puts its newest item back on the
    // clipboard when the clipboard empties.
    Connections {
        target: PanelApp
        function onClearRequested() {
            page.emptyHistory();
            Pins.clear();
            PanelApp.clearClipboard();
        }
        function onClearHistoryRequested() { page.clearAll(); }
    }

    Connections {
        target: History
        function onOnChanged() {
            page.keepOnlyNewest();
            if (page.visible) {
                page.takeKeyboard();
            }
        }
    }

    Connections {
        target: Pins
        function onChanged() { page.rebuild(); }
    }

    Timer {
        interval: 30000
        repeat: true
        running: page.visible
        onTriggered: page.now = Date.now()
    }

    onVisibleChanged: {
        if (visible) {
            now = Date.now();
        }
    }

    Component.onCompleted: {
        rebuild();
        keepOnlyNewest();
        // What the last session left.
        History.tidy();
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 4
            Layout.rightMargin: 4
            Layout.topMargin: 2
            Layout.bottomMargin: 2

            UI.Label {
                Layout.fillWidth: true
                text: qsTr("Clipboard history")
                font.weight: UI.Style.weightSemiBold
            }

            UI.LinkButton {
                visible: History.on && history.count > 0
                text: qsTr("Clear all")
                size: 12
                onClicked: page.clearAll()
            }
        }

        UI.SearchField {
            id: search
            Layout.fillWidth: true
            implicitHeight: 34
            iconLeading: true
            visible: History.on && page.items.length > 0
            placeholderText: qsTr("Search clipboard history")
            onEscapePressed: PanelApp.shown = false
            onDownPressed: page.moveCursor(1)
            Keys.onUpPressed: page.moveCursor(-1)
            // Enter straight after Win+V pastes the newest, as on Windows.
            Keys.onReturnPressed: page.paste(page.shownItems[Math.max(0, page.cursor)])
            Keys.onEnterPressed: page.paste(page.shownItems[Math.max(0, page.cursor)])
            // Until the arrow keys reach an item, Delete is the text's.
            Keys.onDeletePressed: event => {
                event.accepted = page.cursor >= 0;
                if (event.accepted) {
                    page.remove(page.shownItems[page.cursor]);
                }
            }
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: History.on && page.shownItems.length > 0
            clip: true
            spacing: 10
            model: page.shownItems
            boundsBehavior: Flickable.StopAtBounds
            keyNavigationEnabled: false
            currentIndex: page.cursor
            highlightFollowsCurrentItem: false
            ScrollBar.vertical: UI.ScrollBar {}

            delegate: ClipboardItem {
                required property var modelData
                required property int index
                width: ListView.view.width
                item: modelData
                pinned: Pins.isPinned(modelData.key)
                meta: page.ago(modelData.time) + (modelData.source.length > 0 ? " · " + modelData.source : "")
                shownText: modelData.kind === "url" ? page.pathText(modelData.text) : modelData.text
                thumb: modelData.kind === "url" ? page.fileThumb(modelData.text) || modelData.image : modelData.kind === "image" ? modelData.image : ""
                current: page.cursor === index
                onPasteRequested: page.paste(modelData)
                onPinToggled: page.togglePin(modelData)
                onCopyRequested: page.copyOnly(modelData)
                onRemoveRequested: page.remove(modelData)
            }
        }

        Item {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: History.on && page.items.length > 0 && page.shownItems.length === 0

            UI.Label {
                anchors.centerIn: parent
                width: parent.width - 32
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                color: UI.Style.inkMuted
                text: qsTr("No results for ‘%1’").arg(search.text.trim())
            }
        }

        // Nothing copied yet, or the history is off: say why the list is
        // empty and what fills it.
        ColumnLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            visible: !History.on || page.items.length === 0
            spacing: 6

            Item { Layout.fillHeight: true }

            UI.Icon {
                Layout.alignment: Qt.AlignHCenter
                name: "paste"
                size: 32
                color: UI.Style.iconMuted
            }
            UI.Label {
                Layout.fillWidth: true
                Layout.topMargin: 6
                horizontalAlignment: Text.AlignHCenter
                text: History.on ? qsTr("Nothing copied yet") : qsTr("Clipboard history is off")
                font.weight: UI.Style.weightSemiBold
            }
            UI.Label {
                Layout.fillWidth: true
                horizontalAlignment: Text.AlignHCenter
                wrapMode: Text.Wrap
                size: 12
                color: UI.Style.inkMuted
                text: History.on ? qsTr("Text, pictures and file paths you copy will show up here.")
                    : qsTr("Turn it on to keep what you copy and paste it again later.")
            }
            UI.Button {
                id: turnOn
                Layout.alignment: Qt.AlignHCenter
                Layout.topMargin: 10
                visible: !History.on
                kind: "primary"
                text: qsTr("Turn on")
                onClicked: History.on = true
                Keys.onReturnPressed: clicked()
                Keys.onEnterPressed: clicked()
            }

            Item { Layout.fillHeight: true }
        }

        UI.Label {
            Layout.fillWidth: true
            Layout.leftMargin: 4
            Layout.rightMargin: 4
            visible: History.on
            wrapMode: Text.Wrap
            size: 11
            color: UI.Style.inkPlaceholder
            text: page.pastes
                ? qsTr("History stays on this computer and is cleared when you restart, except pinned items.")
                : qsTr("Click an item to copy it, then press Ctrl+V. History is cleared when you restart, except pinned items.")
        }
    }
}
