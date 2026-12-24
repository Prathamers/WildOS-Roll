import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI
import "Formats.js" as Formats

// The message list (MailMicrosoft.dc, 392px): the folder's name and the
// filter button over one list, newest first, grouped by day. Focused and
// Other, and conversations, only when they are turned on in Settings.
Rectangle {
    id: pane

    signal contextMenu(string key, real x, real y)
    signal openMessage(string key)
    // A message clicked in the list, which a narrow window opens in place.
    signal picked(string key)
    // Space in the list pages the open message, as in Outlook.
    signal pageReading(bool forward)
    readonly property bool listFocused: list.activeFocus
    // Delete, Shift+Delete, Insert, Backspace, Ctrl+. and Ctrl+, work from
    // anywhere in the window, as in Outlook, unless something is being
    // typed. The window turns them off while it is writing a message.
    property bool keysEnabled: true
    readonly property bool typing: {
        const item = pane.Window.activeFocusItem;
        return !!item && item.cursorPosition !== undefined && !item.readOnly;
    }
    readonly property bool keysReady: keysEnabled && pane.visible && !typing && MailEngine.selection.length > 0
    // The selection last moved with the keyboard, so the current row shows
    // its focus outline; a click hides it again.
    property bool keyboardMoved: false

    // A message being dragged to a folder: the row it started from, whether
    // the selection goes with it, and where the pointer is in the window.
    property string dragKey: ""
    property bool dragSelection: false
    property point dragPoint

    radius: UI.Style.radiusPanel
    color: MailStyle.pane
    border.width: 1
    border.color: UI.Style.borderSubtle
    clip: true

    readonly property bool inSearch: MailEngine.searching
    readonly property var model: MailEngine.messages
    readonly property string categoryFilter: model.filter.startsWith("category:") ? model.filter.slice(9) : ""

    // Each folder keeps its own order, as in Outlook.
    function scopeSort() {
        MailEngine.messages.sortScope = MailEngine.folderAccount + "\x1f" + (MailEngine.folderName || MailEngine.folderRole);
    }
    Connections {
        target: MailEngine
        function onFolderChanged() {
            pane.scopeSort();
        }
    }
    Component.onCompleted: scopeSort()

    readonly property var options: MailEngine.searchOptions
    readonly property string scope: options.scope || "all"
    readonly property string scopeText: scope === "current" ? qsTr("Current folder") : scope === "inbox" ? qsTr("Inbox")
        : scope === "sent" ? qsTr("Sent items") : scope === "drafts" ? qsTr("Drafts") : qsTr("All folders")
    // "2026-11-03" as that day here, not as midnight in UTC.
    function day(text) {
        const p = String(text || "").split("-");
        return p.length === 3 ? new Date(+p[0], +p[1] - 1, +p[2]) : new Date();
    }
    readonly property string dateText: {
        switch (options.date || "") {
        case "week":
            return qsTr("Date: this week");
        case "month":
            return qsTr("Date: this month");
        case "year":
            return qsTr("Date: this year");
        case "custom":
            return qsTr("Date: %1 to %2").arg(Formats.shortDayAndMonth(day(options.dateFrom))).arg(Formats.shortDayAndMonth(day(options.dateTo)));
        }
        return qsTr("Date");
    }

    // step rows down (up when negative); extend keeps the anchor and
    // widens the selection to the new row, as Shift+arrows do.
    function moveSelection(step, extend) {
        const count = list.count;
        if (count === 0) {
            return;
        }
        let i = MailEngine.messages.indexOf(MailEngine.selected);
        i = Math.max(0, Math.min(count - 1, i < 0 ? 0 : i + step));
        const key = MailEngine.messages.keyAt(i);
        if (extend) {
            MailEngine.extendSelect(key);
        } else {
            MailEngine.selected = key;
        }
        pane.keyboardMoved = true;
        list.positionViewAtIndex(i, ListView.Contain);
    }
    // Opens or closes a conversation. Closing one whose message was picked
    // picks the conversation's row instead, which is still there.
    function toggleThread(key) {
        MailEngine.messages.toggleThread(key);
        const picked = MailEngine.selected;
        if (picked.length > 0 && MailEngine.messages.indexOf(picked) < 0) {
            MailEngine.selected = MailEngine.messages.threadHead(picked);
        }
    }
    function moveTo(index, extend) {
        const i = MailEngine.messages.indexOf(MailEngine.selected);
        pane.moveSelection(index - Math.max(0, i), extend);
    }
    // About a screen of rows, for Page Up and Page Down.
    function pageRows() {
        const shown = list.itemAtIndex(Math.max(0, MailEngine.messages.indexOf(MailEngine.selected)));
        return Math.max(1, Math.floor(list.height / (shown ? shown.height : 74)) - 1);
    }

    Shortcut {
        context: Qt.WindowShortcut
        sequence: StandardKey.Delete
        enabled: pane.keysReady
        onActivated: MailEngine.removeKeys(MailEngine.selection)
    }
    Shortcut {
        context: Qt.WindowShortcut
        sequence: "Shift+Del"
        enabled: pane.keysReady
        onActivated: forGood.ask(MailEngine.selection)
    }
    // The window has its own Insert and Backspace for while the list has
    // the keyboard; these cover the rest of the window.
    Shortcut {
        context: Qt.WindowShortcut
        sequence: "Ins"
        enabled: pane.keysReady && !pane.listFocused
        onActivated: {
            const keys = MailEngine.selection;
            const anyUnflagged = keys.some(k => {
                const i = MailEngine.messages.indexOf(k);
                return i >= 0 && !MailEngine.messages.flaggedAt(i);
            });
            MailEngine.setFlaggedKeys(keys, anyUnflagged);
        }
    }
    Shortcut {
        context: Qt.WindowShortcut
        sequence: "Backspace"
        enabled: pane.keysReady && !pane.listFocused
        onActivated: MailEngine.archiveKeys(MailEngine.selection)
    }
    // Outlook's next and previous item, for reading through a folder.
    Shortcut {
        context: Qt.WindowShortcut
        sequence: "Ctrl+."
        enabled: pane.keysEnabled && pane.visible && !pane.typing
        onActivated: pane.moveSelection(1, false)
    }
    Shortcut {
        context: Qt.WindowShortcut
        sequence: "Ctrl+,"
        enabled: pane.keysEnabled && pane.visible && !pane.typing
        onActivated: pane.moveSelection(-1, false)
    }

    UI.Dialog {
        id: forGood
        property var keys: []
        function ask(list) {
            keys = list;
            open();
        }
        title: qsTr("Delete for good?")
        text: qsTr("The selected messages are deleted for good, from your email provider too, and can't be put back.")
        iconName: "warning"
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: forGood.close()
            },
            UI.Button {
                kind: "primary"
                danger: true
                text: qsTr("Delete")
                onClicked: {
                    MailEngine.deleteKeysForGood(forGood.keys);
                    forGood.close();
                }
            }
        ]
    }

    // A change that rebuilds the whole list (a reorder, a big sync) keeps
    // the first message on screen where it was, rather than jumping to the
    // top. A list scrolled to the top stays there, so new mail shows.
    property string keepKey: ""
    property real keepOffset: 0
    Connections {
        target: MailEngine.messages
        function onModelAboutToBeReset() {
            pane.keepKey = "";
            if (list.contentY - list.originY <= 1) {
                return;
            }
            const item = list.itemAt(list.width / 2, list.contentY + 1) || list.itemAt(list.width / 2, list.contentY + 40);
            if (item && item.key !== undefined) {
                pane.keepKey = item.key;
                pane.keepOffset = item.y - list.contentY;
            }
        }
        function onModelReset() {
            if (pane.keepKey.length === 0) {
                return;
            }
            const i = MailEngine.messages.indexOf(pane.keepKey);
            pane.keepKey = "";
            if (i < 0) {
                return;
            }
            list.positionViewAtIndex(i, ListView.Beginning);
            const item = list.itemAtIndex(i);
            if (item) {
                list.contentY = item.y - pane.keepOffset;
            }
        }
    }

    ColumnLayout {
        anchors.fill: parent
        spacing: 0

        RowLayout {
            Layout.fillWidth: true
            Layout.preferredHeight: 44
            Layout.leftMargin: 16
            Layout.rightMargin: 10
            spacing: 8

            FocusedPivot {
                visible: Focused.active
            }
            UI.Label {
                visible: !Focused.active
                text: MailEngine.folderTitle
                size: 16
                font.weight: UI.Style.weightSemiBold
                elide: Text.ElideRight
                Layout.maximumWidth: pane.width - 120
            }
            UI.Spinner {
                visible: MailEngine.loading || (pane.inSearch && MailEngine.searchBusy)
                size: 14
            }
            Item {
                Layout.fillWidth: true
            }
            CommandButton {
                visible: !pane.inSearch
                iconOnly: true
                iconName: "sort-down"
                tip: qsTr("Sort")
                menu: sortMenu
            }
            CommandButton {
                iconOnly: true
                iconName: "filter"
                tip: qsTr("Filter")
                menu: filterMenu
            }
            CommandButton {
                visible: pane.inSearch
                iconName: "search"
                text: pane.scopeText
                tip: qsTr("Search in")
                menu: searchInMenu
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            implicitHeight: 1
            color: UI.Style.borderSubtle
        }

        // The buttons that narrow the results (MailSearch board), then how
        // many there are and what was searched.
        // One row that scrolls sideways when the list is narrow, rather than
        // wrapping onto a second line and pushing the results down.
        Item {
            visible: pane.inSearch
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 10
            implicitHeight: refiners.height

            Flickable {
                id: refinerStrip
                anchors.fill: parent
                contentWidth: refiners.width
                flickableDirection: Flickable.HorizontalFlick
                boundsBehavior: Flickable.StopAtBounds
                interactive: contentWidth > width
                clip: true

                WheelHandler {
                    enabled: refinerStrip.interactive
                    acceptedDevices: PointerDevice.Mouse | PointerDevice.TouchPad
                    onWheel: event => {
                        // A sideways swipe is rarely quite level, so the
                        // larger direction counts.
                        const fingers = Math.abs(event.pixelDelta.x) > Math.abs(event.pixelDelta.y) ? event.pixelDelta.x : event.pixelDelta.y;
                        refinerStrip.contentX = Math.max(0, Math.min(refinerStrip.contentWidth - refinerStrip.width,
                            refinerStrip.contentX - (fingers || event.angleDelta.y)));
                    }
                }

                Row {
                    id: refiners
                    spacing: 6

                    RefinerButton {
                        id: fromButton
                        text: pane.options.from ? qsTr("From: %1").arg(pane.options.fromName || pane.options.from) : qsTr("From")
                        active: !!pane.options.from
                        chevron: true
                        onClicked: {
                            const entries = [{ text: qsTr("Anyone"), radio: true, checked: !pane.options.from, run: () => MailEngine.setSearchOptions({ from: "", fromName: "" }) }];
                            const senders = MailEngine.searchSenders();
                            if (senders.length > 0) {
                                entries.push({ separator: true });
                            }
                            for (const s of senders) {
                                entries.push({ text: s.name, radio: true, checked: pane.options.from === s.address,
                                               run: () => MailEngine.setSearchOptions({ from: s.address, fromName: s.name }) });
                            }
                            fromMenu.entries = entries;
                            fromMenu.popup(fromButton, 0, fromButton.height + 4);
                        }
                    }
                    RefinerButton {
                        text: pane.dateText
                        active: !!pane.options.date
                        menu: dateMenu
                    }
                    RefinerButton {
                        id: folderButton
                        text: pane.options.folder ? qsTr("Folder: %1").arg(pane.options.folderName) : qsTr("Folder: all")
                        active: !!pane.options.folder
                        chevron: true
                        onClicked: {
                            const entries = [{ text: qsTr("All"), radio: true, checked: !pane.options.folder, run: () => MailEngine.setSearchOptions({ folder: "", folderName: "" }) },
                                             { separator: true }];
                            for (const f of MailEngine.searchFolderChoices()) {
                                entries.push({ text: f.name, radio: true, checked: pane.options.folder === f.key,
                                               run: () => MailEngine.setSearchOptions({ folder: f.key, folderName: f.name }) });
                            }
                            folderMenu.entries = entries;
                            folderMenu.popup(folderButton, 0, folderButton.height + 4);
                        }
                    }
                    RefinerButton {
                        text: qsTr("Has attachments")
                        iconName: "paperclip"
                        active: !!pane.options.attachments
                        onClicked: MailEngine.setSearchOption("attachments", !pane.options.attachments)
                    }
                    RefinerButton {
                        text: qsTr("Unread")
                        active: !!pane.options.unread
                        onClicked: MailEngine.setSearchOption("unread", !pane.options.unread)
                    }
                    RefinerButton {
                        text: qsTr("Flagged")
                        active: !!pane.options.flagged
                        onClicked: MailEngine.setSearchOption("flagged", !pane.options.flagged)
                    }
                }
            }
        }
        RowLayout {
            visible: pane.inSearch
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 12
            Layout.bottomMargin: 2
            spacing: 8

            UI.Label {
                Layout.fillWidth: true
                readonly property int count: MailEngine.messages.count
                // A saved search such as Unread mail has no words to look for.
                text: MailEngine.searchText.length === 0 ? (count === 1 ? qsTr("1 result") : qsTr("%1 results").arg(count))
                    : count === 1 ? qsTr("1 result, searching subjects and message text")
                    : qsTr("%1 results, searching subjects and message text").arg(count)
                size: 13
                color: UI.Style.inkMuted
                wrapMode: Text.WordWrap
            }
            UI.LinkButton {
                visible: !MailEngine.searchIsSaved
                text: qsTr("Save this search")
                onClicked: savedSearches.askSave()
            }
        }

        // Filtering keeps a chip on show, so a filtered list is never
        // mistaken for an empty folder.
        RowLayout {
            visible: MailEngine.messages.filter !== "all"
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 8

            UI.Chip {
                text: pane.categoryFilter.length > 0 ? pane.categoryFilter
                    : MailEngine.messages.filter === "unread" ? qsTr("Unread") : MailEngine.messages.filter === "flagged" ? qsTr("Flagged") : qsTr("Has attachments")
            }
            UI.LinkButton {
                text: qsTr("Show all")
                onClicked: MailEngine.messages.filter = "all"
            }
            Item {
                Layout.fillWidth: true
            }
        }

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 2
            clip: true
            model: MailEngine.messages
            boundsBehavior: Flickable.StopAtBounds
            keyNavigationEnabled: false
            activeFocusOnTab: true
            reuseItems: true
            // Rows a screen and a half either side are made ahead, so a fast
            // scroll finds them ready and the list's height settles sooner.
            cacheBuffer: Math.max(320, Math.round(height * 1.5))
            QQC.ScrollBar.vertical: UI.ScrollBar {}

            // MailMsMotion.dc: a deleted, archived or moved row goes at once
            // and only then do the rows under it close the gap, on the y
            // axis alone and long enough to read as the row closing up, so
            // nothing overlaps and a burst of deletes retargets the same
            // slide instead of stacking. New mail drops in at the top. With
            // Reduce motion the rows settle without sliding (the tokens are
            // 0). There is no remove transition on purpose: with reused
            // rows, even an instant one left the removed row painted over
            // the list.
            removeDisplaced: Transition {
                NumberAnimation { property: "y"; duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
            }
            add: Transition {
                id: addTransition
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
                NumberAnimation {
                    property: "y"
                    from: addTransition.ViewTransition.destination.y - UI.Style.travelMedium
                    duration: UI.Style.motionNormal
                    easing: UI.Style.easeOut
                }
            }
            addDisplaced: Transition {
                NumberAnimation { property: "y"; duration: UI.Style.motionFast; easing: UI.Style.easeOut }
            }
            // A row that was mid-slide when a reload moved things keeps no
            // half-finished offset.
            displaced: Transition {
                NumberAnimation { property: "y"; duration: UI.Style.motionFast; easing: UI.Style.easeOut }
            }

            Keys.onReturnPressed: if (MailEngine.selected) pane.openMessage(MailEngine.selected)
            Keys.onPressed: function (event) {
                const extend = (event.modifiers & Qt.ShiftModifier) !== 0;
                if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_A) {
                    MailEngine.selectAll();
                } else if (event.key === Qt.Key_Up) {
                    pane.moveSelection(-1, extend);
                } else if (event.key === Qt.Key_Down) {
                    pane.moveSelection(1, extend);
                } else if (event.key === Qt.Key_PageUp) {
                    pane.moveSelection(-pane.pageRows(), extend);
                } else if (event.key === Qt.Key_PageDown) {
                    pane.moveSelection(pane.pageRows(), extend);
                } else if (event.key === Qt.Key_Home) {
                    pane.moveTo(0, extend);
                } else if (event.key === Qt.Key_End) {
                    pane.moveTo(list.count - 1, extend);
                } else if (event.key === Qt.Key_Space) {
                    pane.pageReading(!extend);
                } else if ((event.key === Qt.Key_Right || event.key === Qt.Key_Left) && MailEngine.selected.length > 0
                           && MailEngine.messages.conversations) {
                    // Right opens the conversation, Left closes it from
                    // its row or any message in it, as in Outlook.
                    const key = MailEngine.selected;
                    const head = MailEngine.messages.threadHead(key);
                    const open = MailEngine.messages.threadOpen(key);
                    const many = MailEngine.messages.conversationOf(head).length > 1;
                    if (event.key === Qt.Key_Right ? (!open && many) : open) {
                        pane.toggleThread(head);
                    }
                } else {
                    return;
                }
                event.accepted = true;
            }

            section.property: pane.inSearch ? "" : "section"
            section.criteria: ViewSection.FullString
            section.delegate: Item {
                required property string section
                width: list.width
                // Sorting by subject or size has no groups.
                height: section.length > 0 ? 32 : 0
                visible: height > 0

                UI.Label {
                    anchors.left: parent.left
                    anchors.leftMargin: 16
                    anchors.bottom: parent.bottom
                    anchors.bottomMargin: 4
                    text: parent.section
                    size: 12
                    font.weight: UI.Style.weightSemiBold
                    color: UI.Style.inkMuted
                }
            }

            delegate: MessageRowItem {
                width: list.width
                // A row from the pool may still hold where a transition
                // left it.
                ListView.onReused: {
                    opacity = 1;
                    x = 0;
                }
                showFolder: pane.inSearch && MailEngine.inBinOrJunk(key)
                highlight: pane.inSearch ? MailEngine.searchText : ""
                listActive: list.activeFocus
                keyboardFocus: pane.keyboardMoved
                dragged: pane.dragKey.length > 0 && (pane.dragSelection ? isSelected : key === pane.dragKey)
                onThreadToggled: function (key) {
                    pane.toggleThread(key);
                }
                onSelected: function (key) {
                    pane.keyboardMoved = false;
                    MailEngine.selected = key;
                    list.forceActiveFocus();
                    pane.picked(key);
                }
                onDragStarted: function (key) {
                    pane.dragSelection = isSelected;
                    pane.dragKey = key;
                }
                onDragMoved: function (x, y) {
                    pane.dragPoint = mapToItem(dragGhost.parent, x, y);
                }
                onDragEnded: pane.dragKey = ""
                onMenuRequested: function (key, x, y) {
                    pane.contextMenu(key, x, y);
                }
                onOpenRequested: function (key) {
                    pane.openMessage(key);
                }
            }

            footer: Item {
                width: list.width
                height: 8
            }
        }
    }

    // A folder still being read for the first time: the shapes of a few
    // rows, rather than "This folder is empty" flashing before the mail.
    Column {
        id: shapes
        anchors.left: parent.left
        anchors.right: parent.right
        y: list.mapToItem(pane, 0, 0).y + 8
        visible: list.count === 0 && MailEngine.rowsPending && !pane.inSearch
        spacing: 0

        SequentialAnimation on opacity {
            // By name: "parent" in here is not this column, and the animation
            // then never stops.
            running: shapes.visible && !UI.Style.reducedMotion
            loops: Animation.Infinite
            NumberAnimation { from: 1; to: 0.55; duration: 700; easing.type: Easing.InOutSine }
            NumberAnimation { from: 0.55; to: 1; duration: 700; easing.type: Easing.InOutSine }
        }

        Repeater {
            model: 7
            delegate: Item {
                required property int index
                width: parent.width
                height: 74

                Rectangle {
                    x: 20
                    y: 8
                    width: 32
                    height: 32
                    radius: 16
                    color: UI.Style.surfaceTile
                }
                Column {
                    x: 63
                    y: 12
                    spacing: 9
                    Rectangle {
                        width: Math.min(140, pane.width * 0.35)
                        height: 10
                        radius: 5
                        color: UI.Style.surfaceTile
                    }
                    Rectangle {
                        width: Math.min(220, pane.width - 100) * (index % 2 ? 0.8 : 1)
                        height: 10
                        radius: 5
                        color: UI.Style.surfaceTile
                    }
                    Rectangle {
                        width: Math.min(260, pane.width - 100) * (index % 3 ? 0.9 : 0.7)
                        height: 10
                        radius: 5
                        color: UI.Style.surfaceTile
                    }
                }
            }
        }
    }

    // Nothing in the folder (MailMsStates.dc). It fades in, so a quick
    // reload never flashes it.
    ColumnLayout {
        anchors.centerIn: parent
        anchors.verticalCenterOffset: 20
        visible: opacity > 0
        opacity: list.count === 0 && !MailEngine.loading && !MailEngine.rowsPending && MailEngine.hasAccounts ? 1 : 0
        Behavior on opacity {
            NumberAnimation { duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
        }
        width: pane.width - 64
        spacing: 8

        Image {
            Layout.alignment: Qt.AlignHCenter
            visible: !pane.inSearch && MailEngine.messages.filter === "all"
            source: "qrc:/qt/qml/WildOS/Mail/data/caught-up.svg"
            sourceSize: Qt.size(120, 96)
        }
        UI.Label {
            Layout.alignment: Qt.AlignHCenter
            text: pane.inSearch && MailEngine.searchText.length > 0 ? qsTr("Nothing found") : pane.inSearch || MailEngine.messages.filter !== "all" ? qsTr("Nothing here") : MailEngine.folderRole === "inbox" ? qsTr("You're all caught up") : qsTr("This folder is empty")
            size: 15
            font.weight: UI.Style.weightSemiBold
        }
        UI.Label {
            Layout.fillWidth: true
            horizontalAlignment: Text.AlignHCenter
            wrapMode: Text.WordWrap
            text: pane.inSearch ? (MailEngine.searchText.length > 0 ? qsTr("Try another word, or part of a name or address.") : "") : MailEngine.folderRole === "inbox" && MailEngine.messages.filter === "all" ? qsTr("No new mail. Enjoy the quiet.") : ""
            visible: text.length > 0
            size: 13
            color: UI.Style.inkMuted
        }
    }

    SavedSearches {
        id: savedSearches
    }

    UI.Menu {
        id: searchInMenu
        entries: [
            { header: qsTr("Search in") },
            { text: qsTr("All folders"), radio: true, checked: pane.scope === "all", run: () => MailEngine.setSearchOption("scope", "all") },
            { text: qsTr("Current folder"), radio: true, checked: pane.scope === "current", run: () => MailEngine.setSearchOption("scope", "current") },
            { text: qsTr("Inbox"), radio: true, checked: pane.scope === "inbox", run: () => MailEngine.setSearchOption("scope", "inbox") },
            { text: qsTr("Sent items"), radio: true, checked: pane.scope === "sent", run: () => MailEngine.setSearchOption("scope", "sent") },
            { separator: true },
            { text: qsTr("Include Deleted items and Junk"), checked: !!pane.options.includeDeleted,
              run: () => MailEngine.setSearchOption("includeDeleted", !pane.options.includeDeleted) },
            { text: qsTr("Also search the server"), checked: !!pane.options.server,
              run: () => MailEngine.setSearchOption("server", !pane.options.server) }
        ]
    }
    UI.Menu {
        id: fromMenu
    }
    UI.Menu {
        id: folderMenu
    }
    UI.Menu {
        id: dateMenu
        entries: [
            { text: qsTr("Any time"), radio: true, checked: !pane.options.date, run: () => MailEngine.setSearchOptions({ date: "", dateFrom: "", dateTo: "" }) },
            { text: qsTr("This week"), radio: true, checked: pane.options.date === "week", run: () => MailEngine.setSearchOption("date", "week") },
            { text: qsTr("This month"), radio: true, checked: pane.options.date === "month", run: () => MailEngine.setSearchOption("date", "month") },
            { text: qsTr("This year"), radio: true, checked: pane.options.date === "year", run: () => MailEngine.setSearchOption("date", "year") },
            { separator: true },
            { text: qsTr("Custom\u2026"), radio: true, checked: pane.options.date === "custom", run: () => dateRange.ask() }
        ]
    }

    // Custom dates: the first day clicked starts the range and the next
    // one ends it, as in Calendar's small month.
    UI.Dialog {
        id: dateRange
        title: qsTr("Choose dates")

        property date first: new Date()
        property date last: new Date()
        property bool picking: false

        function ask() {
            const today = new Date();
            first = pane.options.dateFrom ? pane.day(pane.options.dateFrom) : new Date(today.getFullYear(), today.getMonth(), today.getDate());
            last = pane.options.dateTo ? pane.day(pane.options.dateTo) : first;
            picking = false;
            rangeMonth.month = new Date(last.getFullYear(), last.getMonth(), 1);
            open();
        }

        MiniMonth {
            id: rangeMonth
            Layout.fillWidth: true
            showBusy: false
            rangeFrom: dateRange.first
            rangeTo: new Date(dateRange.last.getFullYear(), dateRange.last.getMonth(), dateRange.last.getDate() + 1)
            onPicked: function (d) {
                if (!dateRange.picking || d < dateRange.first) {
                    dateRange.first = d;
                    dateRange.last = d;
                    dateRange.picking = true;
                } else {
                    dateRange.last = d;
                    dateRange.picking = false;
                }
            }
        }
        UI.Label {
            Layout.fillWidth: true
            text: qsTr("%1 to %2").arg(Formats.longDate(dateRange.first)).arg(Formats.longDate(dateRange.last))
            size: 13
            elide: Text.ElideRight
        }

        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: dateRange.close()
            },
            UI.Button {
                kind: "primary"
                text: qsTr("Search")
                onClicked: {
                    const day = d => Qt.formatDate(d, "yyyy-MM-dd");
                    MailEngine.setSearchOptions({ date: "custom", dateFrom: day(dateRange.first), dateTo: day(dateRange.last) });
                    dateRange.close();
                }
            }
        ]
    }

    UI.Menu {
        id: filterMenu
        entries: [
            { text: qsTr("All"), radio: true, checked: MailEngine.messages.filter === "all", run: () => MailEngine.messages.filter = "all" },
            { text: qsTr("Unread"), radio: true, checked: MailEngine.messages.filter === "unread", run: () => MailEngine.messages.filter = "unread" },
            { text: qsTr("Flagged"), radio: true, checked: MailEngine.messages.filter === "flagged", run: () => MailEngine.messages.filter = "flagged" },
            { text: qsTr("Has attachments"), radio: true, checked: MailEngine.messages.filter === "attachments", run: () => MailEngine.messages.filter = "attachments" },
            { text: qsTr("Category"), enabled: MailEngine.messages.categories.length > 0, submenu: MailEngine.messages.categories.map(c => ({
                text: c.name, radio: true, checked: pane.categoryFilter === c.name, run: () => MailEngine.messages.filter = "category:" + c.name
            })) }
        ]
    }

    UI.Menu {
        id: sortMenu
        entries: [
            { header: qsTr("Sort by") },
            { text: qsTr("Date"), radio: true, checked: pane.model.sortBy === "date", run: () => pane.model.sortBy = "date" },
            { text: qsTr("From"), radio: true, checked: pane.model.sortBy === "from", run: () => pane.model.sortBy = "from" },
            { text: qsTr("Subject"), radio: true, checked: pane.model.sortBy === "subject", run: () => pane.model.sortBy = "subject" },
            { text: qsTr("Size"), radio: true, checked: pane.model.sortBy === "size", run: () => pane.model.sortBy = "size" },
            { text: qsTr("Flagged first"), radio: true, checked: pane.model.sortBy === "flagged", run: () => pane.model.sortBy = "flagged" },
            { text: qsTr("Unread first"), radio: true, checked: pane.model.sortBy === "unread", run: () => pane.model.sortBy = "unread" },
            { separator: true },
            { text: qsTr("Newest on top"), radio: true, checked: !pane.model.oldestFirst, run: () => pane.model.oldestFirst = false },
            { text: qsTr("Oldest on top"), radio: true, checked: pane.model.oldestFirst, run: () => pane.model.oldestFirst = true }
        ]
    }

    // What follows the pointer while messages are dragged to a folder, as
    // Outlook's drag card does: drawn over the whole window, since the
    // folders are outside this pane.
    Rectangle {
        id: dragGhost
        parent: QQC.Overlay.overlay
        visible: pane.dragKey.length > 0
        z: 1000
        x: pane.dragPoint.x + 14
        y: pane.dragPoint.y + 10
        width: Math.min(ghostLabel.implicitWidth + 44, 320)
        height: 34
        radius: UI.Style.radiusXs
        color: UI.Style.glassMenu
        border.width: 1
        border.color: UI.Style.borderSubtle

        UI.BoxShadow {
            z: -1
            anchors.fill: parent
            radius: parent.radius
            color: UI.Style.shadowFlyout
            blurMax: 16
            verticalOffset: 4
        }
        MailIcon {
            x: 12
            anchors.verticalCenter: parent.verticalCenter
            name: "mail"
            size: 14
            color: UI.Style.iconMuted
        }
        UI.Label {
            id: ghostLabel
            x: 32
            width: parent.width - 44
            anchors.verticalCenter: parent.verticalCenter
            readonly property int count: pane.dragSelection ? MailEngine.selection.length : 1
            text: count > 1 ? qsTr("Move %n messages", "", count) : (pane.dragKey.length > 0 ? MailEngine.messageInfo(pane.dragKey).subject || "" : "")
            size: 13
            font.weight: UI.Style.weightSemiBold
            elide: Text.ElideRight
            tipWhenTruncated: false
        }
    }
}
