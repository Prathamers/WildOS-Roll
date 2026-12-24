import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// The folder pane (MailMicrosoft.dc, 236px): Favourites, any saved
// searches, then each account with its folders and "Create new folder".
Item {
    id: pane

    signal addAccount()
    signal createFolder(string accountId)
    // `from` is the row when the menu was asked for with the keyboard, so
    // it opens beside the row and not wherever the pointer was left.
    signal folderMenu(string accountId, string fullName, string name, string role, var from)
    signal crossAccount()

    // An account being dragged to another place among the accounts, and
    // the account it would land beside. Nothing here uses Drag or DropArea,
    // so it can't be mistaken for a message on its way to a folder.
    property string dragAccount: ""
    property string dragName: ""
    property string dropAccount: ""
    property bool dropBelow: false
    property point dragPoint
    property real dragListY: 0

    function moveAccountBy(accountId, step) {
        const to = MailEngine.accountIndex(accountId) + step;
        if (to < 0 || to >= MailEngine.accounts.length) {
            return;
        }
        MailEngine.moveAccount(accountId, to);
        list.currentIndex = MailEngine.folders.headerRow(accountId);
    }

    // The dragged account takes the place of the one under the pointer.
    function dragOver(listY) {
        const from = MailEngine.accountIndex(dragAccount);
        let to = MailEngine.accounts.length - 1;
        if (listY < 0) {
            to = 0;
        } else {
            const under = list.itemAt(list.width / 2, list.contentY + listY);
            if (under) {
                to = under.accountId.length > 0 ? MailEngine.accountIndex(under.accountId) : 0;
            }
        }
        if (from < 0 || to < 0 || to === from) {
            dropAccount = "";
            return;
        }
        dropAccount = MailEngine.accounts[to].id;
        dropBelow = to > from;
    }

    function endDrag(commit) {
        const moved = dragAccount;
        const beside = dropAccount;
        dragAccount = "";
        dropAccount = "";
        if (commit && beside.length > 0) {
            MailEngine.moveAccount(moved, MailEngine.accountIndex(beside));
            list.currentIndex = MailEngine.folders.headerRow(moved);
        }
    }

    Shortcut {
        sequence: "Esc"
        enabled: pane.dragAccount.length > 0
        onActivated: pane.endDrag(false)
    }

    // Holding the account near the top or bottom edge scrolls the list.
    Timer {
        interval: 16
        repeat: true
        running: pane.dragAccount.length > 0 && (pane.dragListY < 28 || pane.dragListY > list.height - 28)
        onTriggered: {
            const top = list.originY;
            const bottom = Math.max(top, top + list.contentHeight - list.height);
            list.contentY = Math.max(top, Math.min(bottom, list.contentY + (pane.dragListY < 28 ? -8 : 8)));
            pane.dragOver(pane.dragListY);
        }
    }

    function iconFor(role) {
        switch (role) {
        case "inbox": return "inbox";
        case "sent": return "sent";
        case "drafts": return "drafts";
        case "archive": return "archive";
        case "trash": return "trash";
        case "junk": return "junk";
        case "outbox": return "outbox";
        }
        return "folder";
    }
    function searchIcon(ready) {
        return ready === "unread" ? "mail" : ready === "flagged" ? "flag" : ready === "attachments" ? "paperclip" : "search";
    }
    function moveSearchBy(id, step) {
        const at = searches.indexOf(id);
        const row = list.currentIndex;
        MailEngine.moveSavedSearch(id, at + step);
        list.currentIndex = row + searches.indexOf(id) - at;
    }

    SavedSearches {
        id: searches
    }
    Component.onCompleted: MailEngine.countSavedSearches()

    ColumnLayout {
        anchors.fill: parent
        anchors.topMargin: 6
        spacing: 0

        ListView {
            id: list
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            model: MailEngine.folders
            boundsBehavior: Flickable.StopAtBounds
            // Rows scrolled out of sight are let go, and the row being
            // dragged holds the pointer, so it has to outlive the scrolling.
            cacheBuffer: pane.dragAccount.length > 0 ? 20000 : 320
            activeFocusOnTab: true
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Folders")
            QQC.ScrollBar.vertical: UI.ScrollBar {}

            // An account opening shows its folders fading in under it while
            // the rows below make room; closing, the rows below close up.
            add: Transition {
                NumberAnimation { property: "opacity"; from: 0; to: 1; duration: UI.Style.motionFast; easing: UI.Style.easeOut }
            }
            displaced: Transition {
                NumberAnimation { property: "y"; duration: UI.Style.motionFast; easing: UI.Style.easeOut }
            }

            Keys.onPressed: function (event) {
                const item = list.currentItem;
                if (!item) {
                    return;
                }
                const account = item.account;
                const alt = (event.modifiers & Qt.AltModifier) !== 0;
                if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Space) {
                    item.activate();
                } else if (event.key === Qt.Key_Menu || (event.key === Qt.Key_F10 && (event.modifiers & Qt.ShiftModifier))) {
                    item.openMenu(item);
                } else if (account && alt && event.key === Qt.Key_Up) {
                    pane.moveAccountBy(item.accountId, -1);
                } else if (account && alt && event.key === Qt.Key_Down) {
                    pane.moveAccountBy(item.accountId, 1);
                } else if (item.kind === "search" && alt && event.key === Qt.Key_Up) {
                    pane.moveSearchBy(item.fullName, -1);
                } else if (item.kind === "search" && alt && event.key === Qt.Key_Down) {
                    pane.moveSearchBy(item.fullName, 1);
                } else if (item.kind === "header" && ((event.key === Qt.Key_Left && item.expanded) || (event.key === Qt.Key_Right && !item.expanded))) {
                    item.activate();
                } else if (item.hasFolders && ((event.key === Qt.Key_Left && item.expanded) || (event.key === Qt.Key_Right && !item.expanded))) {
                    MailEngine.toggleFolder(item.accountId, item.fullName);
                } else {
                    return;
                }
                event.accepted = true;
            }

            delegate: Item {
                id: row

                required property int index
                required property string kind
                required property string accountId
                required property string fullName
                required property string name
                required property string folderRole
                required property int depth
                required property int count
                required property bool expanded
                required property bool hasFolders

                // The heading over the saved searches isn't an account.
                readonly property bool account: kind === "header" && accountId.length > 0 && accountId !== ":searches"
                readonly property bool opens: kind === "folder" || kind === "search"
                readonly property bool current: kind === "search" ? MailEngine.savedSearch === fullName
                    : kind === "folder" && !MailEngine.searching
                    && (accountId === "" ? MailEngine.folderAccount === "" && MailEngine.folderRole === fullName
                                         : MailEngine.folderAccount === accountId && MailEngine.folderName === fullName)

                readonly property bool movable: account && MailEngine.accounts.length > 1
                readonly property bool lastOfAccount: kind === "create" || (kind === "header" && !expanded)

                function activate() {
                    if (kind === "header") {
                        MailEngine.toggleExpanded(accountId);
                    } else if (kind === "create") {
                        pane.createFolder(accountId);
                    } else if (kind === "search") {
                        MailEngine.openSavedSearch(fullName);
                    } else {
                        MailEngine.openFolder(accountId, fullName);
                    }
                }
                function openMenu(from) {
                    if (kind === "folder" && accountId.length > 0 && folderRole !== "outbox") {
                        pane.folderMenu(accountId, fullName, name, folderRole, from);
                    } else if (kind === "search") {
                        searches.openMenu(fullName, from);
                    } else if (kind === "header" && accountId.length > 0 && !account) {
                        searches.openReadyMenu(from);
                    } else if (movable) {
                        accountMenu.accountId = accountId;
                        if (from) {
                            accountMenu.popup(from, 16, from.height);
                        } else {
                            accountMenu.popup();
                        }
                    }
                }

                width: list.width
                height: kind === "header" ? 36 : kind === "create" ? 30 : 32
                Accessible.role: kind === "create" ? Accessible.Button : Accessible.ListItem
                Accessible.name: opens && count > 0 ? qsTr("%1, %2").arg(name).arg(count) : name
                Accessible.selected: current

                Component.onDestruction: {
                    if (mouse.dragged && pane.dragAccount === accountId) {
                        pane.endDrag(false);
                    }
                }

                Rectangle {
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    anchors.topMargin: row.kind === "header" ? 4 : 0
                    radius: UI.Style.radiusXs
                    visible: row.opens
                    // The folder open carries the accent with a pill, as
                    // Fluent's navigation does; hover stays neutral and
                    // fainter. It fades in and clears at once, so moving
                    // along the list never lights two rows. It comes before
                    // the colour so it sees the change in hover first.
                    Behavior on color {
                        enabled: mouse.containsMouse && !row.current
                        ColorAnimation { duration: UI.Style.rowHoverDuration }
                    }
                    readonly property color hoverFill: UI.Style.contrast ? UI.Style.surfaceHover : UI.Style.layer(0.05, false, 0.04)
                    color: drop.containsDrag || row.current ? UI.Style.accentAlpha(0.20, 0.12) : mouse.containsMouse ? hoverFill : Qt.alpha(hoverFill, 0)
                    border.width: drop.containsDrag ? 1 : 0
                    border.color: UI.Style.accent

                    Rectangle {
                        visible: row.current
                        x: 0
                        anchors.verticalCenter: parent.verticalCenter
                        width: 3
                        height: 16
                        radius: 1.5
                        color: UI.Style.accent
                    }
                }

                // A closed account opens when a message is held over it, so
                // it can be dropped in one of its folders.
                DropArea {
                    anchors.fill: parent
                    enabled: row.kind === "header" && !row.expanded
                    keys: ["wildos-mail-messages"]
                    Timer {
                        interval: 700
                        running: parent.containsDrag
                        onTriggered: MailEngine.toggleExpanded(row.accountId)
                    }
                }

                // Messages dragged from the list move here (MessageRowItem).
                DropArea {
                    id: drop
                    anchors.fill: parent
                    enabled: row.kind === "folder" && row.accountId.length > 0 && row.folderRole !== "outbox"
                    keys: ["wildos-mail-messages"]
                    // Held over a closed folder, it opens, as an account does.
                    Timer {
                        interval: 700
                        running: drop.containsDrag && row.hasFolders && !row.expanded
                        onTriggered: MailEngine.toggleFolder(row.accountId, row.fullName)
                    }
                    onDropped: function (event) {
                        const keys = event.source.keys || [];
                        const here = keys.filter(k => k.split("\x1f")[0] === row.accountId);
                        if (here.length < keys.length) {
                            pane.crossAccount();
                        }
                        if (here.length === 0) {
                            return;
                        }
                        if (row.folderRole === "trash") {
                            MailEngine.removeKeys(here);
                        } else if (row.folderRole === "junk") {
                            MailEngine.junkKeys(here);
                        } else {
                            MailEngine.moveKeys(here, row.fullName);
                        }
                        event.accept();
                    }
                }

                Item {
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    anchors.topMargin: row.kind === "header" ? 4 : 0
                    visible: list.activeFocus && row.ListView.isCurrentItem

                    // Drawn inside the row: the rows touch, and the list
                    // clips at its edges.
                    UI.FocusRing {
                        anchors.margins: 0
                        targetRadius: UI.Style.radiusXs - 4
                    }
                }

                // Where a dragged account would land.
                Rectangle {
                    visible: pane.dropAccount.length > 0 && pane.dropAccount === row.accountId
                        && (pane.dropBelow ? row.lastOfAccount : row.kind === "header")
                    x: 10
                    y: pane.dropBelow ? parent.height - 2 : 1
                    width: parent.width - 20
                    height: 2
                    radius: 1
                    color: UI.Style.accent
                }

                MouseArea {
                    id: mouse
                    anchors.fill: parent
                    hoverEnabled: true
                    cursorShape: pane.dragAccount.length > 0 ? Qt.DragMoveCursor : Qt.PointingHandCursor
                    acceptedButtons: Qt.LeftButton | Qt.RightButton
                    // Without this the list takes the pointer to scroll, and
                    // an account can't be dragged.
                    preventStealing: row.movable
                    property point pressedAt
                    property bool dragged: false
                    onPressed: function (event) {
                        pressedAt = Qt.point(event.x, event.y);
                        dragged = false;
                    }
                    onPositionChanged: function (event) {
                        if (!row.movable || !(pressedButtons & Qt.LeftButton)) {
                            return;
                        }
                        if (!dragged) {
                            if (Math.abs(event.x - pressedAt.x) + Math.abs(event.y - pressedAt.y) <= 10) {
                                return;
                            }
                            dragged = true;
                            pane.dragName = row.name;
                            pane.dragAccount = row.accountId;
                        }
                        if (pane.dragAccount !== row.accountId) {
                            return;
                        }
                        pane.dragPoint = mouse.mapToItem(pane, event.x, event.y);
                        pane.dragListY = mouse.mapToItem(list, event.x, event.y).y;
                        pane.dragOver(pane.dragListY);
                    }
                    onReleased: {
                        if (dragged && pane.dragAccount === row.accountId) {
                            pane.endDrag(true);
                        }
                    }
                    onCanceled: {
                        if (dragged && pane.dragAccount === row.accountId) {
                            pane.endDrag(false);
                        }
                    }
                    onClicked: function (event) {
                        if (dragged) {
                            return;
                        }
                        list.currentIndex = row.index;
                        if (event.button === Qt.RightButton) {
                            row.openMenu(null);
                        } else {
                            row.activate();
                        }
                    }
                }

                // Account or Favourites heading.
                RowLayout {
                    visible: row.kind === "header"
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 16
                    anchors.topMargin: 4
                    spacing: 8
                    opacity: pane.dragAccount.length > 0 && pane.dragAccount === row.accountId ? 0.4 : 1

                    MailIcon {
                        name: "chevron-right"
                        size: 13
                        color: UI.Style.inkMuted
                        rotation: row.expanded ? 90 : 0
                        Behavior on rotation {
                            NumberAnimation { duration: UI.Style.motionFast; easing: UI.Style.easeOut }
                        }
                    }
                    UI.Label {
                        Layout.fillWidth: true
                        text: row.name
                        size: 13
                        font.weight: UI.Style.weightSemiBold
                        elide: Text.ElideRight
                    }
                }

                RowLayout {
                    visible: row.opens
                    anchors.fill: parent
                    anchors.leftMargin: 16 + 18 + Math.max(0, row.depth - 1) * 14
                    anchors.rightMargin: 16
                    spacing: 10

                    MailIcon {
                        name: row.kind === "search" ? pane.searchIcon(row.folderRole) : pane.iconFor(row.folderRole)
                        size: 16
                        color: row.current ? UI.Style.iconInk : UI.Style.iconMuted
                    }
                    UI.Label {
                        Layout.fillWidth: true
                        text: row.name
                        size: 13
                        font.weight: row.current ? UI.Style.weightSemiBold : UI.Style.weightRegular
                        elide: Text.ElideRight
                    }
                    // Unread counts in the accent, as Outlook shows them;
                    // Drafts and the Outbox count what is in them, in grey.
                    UI.Label {
                        visible: row.count > 0
                        text: row.count
                        size: 12
                        font.weight: UI.Style.weightSemiBold
                        color: row.folderRole === "drafts" || row.folderRole === "outbox" ? UI.Style.inkMuted : UI.Style.accentText
                    }
                }

                // Opens and closes a folder with others in it, without going
                // to it. Over the row's own mouse area.
                Item {
                    visible: row.hasFolders
                    x: 12 + Math.max(0, row.depth - 1) * 14
                    width: 20
                    height: parent.height

                    MailIcon {
                        anchors.centerIn: parent
                        name: "chevron-right"
                        size: 12
                        color: arrow.containsMouse ? UI.Style.iconInk : UI.Style.inkMuted
                        rotation: row.expanded ? 90 : 0
                        Behavior on rotation {
                            NumberAnimation { duration: UI.Style.motionFast; easing: UI.Style.easeOut }
                        }
                    }
                    MouseArea {
                        id: arrow
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: MailEngine.toggleFolder(row.accountId, row.fullName)
                    }
                }

                UI.Label {
                    visible: row.kind === "create"
                    anchors.verticalCenter: parent.verticalCenter
                    x: 44
                    text: row.name
                    size: 13
                    color: mouse.containsMouse ? UI.Style.accentHover : UI.Style.accent
                }
            }

            footer: Item {
                width: list.width
                height: 38

                MouseArea {
                    id: addMouse
                    anchors.fill: parent
                    anchors.leftMargin: 6
                    anchors.rightMargin: 6
                    hoverEnabled: true
                    cursorShape: Qt.PointingHandCursor
                    onClicked: pane.addAccount()
                }

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    spacing: 8

                    MailIcon {
                        name: "plus"
                        size: 15
                        color: UI.Style.accent
                    }
                    UI.Label {
                        text: qsTr("Add account")
                        size: 13
                        color: addMouse.containsMouse ? UI.Style.accentHover : UI.Style.accent
                    }
                    Item {
                        Layout.fillWidth: true
                    }
                }
            }
        }

        // Whether the mail is up to date, as Outlook's status bar says it:
        // working offline, an account that can't be reached, or when the
        // servers were last heard from. It sits in the same card as Tasks'
        // sync note, on one line, its foot level with the message list's.
        // Clicking it checks now, as the ribbon's Sync does. Working
        // offline there is nothing to check, so it says so and a click goes
        // back online, as the Work online button in the bar above does;
        // offline without a choice (no network) it is only a note.
        SyncNote {
            id: freshness
            Layout.fillWidth: true
            Layout.leftMargin: 10
            Layout.rightMargin: 10
            Layout.topMargin: 8
            visible: title.length > 0
            property date now: new Date()
            readonly property bool offlineByChoice: WorkOffline.active
            readonly property bool offline: offlineByChoice || !MailEngine.online
            readonly property var unreachable: MailEngine.problems.filter(p => p.kind === "unreachable")
            readonly property bool failing: !offline && unreachable.length > 0 && !MailEngine.syncing
            iconName: offline || failing ? "offline" : "sync"
            iconColor: failing ? UI.Style.danger : UI.Style.iconInk
            titleColor: failing ? UI.Style.danger : hovered ? UI.Style.ink : UI.Style.inkMuted
            strong: false
            clickable: offlineByChoice || !offline
            tip: offlineByChoice ? qsTr("Work online") : offline ? "" : qsTr("Check for new mail")
            title: {
                if (offlineByChoice) {
                    return qsTr("Working offline");
                }
                if (offline) {
                    return qsTr("Offline");
                }
                if (MailEngine.syncing) {
                    return qsTr("Checking for new mail…");
                }
                if (unreachable.length > 0) {
                    return qsTr("Can't reach %1").arg(unreachable[0].name);
                }
                const last = MailEngine.lastUpdated;
                if (!last || isNaN(last.getTime())) {
                    return "";
                }
                const minutes = Math.floor((now - last) / 60000);
                return minutes < 1 ? qsTr("Updated just now") : qsTr("Updated %n min ago", "", minutes);
            }
            function activate() {
                if (offlineByChoice) {
                    WorkOffline.active = false;
                } else if (!offline) {
                    MailEngine.refresh();
                }
            }
            onClicked: activate()
            Accessible.role: clickable ? Accessible.Button : Accessible.StaticText
            Accessible.name: title
            Accessible.description: tip
            Accessible.onPressAction: activate()

            Timer {
                interval: 30 * 1000
                repeat: true
                running: freshness.visible
                onTriggered: freshness.now = new Date()
            }
            Connections {
                target: MailEngine
                function onLastUpdatedChanged() {
                    freshness.now = new Date();
                }
            }
        }
    }

    // The account's name, following the pointer while it is dragged.
    Rectangle {
        visible: pane.dragAccount.length > 0
        x: Math.max(6, Math.min(pane.width - width - 6, pane.dragPoint.x + 12))
        y: pane.dragPoint.y + 10
        z: 10
        width: Math.min(dragLabel.implicitWidth + 24, pane.width - 12)
        height: 30
        radius: UI.Style.radiusXs
        color: UI.Style.windowOpaque
        border.width: 1
        border.color: UI.Style.borderSubtle

        UI.Label {
            id: dragLabel
            x: 12
            width: parent.width - 24
            anchors.verticalCenter: parent.verticalCenter
            text: pane.dragName
            size: 13
            font.weight: UI.Style.weightSemiBold
            elide: Text.ElideRight
        }
    }

    UI.Menu {
        id: accountMenu
        property string accountId
        entries: {
            const accounts = MailEngine.accounts;
            const at = accounts.findIndex(a => a.id === accountMenu.accountId);
            return [
                { text: qsTr("Move up"), icon: "chevron-up", enabled: at > 0, run: () => pane.moveAccountBy(accountMenu.accountId, -1) },
                { text: qsTr("Move down"), icon: "chevron-down", enabled: at >= 0 && at < accounts.length - 1, run: () => pane.moveAccountBy(accountMenu.accountId, 1) },
                { text: qsTr("Move to top"), enabled: at > 0, run: () => pane.moveAccountBy(accountMenu.accountId, -at) }
            ];
        }
    }
}
