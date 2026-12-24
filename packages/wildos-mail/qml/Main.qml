import QtCore
import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import QtQuick.Templates as T
import WildOS.Mail
import WildOS.UI as UI
import "Formats.js" as Formats

// Wild OS Mail (MailMicrosoft.dc and the boards after it): the title bar
// with search, the app rail, the ribbon, then folders, messages and the
// reading pane, which turns into the message being written.
UI.AppWindow {
    id: window

    property bool composing: false
    // The message the reply being written answers, to set it aside under
    // when another message is picked.
    property string replyingTo: ""
    // The pane stays shown while it fades out after composing ends, and the
    // reading pane takes its place only then.
    property bool composeShown: false
    // A reply is written inside the reading pane, over the message it
    // answers (Outlook's inline reply); a new message takes the pane's
    // place.
    property bool inlineReply: false
    onComposingChanged: {
        if (composing) {
            showCompose();
        } else if (composeShown) {
            if (inlineReply) {
                inlineOut.restart();
            } else {
                composeOut.restart();
            }
        }
    }
    function showCompose() {
        composeOut.stop();
        inlineOut.stop();
        composeShown = true;
        if (inlineReply) {
            composeIn.stop();
            composeRise.y = 0;
            inlineIn.restart();
            readingPane.revealReply();
        } else {
            inlineIn.stop();
            readingPane.replyGrow = 0;
            composeIn.restart();
        }
    }
    // Picking another message puts a reply written inline away at once,
    // rather than folding it up under the next message.
    function dropInline() {
        inlineIn.stop();
        inlineOut.stop();
        readingPane.replyGrow = 0;
        composeShown = false;
        inlineReply = false;
    }
    Connections {
        target: MailEngine
        function onSelectedChanged() {
            if (window.composing && window.inlineReply && MailEngine.selected !== window.replyingTo) {
                window.setAsideCompose();
            }
        }
    }
    // "Show pictures" on the message being answered shows them in the reply.
    Connections {
        target: readingPane.view
        function onShowPicturesChanged() {
            if (window.composing && window.inlineReply && MailEngine.selected === window.replyingTo) {
                composePane.originalPictures = readingPane.view.showPictures;
            }
        }
    }
    property bool showSettings: false
    // Which tab the rail shows: mail, calendar, people or tasks.
    property string section: "mail"
    readonly property string sectionName: section === "calendar" ? qsTr("Calendar") : section === "people" ? qsTr("People")
        : section === "tasks" ? qsTr("Tasks") : qsTr("Mail")
    // Outlook's narrow layout, so the window fits half a small screen.
    // Under 900px the folder pane folds away behind the ribbon's menu
    // button and opens over the list, and the ribbon keeps only its main
    // commands, the rest under More. When the list and the message no
    // longer fit side by side, one shows at a time: picking a message opens
    // it across the window, and its back arrow returns to the list.
    readonly property bool narrow: width < 900
    property bool foldersOpen: false
    // When the ribbon's commands no longer fit with their names, the less
    // used ones show only their icons, with their names as hover labels, and
    // then all of them do, rather than running off its end as Sync did.
    // Measured rather than set by the window's width, as the names are far
    // longer in some languages.
    readonly property real ribbonRoom: ribbonCard.width - 20 - syncButton.labelledWidth
    readonly property bool ribbonFolded: homeCommands.labelledWidth > ribbonRoom
    readonly property bool ribbonIcons: homeCommands.foldedWidth > ribbonRoom
    property bool readingOpen: false
    onNarrowChanged: foldersOpen = false

    width: 1384
    height: 802
    minimumWidth: 500
    // Tall enough for every step of adding an account without scrolling.
    minimumHeight: 640
    visible: true
    title: sectionName

    // With new mail notifications on while Mail is closed (main.cpp's
    // backgroundWanted), closing only hides the window: Mail stays
    // connected and comes back at once. The message being written stays
    // open, its draft filed on the server now.
    readonly property bool stayWarm: Notifier.enabled && Notifier.background && MailEngine.hasAccounts
    // main.cpp lets the hidden window go after a while, unless something
    // in it is still being written or open in a window of its own.
    function canRelease() {
        return !visible && !composing && popups.length === 0;
    }
    onClosing: function (close) {
        if (composing) {
            composePane.composer.flushDraft();
        }
        if (stayWarm) {
            close.accepted = false;
            window.hide();
        }
    }

    // From main.cpp: Calendar's own launcher, or a reminder's Open.
    function showCalendar(key, day) {
        sectionFromOutside = true;
        section = "calendar";
        sectionFromOutside = false;
        if (key && key.length > 0) {
            whenLoaded(calendarLoader, page => page.showEvent(key, day));
        }
    }
    // From main.cpp: People or Tasks from the command line, or a task's
    // reminder.
    function showSection(name) {
        if (["mail", "calendar", "people", "tasks"].indexOf(name) >= 0) {
            sectionFromOutside = true;
            section = name;
            sectionFromOutside = false;
        }
    }
    property bool preloadPages: false
    Timer {
        interval: 2000
        running: true
        onTriggered: window.preloadPages = true
    }
    // Calendar, People and Tasks are built in the background, so one may
    // still be on its way when it is first asked for something.
    function whenLoaded(loader, run) {
        if (loader.item) {
            run(loader.item);
            return;
        }
        const ready = () => {
            loader.loaded.disconnect(ready);
            run(loader.item);
        };
        loader.loaded.connect(ready);
    }
    // People's and Tasks' accounts are Calendar's.
    function manageAccounts() {
        section = "calendar";
        whenLoaded(calendarLoader, page => page.showAccounts());
    }
    // A message from People's recent email or a flagged-email task.
    function showMessage(key) {
        const parts = key.split("\x1f");
        section = "mail";
        showSettings = false;
        setAsideCompose();
        MailEngine.openFolder(parts[0], parts[1]);
        MailEngine.selected = key;
    }
    // Mail's Google and Microsoft accounts, for Calendar's and People's bar
    // offering their calendars and contacts.
    readonly property var googleAccounts: MailEngine.accounts.filter(a => a.auth === "google" || a.auth === "microsoft")
    // A Microsoft account needs no second sign-in: Mail's covers calendars.
    function addAccountCalendar(email) {
        const account = MailEngine.accounts.find(a => a.email === email);
        if (account && account.auth === "microsoft") {
            MailEngine.addMicrosoftCalendar(account.id);
            return;
        }
        window.calendarSignIn = email;
        GoogleSignIn.startCalendar(email);
    }

    // A mailto: link, from main.cpp.
    function compose(data, inline) {
        section = "mail";
        showSettings = false;
        replyingTo = "";
        const was = inlineReply;
        inlineReply = !!inline;
        if (!composing) {
            composing = true;
        } else if (was !== inlineReply) {
            showCompose();
        }
        composePane.start(data || {});
    }
    // Leaves the message being written for something else to show, its
    // draft filed: a reply waits under the message it answers.
    function setAsideCompose() {
        if (!composing) {
            return;
        }
        const inline = inlineReply;
        if (replyingTo.length > 0) {
            composePane.park(replyingTo);
        } else {
            composePane.close();
        }
        if (inline) {
            dropInline();
        }
    }
    // Picking a message: one answered by a reply set aside brings the
    // reply back; any other leaves the message being written in Drafts.
    function picked(key) {
        if (composing && key !== replyingTo) {
            setAsideCompose();
        } else if (!composing && composePane.resume(key)) {
            replyingTo = key;
            inlineReply = true;
            composing = true;
        }
    }
    function forwardInvitation(file, title) {
        compose({ subject: qsTr("FW: %1").arg(title) });
        composePane.composer.addAttachment(file);
    }
    // Windows made with no parent belong to the JavaScript engine, which
    // deletes any it can no longer reach: a reply window vanished as soon
    // as typing made it collect. Each is held here until it closes.
    property var popups: []
    function keep(w) {
        popups = popups.concat([w]);
        w.closing.connect(() => {
            popups = popups.filter(p => p !== w);
        });
        return w;
    }
    // A reply from an opened message, or the message being written here
    // moved out by Pop out, in a window of its own.
    function composeInWindow(data) {
        const w = keep(composeWindow.createObject(null, { main: window }));
        w.pane.start(data || {});
        return w;
    }
    function popOut() {
        const w = keep(composeWindow.createObject(null, { main: window }));
        w.pane.adopt(composePane);
        composing = false;
        return w;
    }
    function showNotice(text) {
        toast.show(text);
    }
    // The compose window whose message the Sending bar can still stop.
    property var sendingFrom: null
    function sentFromWindow(w, name, seconds) {
        sendingFrom = w;
        sendingBar.show(name, seconds);
    }
    // source is the message answered: the reading pane's, or one unfolded
    // further down its conversation. The reply waits under the row picked
    // in the list.
    function reply(mode, source) {
        const view = source || readingPane.view;
        if (!view.key) {
            return;
        }
        if (!view.answerable()) {
            showNotice(view.error || qsTr("This message is still opening."));
            return;
        }
        const key = MailEngine.selected.length > 0 ? MailEngine.selected : view.key;
        if (mailArea.single) {
            readingOpen = true;
        }
        compose(view.replyData(mode), true);
        replyingTo = key;
    }
    function selectedKey() {
        return MailEngine.selected;
    }
    // Read or unread for everything selected: all read if any is unread.
    function toggleReadSelection() {
        const keys = MailEngine.selection;
        let anyUnread = false;
        for (const k of keys) {
            const i = MailEngine.messages.indexOf(k);
            if (i >= 0 && MailEngine.messages.unreadAt(i)) {
                anyUnread = true;
            }
        }
        MailEngine.setReadKeys(keys, anyUnread);
    }
    function toggleFlagSelection() {
        const keys = MailEngine.selection;
        let anyUnflagged = false;
        for (const k of keys) {
            const i = MailEngine.messages.indexOf(k);
            if (i >= 0 && !MailEngine.messages.flaggedAt(i)) {
                anyUnflagged = true;
            }
        }
        MailEngine.setFlaggedKeys(keys, anyUnflagged);
    }
    function openMessage(key) {
        // A draft opens to be written in, as in Outlook.
        if (MailEngine.isDraft(key) && readingPane.view.key === key && !readingPane.view.loading && readingPane.view.editable()) {
            editDraft();
            return;
        }
        keep(messageWindow.createObject(null, { messageKey: key, main: window }));
    }
    function editDraft() {
        if (!readingPane.view.editable()) {
            showNotice(qsTr("This draft can't be edited until it opens."));
            return;
        }
        if (composing) {
            composePane.close();
        }
        compose(readingPane.view.draftData());
    }
    function openLink(url, text) {
        if (url.startsWith("mailto:")) {
            window.compose({ to: [url.substring(7).split("?")[0]] });
        } else {
            linkConfirm.ask(url, text);
        }
    }
    // The sender in People: a new contact filled in, or the one there is.
    function addContact(name, address) {
        section = "people";
        whenLoaded(peopleLoader, page => page.addPerson(name, address));
    }
    // The account's signature where the cursor is, or Settings to make one.
    function insertSignature() {
        composePane.insertSignature();
    }
    function makeSignature() {
        settingsPage.section = "writing";
        window.showSettings = true;
        toast.show(qsTr("Write your signature here, then add it from the message."));
    }

    function makeKey() {
        settingsPage.section = "accounts";
        window.showSettings = true;
        toast.show(qsTr("Open Encryption under your account to make or add a key."));
    }

    Component {
        id: composeWindow
        ComposeWindow {
            onClosing: destroy()
        }
    }
    Component {
        id: messageWindow
        MessageWindow {
            onClosing: destroy()
        }
    }
    function snoozeUntil(choice) {
        const d = new Date();
        if (choice === "later") {
            d.setHours(d.getHours() + 3);
        } else if (choice === "tomorrow") {
            d.setDate(d.getDate() + 1);
            d.setHours(8, 0, 0, 0);
        } else if (choice === "weekend") {
            d.setDate(d.getDate() + ((6 - d.getDay() + 7) % 7 || 7));
            d.setHours(8, 0, 0, 0);
        } else {
            d.setDate(d.getDate() + ((8 - d.getDay()) % 7 || 7));
            d.setHours(8, 0, 0, 0);
        }
        return d;
    }

    Settings {
        id: prefs
        category: "Window"
        property string readingPane: "right"
        // The tab the person left Mail on, opened again next time unless Mail
        // is started for something else (Calendar's launcher, a mailto: link).
        property string section: "mail"
        // The folder pane and the message list as last dragged.
        property int folderWidth: 236
        property int listWidth: 392
        // The last searches made, newest first, offered under the search box.
        property var recentSearches: []
    }
    readonly property int folderWidth: Math.max(180, Math.min(360, prefs.folderWidth))
    readonly property int listWidth: Math.max(300, Math.min(640, prefs.listWidth))

    // The gap between two panes, dragged to resize the one before it, as
    // Outlook's pane edges are. Nothing shows but the cursor.
    component PaneSplitter: MouseArea {
        required property int current
        property int pressedAt: 0
        property real pressX: 0
        signal moved(int value)
        width: 8
        cursorShape: Qt.SplitHCursor
        preventStealing: true
        onPressed: function (mouse) {
            pressedAt = current;
            pressX = mapToItem(null, mouse.x, 0).x;
        }
        onPositionChanged: function (mouse) {
            if (pressed) {
                moved(pressedAt + Math.round(mapToItem(null, mouse.x, 0).x - pressX));
            }
        }
    }
    // True while a launcher or a reminder picks the tab. That isn't the
    // person leaving Mail there: opening Calendar from its own icon mustn't
    // make Mail's icon open Calendar from then on.
    property bool sectionFromOutside: false
    onSectionChanged: {
        if (!sectionFromOutside) {
            prefs.section = section;
        }
        // A page once made stays made.
        if (section !== "mail") {
            preloadPages = true;
        }
    }

    Connections {
        target: MailEngine
        function onSearchWordsChanged(words) {
            search.suggestionsDismissed = true;
            search.text = words;
            searchTimer.stop();
        }
        function onNotice(text) {
            toast.show(text);
        }
        function onUndoable(text) {
            toast.hide();
            undoBar.show(text);
        }
    }
    Connections {
        target: MicrosoftSignIn
        function onSignedIn(address, refreshToken) {
            if (signInDialog.microsoftAccount.length > 0) {
                MailEngine.signInAgain(signInDialog.microsoftAccount, refreshToken);
                signInDialog.microsoftAccount = "";
            }
        }
        function onFailed(message) {
            if (signInDialog.microsoftAccount.length > 0) {
                toast.show(message);
                signInDialog.microsoftAccount = "";
            }
        }
    }
    // The address Calendar's bar is signing in, between asking Google and
    // its answer.
    property string calendarSignIn: ""
    Connections {
        target: GoogleSignIn
        function onSignedIn(address, refreshToken) {
            if (window.calendarSignIn.length > 0) {
                CalendarEngine.addGoogleAccount(window.calendarSignIn, refreshToken);
                window.calendarSignIn = "";
                return;
            }
            if (signInDialog.googleAccount.length > 0) {
                MailEngine.signInAgain(signInDialog.googleAccount, refreshToken);
                signInDialog.googleAccount = "";
            }
        }
        function onFailed(message) {
            if (window.calendarSignIn.length > 0) {
                toast.show(message);
                window.calendarSignIn = "";
                return;
            }
            if (signInDialog.googleAccount.length > 0) {
                toast.show(message);
                signInDialog.googleAccount = "";
            }
        }
    }
    Connections {
        target: Notifier
        function onOpenRequested(key) {
            window.showMessage(key);
            window.show();
            window.raise();
            window.requestActivate();
        }
    }

    Shortcut {
        enabled: !window.foldersOpen && window.section === "mail" && !window.showSettings
            && (readingPane.previewing && readingPane.visible || composePane.previewing && composePane.visible)
        sequences: ["Escape", "Alt+Left", StandardKey.Back]
        onActivated: {
            if (composePane.previewing && composePane.visible) {
                composePane.previewBack();
            } else {
                readingPane.previewBack();
            }
        }
    }
    Shortcut {
        enabled: !window.foldersOpen && window.section === "mail" && !window.showSettings && readingPane.visible
            && readingPane.finding && !readingPane.previewing && !(composePane.previewing && composePane.visible)
        sequences: ["Escape", "Alt+Left", StandardKey.Back]
        onActivated: readingPane.closeFind()
    }
    Shortcut {
        enabled: window.foldersOpen
        sequence: "Escape"
        onActivated: window.foldersOpen = false
    }
    Shortcut {
        enabled: mailArea.single && window.readingOpen && !window.composing && window.section === "mail" && !readingPane.previewing && !readingPane.finding
        sequences: ["Escape", "Alt+Left", StandardKey.Back]
        onActivated: window.readingOpen = false
    }
    Connections {
        target: MailEngine
        function onFolderChanged() {
            window.foldersOpen = false;
            window.readingOpen = false;
        }
    }

    Shortcut {
        sequence: StandardKey.New
        enabled: window.section === "mail"
        onActivated: window.compose({})
    }
    Shortcut {
        sequence: "Ctrl+R"
        enabled: window.section === "mail" && (!window.composing && !window.showSettings)
        onActivated: window.reply("reply")
    }
    Shortcut {
        sequence: "Ctrl+Shift+R"
        enabled: window.section === "mail" && (!window.composing && !window.showSettings)
        onActivated: window.reply("replyAll")
    }
    Shortcut {
        sequence: "Ctrl+Shift+F"
        enabled: window.section === "mail" && (!window.composing && !window.showSettings)
        onActivated: window.reply("forward")
    }
    // Outlook's own Forward key, beside the Ctrl+Shift+F Mail had first.
    Shortcut {
        sequence: "Ctrl+F"
        enabled: window.section === "mail" && (!window.composing && !window.showSettings)
        onActivated: window.reply("forward")
    }
    Shortcut {
        sequence: "Insert"
        enabled: window.section === "mail" && messageList.listFocused && !window.composing
        onActivated: window.toggleFlagSelection()
    }
    Shortcut {
        sequence: "Ctrl+Shift+V"
        enabled: window.section === "mail" && !window.composing && !window.showSettings && MailEngine.selection.length > 0
        onActivated: {
            moveMenu.entries = window.moveEntries();
            moveMenu.popup(messageList, 16, 44);
        }
    }
    Shortcut {
        sequence: "Ctrl+E"
        onActivated: search.forceActiveFocus()
    }
    // F9 and Ctrl+M are Outlook's Send/Receive.
    Shortcut {
        sequences: ["F5", "F9", "Ctrl+M"]
        enabled: window.section === "mail"
        onActivated: MailEngine.refresh()
    }
    Shortcut {
        sequence: "Ctrl+Q"
        enabled: window.section === "mail" && (!window.composing)
        onActivated: MailEngine.setReadKeys(MailEngine.selection, true)
    }
    Shortcut {
        sequence: "Ctrl+U"
        enabled: window.section === "mail" && (!window.composing)
        onActivated: MailEngine.setReadKeys(MailEngine.selection, false)
    }
    Shortcut {
        sequence: StandardKey.Print
        enabled: window.section === "mail" && !window.composing && !window.showSettings && readingPane.hasMessage
        onActivated: readingPane.print()
    }
    // Only from the message list, never while typing anywhere else.
    Shortcut {
        sequence: "Backspace"
        enabled: window.section === "mail" && (messageList.listFocused && !window.composing)
        onActivated: MailEngine.archiveKeys(MailEngine.selection)
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: window.maximised ? 0 : 1
        spacing: 0

        UI.TitleBar {
            id: titleBar
            Layout.fillWidth: true
            title: window.sectionName
            tinted: true
            frame: window.frame

            Item {
                anchors.fill: parent

                UI.SearchField {
                    id: search
                    // Which suggestion the arrow keys are on, -1 for none.
                    property int suggested: -1
                    // Closed by Escape or a pick until the next keystroke.
                    property bool suggestionsDismissed: false
                    readonly property var suggestions: {
                        if (!activeFocus || window.section !== "mail" || suggestionsDismissed) {
                            return [];
                        }
                        const typed = text.trim().toLowerCase();
                        const out = [];
                        for (const recent of prefs.recentSearches) {
                            const r = String(recent);
                            if (r.toLowerCase().startsWith(typed) && r.toLowerCase() !== typed) {
                                out.push({ kind: "recent", text: r, name: r, detail: "" });
                            }
                        }
                        if (typed.length >= 2) {
                            for (const person of MailEngine.suggestRecipients(typed, 4)) {
                                if (person.kind !== "group" && person.address) {
                                    out.push({ kind: "person", text: person.address, name: person.name || person.address, detail: person.address });
                                }
                            }
                        }
                        // Messages the index finds, opened straight from the list.
                        const messages = typed.length >= 3 ? MailEngine.topMessages(text.trim(), 3).map(hit => (
                            { kind: "message", key: hit.key, text: text.trim(), name: hit.subject, detail: hit.from })) : [];
                        return out.slice(0, 8 - messages.length).concat(messages);
                    }
                    function remember(words) {
                        const w = words.trim();
                        if (w.length === 0) {
                            return;
                        }
                        prefs.recentSearches = [w].concat(prefs.recentSearches.filter(r => String(r).toLowerCase() !== w.toLowerCase())).slice(0, 6);
                    }
                    function pick(entry) {
                        searchTimer.stop();
                        suggestionsDismissed = true;
                        text = entry.text;
                        remember(entry.text);
                        MailEngine.search(entry.text);
                        if (entry.key) {
                            MailEngine.selected = entry.key;
                        }
                    }
                    onSuggestionsChanged: suggested = -1
                    onTextEdited: suggestionsDismissed = false
                    onActiveFocusChanged: suggestionsDismissed = false
                    escapeClearsFirst: !searchSuggestions.visible
                    onDownPressed: if (suggestions.length > 0) suggested = Math.min(suggested + 1, suggestions.length - 1)
                    Keys.onUpPressed: if (suggested >= 0) suggested -= 1

                    anchors.centerIn: parent
                    // Wider while in use, as Outlook's box grows when clicked.
                    width: activeFocus ? Math.min(640, parent.width - 160) : Math.min(520, parent.width - 160)
                    Behavior on width {
                        NumberAnimation { duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
                    }
                    height: 32
                    // Fluent's focus: a 2 px accent line along the foot
                    // rather than the whole edge lighting up.
                    background: Rectangle {
                        radius: UI.Style.radiusSm
                        color: UI.Style.surfaceSunken
                        border.width: 1
                        border.color: UI.Style.borderField
                        clip: true
                        Rectangle {
                            anchors.left: parent.left
                            anchors.right: parent.right
                            anchors.bottom: parent.bottom
                            height: 2
                            color: UI.Style.accent
                            opacity: search.editingNow ? 1 : 0
                            Behavior on opacity {
                                NumberAnimation { duration: UI.Style.motionFast; easing: UI.Style.easeOut }
                            }
                        }
                    }

                    ComposePopup {
                        id: searchSuggestions
                        y: search.height + 4
                        width: search.width
                        visible: search.suggestions.length > 0
                        closePolicy: T.Popup.NoAutoClose

                        contentItem: ListView {
                            implicitHeight: count * 40
                            interactive: false
                            clip: true
                            model: search.suggestions
                            currentIndex: search.suggested

                            delegate: Item {
                                id: suggestion
                                required property var modelData
                                required property int index
                                readonly property bool lit: search.suggested === index
                                width: ListView.view.width
                                height: 40

                                Rectangle {
                                    anchors.fill: parent
                                    radius: UI.Style.radiusMenuRow
                                    color: suggestionMouse.pressed ? UI.Style.surfacePressed : suggestion.lit || suggestionMouse.containsMouse ? UI.Style.surfaceSelected : "transparent"
                                }
                                MailIcon {
                                    visible: suggestion.modelData.kind === "recent" || suggestion.modelData.kind === "message"
                                    x: 14
                                    anchors.verticalCenter: parent.verticalCenter
                                    name: suggestion.modelData.kind === "message" ? "mail" : "clock"
                                    size: 16
                                    color: UI.Style.iconMuted
                                }
                                SenderBadge {
                                    visible: suggestion.modelData.kind === "person"
                                    x: 8
                                    anchors.verticalCenter: parent.verticalCenter
                                    size: 28
                                    initials: Apps.initialsOf(suggestion.modelData.name)
                                    colourIndex: Apps.colourOf(suggestion.modelData.detail)
                                }
                                Column {
                                    x: 8 + 28 + 10
                                    width: parent.width - x - 10
                                    anchors.verticalCenter: parent.verticalCenter
                                    UI.Label {
                                        width: parent.width
                                        text: suggestion.modelData.name
                                        size: 13
                                        elide: Text.ElideRight
                                    }
                                    UI.Label {
                                        visible: suggestion.modelData.detail.length > 0 && suggestion.modelData.detail !== suggestion.modelData.name
                                        width: parent.width
                                        text: suggestion.modelData.detail
                                        size: 12
                                        color: UI.Style.inkMuted
                                        elide: Text.ElideRight
                                    }
                                }
                                MouseArea {
                                    id: suggestionMouse
                                    anchors.fill: parent
                                    hoverEnabled: true
                                    onClicked: search.pick(suggestion.modelData)
                                }
                            }
                        }
                    }

                    placeholderText: window.section === "calendar" ? qsTr("Search events") : window.section === "people" ? qsTr("Search people")
                        : window.section === "tasks" ? qsTr("Search tasks") : qsTr("Search mail and people")
                    onTextChanged: searchTimer.restart()
                    onEscapePressed: {
                        if (searchSuggestions.visible) {
                            suggestionsDismissed = true;
                            return;
                        }
                        text = "";
                        if (window.section === "calendar") {
                            whenLoaded(calendarLoader, page => page.clearSearch());
                        } else if (window.section === "people") {
                            whenLoaded(peopleLoader, page => page.clearSearch());
                        } else if (window.section === "tasks") {
                            whenLoaded(tasksLoader, page => page.clearSearch());
                        } else {
                            MailEngine.clearSearch();
                        }
                    }
                    onAccepted: {
                        if (suggested >= 0 && suggested < suggestions.length) {
                            pick(suggestions[suggested]);
                            return;
                        }
                        searchTimer.stop();
                        if (window.section === "mail") {
                            suggestionsDismissed = true;
                            remember(text);
                        }
                        if (window.section === "calendar") {
                            whenLoaded(calendarLoader, page => page.search(text));
                        } else if (window.section === "people") {
                            whenLoaded(peopleLoader, page => page.search(text));
                        } else if (window.section === "tasks") {
                            whenLoaded(tasksLoader, page => page.search(text));
                        } else {
                            MailEngine.search(text);
                            MailEngine.searchEntered();
                        }
                    }
                }
                Timer {
                    id: searchTimer
                    interval: 300
                    onTriggered: {
                        if (window.section === "calendar") {
                            whenLoaded(calendarLoader, page => page.search(search.text));
                        } else if (window.section === "people") {
                            whenLoaded(peopleLoader, page => page.search(search.text));
                        } else if (window.section === "tasks") {
                            whenLoaded(tasksLoader, page => page.search(search.text));
                        } else if (search.text.trim().length > 0) {
                            MailEngine.search(search.text);
                        } else {
                            MailEngine.clearSearch();
                        }
                    }
                }
                CommandButton {
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    iconOnly: true
                    iconName: "settings"
                    tip: qsTr("Settings")
                    onClicked: {
                        if (window.section === "calendar") {
                            whenLoaded(calendarLoader, page => page.toggleSettings());
                            return;
                        }
                        if (window.section === "people" || window.section === "tasks") {
                            window.manageAccounts();
                            return;
                        }
                        window.setAsideCompose();
                        window.showSettings = !window.showSettings;
                    }
                }
            }
        }

        // You're offline (MailMsStates.dc), or working offline by choice,
        // which holds Calendar, People and Tasks too, so it shows on every
        // tab.
        Rectangle {
            visible: MailEngine.hasAccounts && (WorkOffline.active || (!MailEngine.online && window.section === "mail"))
            Layout.fillWidth: true
            implicitHeight: 40
            color: UI.Style.warningSoft

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 18
                anchors.rightMargin: 12
                spacing: 10
                MailIcon {
                    name: "offline"
                    size: 16
                    color: UI.Style.warning
                }
                UI.Label {
                    Layout.fillWidth: true
                    text: WorkOffline.active
                        ? qsTr("You're working offline. Nothing connects until you go back online, and anything you send waits in the Outbox.")
                        : qsTr("You're offline. New mail will arrive when you reconnect, and anything you send waits in the Outbox.")
                    size: 13
                    elide: Text.ElideRight
                }
                UI.Button {
                    size: "small"
                    text: WorkOffline.active ? qsTr("Work online") : qsTr("Try again")
                    onClicked: {
                        if (WorkOffline.active) {
                            WorkOffline.active = false;
                        } else {
                            MailEngine.refresh();
                        }
                    }
                }
            }
        }

        // An account that needs its password again.
        Repeater {
            model: MailEngine.problems
            delegate: Rectangle {
                required property var modelData
                visible: MailEngine.online && window.section === "mail"
                Layout.fillWidth: true
                implicitHeight: Math.max(40, problemText.implicitHeight + 16)
                color: UI.Style.warningSoft

                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 18
                    anchors.rightMargin: 12
                    spacing: 10
                    MailIcon {
                        name: modelData.kind === "password" ? "key" : "warning"
                        size: 16
                        color: UI.Style.warning
                    }
                    UI.Label {
                        id: problemText
                        Layout.fillWidth: true
                        text: modelData.name + ": " + modelData.text
                        size: 13
                        wrapMode: Text.WordWrap
                        maximumLineCount: 3
                        elide: Text.ElideRight
                    }
                    UI.Button {
                        size: "small"
                        text: qsTr("Server settings")
                        onClicked: editAccount.edit(modelData.accountId)
                    }
                    UI.Button {
                        size: "small"
                        text: modelData.kind === "password" ? qsTr("Sign in again") : qsTr("Try again")
                        onClicked: modelData.kind === "password" ? signInDialog.ask(modelData.accountId) : MailEngine.refresh()
                    }
                }
            }
        }

        RowLayout {
            Layout.fillWidth: true
            Layout.fillHeight: true
            spacing: 0

            AppRail {
                Layout.fillHeight: true
                current: window.section
                squareCorner: window.maximised
                onPicked: function (app) {
                    search.text = "";
                    window.section = app;
                }
                onMessagesDropped: function (app, keys) {
                    window.makeFromMessage(app, keys[0]);
                }
            }

            // Calendar, People and Tasks are built in the background soon
            // after Mail opens, so the first click on their tabs doesn't wait.
            Loader {
                id: calendarLoader
                active: window.section === "calendar" || window.preloadPages
                asynchronous: true
                visible: window.section === "calendar"
                onVisibleChanged: if (visible) calendarIn.restart()
                NumberAnimation {
                    id: calendarIn
                    target: calendarLoader
                    property: "opacity"
                    from: 0
                    to: 1
                    duration: UI.Style.motionFast
                    easing: UI.Style.easeOut
                }
                Layout.fillWidth: true
                Layout.fillHeight: true
                sourceComponent: CalendarPage {
                    mailAccounts: window.googleAccounts
                    onAddGoogleCalendar: function (email) {
                        window.addAccountCalendar(email);
                    }
                }
            }

            Loader {
                id: peopleLoader
                active: window.section === "people" || window.preloadPages
                asynchronous: true
                visible: window.section === "people"
                onVisibleChanged: if (visible) peopleIn.restart()
                NumberAnimation {
                    id: peopleIn
                    target: peopleLoader
                    property: "opacity"
                    from: 0
                    to: 1
                    duration: UI.Style.motionFast
                    easing: UI.Style.easeOut
                }
                Layout.fillWidth: true
                Layout.fillHeight: true
                sourceComponent: PeoplePage {
                    mailAccounts: window.googleAccounts
                    onAddGoogleAccount: function (email) {
                        window.addAccountCalendar(email);
                    }
                    onEmailTo: function (address) {
                        window.section = "mail";
                        window.compose({ to: [address] });
                    }
                    onEmailGroup: function (addresses) {
                        window.section = "mail";
                        window.compose({ to: addresses });
                    }
                    onNewEventWith: function (address) {
                        window.section = "calendar";
                        whenLoaded(calendarLoader, page => page.newEvent(address ? { attendees: [address] } : {}));
                    }
                    onOpenMessage: function (key) {
                        window.showMessage(key);
                    }
                    onShareByEmail: function (file, name) {
                        window.section = "mail";
                        window.compose({ subject: name });
                        composePane.composer.addAttachment(file);
                    }
                    onManageAccounts: window.manageAccounts()
                }
            }
            Loader {
                id: tasksLoader
                active: window.section === "tasks" || window.preloadPages
                asynchronous: true
                visible: window.section === "tasks"
                onVisibleChanged: if (visible) tasksIn.restart()
                NumberAnimation {
                    id: tasksIn
                    target: tasksLoader
                    property: "opacity"
                    from: 0
                    to: 1
                    duration: UI.Style.motionFast
                    easing: UI.Style.easeOut
                }
                Layout.fillWidth: true
                Layout.fillHeight: true
                sourceComponent: TasksPage {
                    onOpenMessage: function (key) {
                        window.showMessage(key);
                    }
                    onManageAccounts: window.manageAccounts()
                }
            }

            ColumnLayout {
                visible: window.section === "mail"
                Layout.fillWidth: true
                Layout.fillHeight: true
                Layout.bottomMargin: 12
                spacing: 10

                // The ribbon (MailMicrosoft.dc): Home, View and Help, or
                // Message while writing (MailMsCompose.dc).
                ColumnLayout {
                    Layout.fillWidth: true
                    Layout.leftMargin: 16
                    Layout.rightMargin: 12
                    spacing: 2
                    // Nothing on the ribbon works without an account.
                    visible: !window.showSettings && MailEngine.hasAccounts

                    Item {
                        implicitWidth: tabs.implicitWidth
                        implicitHeight: tabs.implicitHeight

                        Row {
                            id: tabs
                            property string current: "home"
                            property Item activeTab: null
                            leftPadding: 4
                            spacing: 22

                            CommandButton {
                                visible: window.narrow
                                anchors.verticalCenter: parent.verticalCenter
                                iconOnly: true
                                iconName: "list"
                                tip: window.foldersOpen ? qsTr("Hide the folder pane") : qsTr("Show the folder pane")
                                onClicked: window.foldersOpen = !window.foldersOpen
                            }

                            Repeater {
                                model: window.composing ? [{ id: "message", name: qsTr("Message") }]
                                    : [{ id: "home", name: qsTr("Home") }, { id: "sendreceive", name: qsTr("Send / Receive") }, { id: "view", name: qsTr("View") }, { id: "help", name: qsTr("Help") }]
                                delegate: Item {
                                    id: tab
                                    required property var modelData
                                    readonly property bool active: window.composing || tabs.current === modelData.id
                                    width: tabLabel.implicitWidth + 4
                                    height: 36
                                    onActiveChanged: if (active) tabs.activeTab = tab
                                    Component.onCompleted: if (active) tabs.activeTab = tab

                                    UI.Label {
                                        id: tabLabel
                                        anchors.centerIn: parent
                                        text: tab.modelData.name
                                        size: 13
                                        font.weight: tab.active ? UI.Style.weightSemiBold : UI.Style.weightRegular
                                        color: tab.active ? UI.Style.ink : UI.Style.inkMuted
                                    }
                                    MouseArea {
                                        anchors.fill: parent
                                        cursorShape: Qt.PointingHandCursor
                                        onClicked: tabs.current = tab.modelData.id
                                    }
                                }
                            }
                        }

                        // One underline that slides to the tab picked, as
                        // Fluent's tab list does.
                        Rectangle {
                            visible: tabs.activeTab !== null
                            x: tabs.activeTab ? tabs.x + tabs.activeTab.x : 0
                            width: tabs.activeTab ? tabs.activeTab.width : 0
                            y: tabs.y + 36 - 4 - height
                            height: 2
                            radius: 1
                            color: UI.Style.accent
                            Behavior on x {
                                NumberAnimation { duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
                            }
                            Behavior on width {
                                NumberAnimation { duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
                            }
                        }
                    }

                    Rectangle {
                        id: ribbonCard
                        Layout.fillWidth: true
                        implicitHeight: 46
                        radius: UI.Style.radiusPanel
                        color: MailStyle.pane
                        border.width: 1
                        border.color: UI.Style.borderSubtle
                        clip: true

                        // Home
                        RowLayout {
                            id: homeCommands
                            // The row's width with every name showing, and with
                            // the names that fold first gone, for window.ribbonFolded
                            // and window.ribbonIcons. Rounded up per item, as
                            // the layout does.
                            readonly property real labelledWidth: measure(false)
                            readonly property real foldedWidth: measure(true)
                            function measure(folded) {
                                let w = 0;
                                let shown = 0;
                                for (const c of children) {
                                    if (c.visible) {
                                        w += Math.ceil((folded ? c.foldedWidth : c.labelledWidth) ?? c.implicitWidth);
                                        shown++;
                                    }
                                }
                                return w + Math.max(0, shown - 1) * spacing;
                            }
                            visible: !window.composing && tabs.current === "home"
                            anchors.left: parent.left
                            anchors.top: parent.top
                            anchors.bottom: parent.bottom
                            anchors.right: syncButton.left
                            anchors.leftMargin: 8
                            anchors.rightMargin: 4
                            spacing: 2

                            UI.Button {
                                readonly property real labelledWidth: implicitWidth + 6
                                readonly property real foldedWidth: labelledWidth
                                kind: "primary"
                                size: "small"
                                text: qsTr("New mail")
                                iconName: "pencil"
                                enabled: MailEngine.hasAccounts
                                Layout.rightMargin: 6
                                onClicked: window.compose({})
                            }
                            CommandButton {
                                iconOnly: window.ribbonIcons
                                text: qsTr("Delete")
                                iconName: "trash"
                                enabled: MailEngine.selection.length > 0
                                onClicked: MailEngine.removeKeys(MailEngine.selection)
                            }
                            CommandButton {
                                iconOnly: window.ribbonIcons
                                text: qsTr("Archive")
                                iconName: "archive"
                                enabled: MailEngine.selection.length > 0
                                onClicked: MailEngine.archiveKeys(MailEngine.selection)
                            }
                            CommandButton {
                                visible: !window.narrow
                                iconOnly: window.ribbonFolded
                                foldsFirst: true
                                text: MailEngine.folderRole === "junk" ? qsTr("Not junk") : qsTr("Report")
                                iconName: "report"
                                enabled: MailEngine.selection.length > 0
                                onClicked: MailEngine.folderRole === "junk" ? MailEngine.notJunk(MailEngine.selected) : MailEngine.junkKeys(MailEngine.selection)
                            }
                            RibbonDivider {}
                            CommandButton {
                                id: moveButton
                                iconOnly: window.ribbonIcons
                                text: qsTr("Move to")
                                iconName: "move"
                                enabled: MailEngine.selection.length > 0
                                onClicked: moveMenu.openFor(moveButton)
                            }
                            RibbonDivider {}
                            CommandButton {
                                iconOnly: window.ribbonIcons
                                text: qsTr("Reply")
                                iconName: "reply"
                                enabled: MailEngine.selection.length > 0
                                onClicked: window.reply("reply")
                            }
                            CommandButton {
                                visible: !window.narrow
                                iconOnly: window.ribbonFolded
                                foldsFirst: true
                                text: qsTr("Reply all")
                                iconName: "reply-all"
                                enabled: MailEngine.selection.length > 0
                                onClicked: window.reply("replyAll")
                            }
                            CommandButton {
                                visible: !window.narrow
                                iconOnly: window.ribbonFolded
                                foldsFirst: true
                                text: qsTr("Forward")
                                iconName: "forward"
                                enabled: MailEngine.selection.length > 0
                                onClicked: window.reply("forward")
                            }
                            RibbonDivider {}
                            CommandButton {
                                visible: !window.narrow
                                iconOnly: window.ribbonFolded
                                foldsFirst: true
                                text: qsTr("Read or unread")
                                iconName: "read-unread"
                                enabled: MailEngine.selection.length > 0
                                onClicked: window.toggleReadSelection()
                            }
                            CommandButton {
                                iconOnly: window.ribbonFolded
                                foldsFirst: true
                                text: qsTr("Flag")
                                iconName: "flag"
                                enabled: MailEngine.selection.length > 0
                                onClicked: window.toggleFlagSelection()
                            }
                            CommandButton {
                                visible: !window.narrow
                                iconOnly: window.ribbonFolded
                                foldsFirst: true
                                text: qsTr("Pin")
                                iconName: "pin"
                                enabled: MailEngine.selection.length > 0
                                onClicked: MailEngine.togglePin(MailEngine.selected)
                            }
                            CommandButton {
                                visible: !window.narrow
                                iconOnly: window.ribbonFolded
                                foldsFirst: true
                                text: qsTr("Categorise")
                                iconName: "tag"
                                enabled: MailEngine.selection.length > 0
                                menu: categoriseMenu
                            }
                            CommandButton {
                                visible: !window.narrow
                                iconOnly: window.ribbonFolded
                                foldsFirst: true
                                text: qsTr("Snooze")
                                iconName: "clock"
                                enabled: MailEngine.selection.length > 0
                                menu: snoozeMenu
                            }
                            // What the narrow ribbon leaves out: the message's
                            // own menu, as right-clicking it gives.
                            CommandButton {
                                id: moreButton
                                visible: window.narrow
                                iconOnly: true
                                iconName: "more"
                                tip: qsTr("More")
                                enabled: MailEngine.selection.length > 0
                                onClicked: messageMenu.popup(moreButton, 0, moreButton.height + 4)
                            }
                            CommandButton {
                                id: quickStepsButton
                                visible: !window.narrow
                                iconOnly: window.ribbonFolded
                                foldsFirst: true
                                text: qsTr("Quick steps")
                                iconName: "bolt"
                                menu: quickStepsMenu
                            }
                            Item {
                                Layout.fillWidth: true
                            }
                        }

                        // Outside the row, so however little room is left
                        // checking for mail never falls off its end.
                        CommandButton {
                            id: syncButton
                            visible: homeCommands.visible
                            anchors.right: parent.right
                            anchors.rightMargin: 8
                            anchors.verticalCenter: parent.verticalCenter
                            iconOnly: window.ribbonIcons
                            text: qsTr("Sync")
                            tip: qsTr("Check for new mail")
                            iconName: "sync"
                            spinning: MailEngine.syncing
                            onClicked: MailEngine.refresh()
                        }

                        // Send / Receive
                        RowLayout {
                            visible: !window.composing && tabs.current === "sendreceive"
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            spacing: 2

                            CommandButton {
                                text: qsTr("Send and receive")
                                tip: qsTr("Check for new mail and send what is waiting in the Outbox")
                                iconName: "sync"
                                enabled: !WorkOffline.active
                                spinning: MailEngine.syncing
                                onClicked: MailEngine.refresh()
                            }
                            RibbonDivider {}
                            WorkOfflineButton {}
                            Item {
                                Layout.fillWidth: true
                            }
                        }

                        // View
                        RowLayout {
                            visible: !window.composing && tabs.current === "view"
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            spacing: 2

                            CommandButton {
                                text: prefs.readingPane === "off" ? qsTr("Reading pane: off") : prefs.readingPane === "bottom" ? qsTr("Reading pane: on the bottom") : qsTr("Reading pane: on the right")
                                iconName: "layout"
                                onClicked: prefs.readingPane = prefs.readingPane === "right" ? "bottom" : prefs.readingPane === "bottom" ? "off" : "right"
                            }
                            CommandButton {
                                text: MailEngine.messages.conversations ? qsTr("Conversations: on") : qsTr("Conversations: off")
                                iconName: "list"
                                onClicked: MailEngine.messages.conversations = !MailEngine.messages.conversations
                            }
                            CommandButton {
                                text: qsTr("Filter")
                                iconName: "filter"
                                menu: viewFilterMenu
                            }
                            Item {
                                Layout.fillWidth: true
                            }
                        }

                        // Help
                        RowLayout {
                            visible: !window.composing && tabs.current === "help"
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            spacing: 2

                            CommandButton {
                                text: qsTr("Help with Mail")
                                iconName: "question"
                                onClicked: Qt.openUrlExternally("https://help.wildos.io/using/mail/")
                            }
                            CommandButton {
                                text: qsTr("Keyboard shortcuts")
                                iconName: "font"
                                onClicked: shortcutsDialog.open()
                            }
                            CommandButton {
                                text: qsTr("Report a problem")
                                iconName: "warning"
                                onClicked: Qt.openUrlExternally("wildos-report:mail")
                            }
                            CommandButton {
                                text: qsTr("Send feedback")
                                iconName: "send"
                                onClicked: Qt.openUrlExternally("https://github.com/wildorigins/wildos/discussions")
                            }
                            Item {
                                Layout.fillWidth: true
                            }
                        }

                        // Message, while writing
                        RowLayout {
                            visible: window.composing
                            anchors.fill: parent
                            anchors.leftMargin: 8
                            anchors.rightMargin: 8
                            spacing: 2

                            // Text formatting lives on the new message's own bar;
                            // the ribbon keeps what Outlook's Insert tab has.
                            CommandButton {
                                text: qsTr("Attach file")
                                iconName: "paperclip"
                                onClicked: composePane.attach()
                            }
                            CommandButton {
                                text: qsTr("Link")
                                iconName: "link"
                                onClicked: composePane.openLink()
                            }
                            CommandButton {
                                text: qsTr("Signature")
                                iconName: "signature"
                                onClicked: window.insertSignature()
                            }
                            Item {
                                Layout.fillWidth: true
                            }
                        }
                    }
                }

                RowLayout {
                    Layout.fillWidth: true
                    Layout.fillHeight: true
                    Layout.rightMargin: 12
                    spacing: window.narrow ? 0 : 10

                    // Set in from the app bar by the gap the list keeps on its
                    // other side, so a folder's highlight sits as far from the
                    // bar as from the list, and lines up with the ribbon.
                    Item {
                        Layout.preferredWidth: window.narrow ? 0 : window.folderWidth
                        Layout.leftMargin: window.narrow ? 0 : 10
                        Layout.fillHeight: true
                        visible: MailEngine.hasAccounts && !window.showSettings && (!window.narrow || window.foldersOpen)
                        z: 2

                        // Not at the window's corner, so square at the foot.
                        NavSheet {
                            visible: window.narrow
                            y: -10
                            width: 236 + 12
                            height: parent.height + 22
                            maximised: true
                        }

                        // Clicking the list closes the folder pane opened over it.
                        MouseArea {
                            visible: window.narrow
                            x: 248
                            y: -10
                            width: window.width
                            height: parent.height + 22
                            onClicked: window.foldersOpen = false
                        }

                        PaneSplitter {
                            visible: !window.narrow
                            x: parent.width + 1
                            height: parent.height
                            current: parent.width
                            onMoved: function (value) {
                                prefs.folderWidth = Math.max(180, Math.min(360, value));
                            }
                        }

                        FolderPane {
                            width: window.narrow ? 236 : window.folderWidth
                            height: parent.height
                            onAddAccount: addAccount.open()
                            onCreateFolder: function (accountId) {
                                newFolderDialog.ask(accountId);
                            }
                            onFolderMenu: function (accountId, fullName, name, role, from) {
                                folderMenu.accountId = accountId;
                                folderMenu.fullName = fullName;
                                folderMenu.name = name;
                                folderMenu.role = role;
                                if (from) {
                                    folderMenu.popup(from, 16, from.height);
                                } else {
                                    folderMenu.popup();
                                }
                            }
                            onCrossAccount: toast.show(qsTr("Messages can only be moved within the same account."))
                        }
                    }

                    // The list and the message side by side, or the message
                    // under the list (Settings > Layout > Reading pane).
                    GridLayout {
                        id: mailArea
                        readonly property bool stacked: prefs.readingPane === "bottom" && !single
                        // Too narrow for the list and a message side by side.
                        readonly property bool single: width < 680
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: MailEngine.hasAccounts && !window.showSettings
                        columns: stacked || single ? 1 : 3
                        rowSpacing: 10
                        columnSpacing: 10

                        Item {
                            readonly property bool sideBySide: !mailArea.single && !mailArea.stacked && !(prefs.readingPane === "off" && !window.composing)
                            // The message keeps room beside it however wide the list was left.
                            Layout.preferredWidth: sideBySide ? Math.min(window.listWidth, Math.max(300, mailArea.width - 340)) : -1
                            Layout.fillWidth: mailArea.single || mailArea.stacked || (prefs.readingPane === "off" && !window.composing && !MailEngine.selected)
                            // At the bottom the list keeps two fifths of the height.
                            Layout.preferredHeight: mailArea.stacked ? mailArea.height * 0.4 : -1
                            Layout.fillHeight: !mailArea.stacked
                            visible: MailEngine.hasAccounts && !window.showSettings
                                && (mailArea.single ? !window.readingOpen && !window.composeShown
                                    : !(prefs.readingPane === "off" && MailEngine.selected && !window.composing))

                            MessageList {
                                id: messageList
                                anchors.fill: parent
                                keysEnabled: !window.composing
                                onPageReading: function (forward) {
                                    readingPane.scrollPage(forward);
                                }
                                onPicked: function (key) {
                                    window.picked(key);
                                    if (mailArea.single) {
                                        window.readingOpen = true;
                                    }
                                }
                                onContextMenu: function (key, x, y) {
                                    messageMenu.popup();
                                }
                                onOpenMessage: function (key) {
                                    window.openMessage(key);
                                }
                            }

                            // Long subjects need not be cut at one width: the
                            // list's edge drags, as Outlook's does.
                            PaneSplitter {
                                visible: parent.sideBySide
                                x: parent.width + 1
                                height: parent.height
                                current: parent.width
                                onMoved: function (value) {
                                    prefs.listWidth = Math.max(300, Math.min(640, value));
                                }
                            }
                        }

                        ReadingPane {
                            id: readingPane
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            visible: MailEngine.hasAccounts && !(window.composeShown && !window.inlineReply) && !window.showSettings
                                && (mailArea.single ? window.readingOpen : prefs.readingPane !== "off" || MailEngine.selected.length > 0)
                            replyHeight: stacked ? Math.max(380, Math.min(composePane.naturalHeight, height - 96)) : replyRoom
                            // Back after the message being written has faded out.
                            NumberAnimation {
                                id: readingIn
                                target: readingPane
                                property: "opacity"
                                from: 0
                                to: 1
                                duration: UI.Style.motionFast
                                easing: UI.Style.easeOut
                            }
                            showBack: mailArea.single
                            onBack: {
                                // A reply being written here waits under its message.
                                if (window.inlineReply) {
                                    window.setAsideCompose();
                                }
                                window.readingOpen = false;
                            }
                            onReply: function (mode, source) {
                                window.reply(mode, source);
                            }
                            onEditDraft: window.editDraft()
                            onMoreMenu: function (x, y, from) {
                                messageMenu.popup(from, x, y);
                            }
                            onOpenLink: function (url, text) {
                                window.openLink(url, text);
                            }
                            onAddContact: (name, address) => window.addContact(name, address)
                            onForwardInvitation: function (file, title) {
                                window.forwardInvitation(file, title);
                            }
                            onSaved: function (path) {
                                toast.show(qsTr("Saved to %1").arg(path));
                            }
                            onPrintFailed: toast.show(qsTr("The printer couldn't be reached."))
                        }

                        // A new message's place, the reading pane's while it
                        // is written. A reply moves into the reading pane
                        // (replySlot), over the message it answers.
                        Item {
                            id: composeHome
                            Layout.fillWidth: true
                            Layout.fillHeight: true
                            visible: window.composeShown && !window.inlineReply && !window.showSettings

                            ComposePane {
                                id: composePane
                                onFollowLink: (url, text) => window.openLink(url, text)
                                parent: window.inlineReply ? readingPane.replySlot : composeHome
                                width: parent ? parent.width : 0
                                height: window.inlineReply ? readingPane.replyHeight : parent ? parent.height : 0
                                inlineMode: window.inlineReply
                                visible: window.composeShown && !window.showSettings
                                // A new message fades in rising 16 px, as Outlook's
                                // compose pane does, ready to type at once. Closing
                                // fades it out first, then the reading pane fades
                                // back in.
                                transform: Translate {
                                    id: composeRise
                                }
                                ParallelAnimation {
                                    id: composeIn
                                    NumberAnimation { target: composePane; property: "opacity"; from: 0; to: 1; duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
                                    NumberAnimation { target: composeRise; property: "y"; from: UI.Style.travelMedium; to: 0; duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
                                }
                                NumberAnimation {
                                    id: composeOut
                                    target: composePane
                                    property: "opacity"
                                    to: 0
                                    duration: UI.Style.motionFast
                                    easing.type: UI.Style.easeExit
                                    onFinished: {
                                        window.composeShown = false;
                                        readingIn.restart();
                                    }
                                }
                                // A reply grows open where it is written, pushing
                                // the message down, and folds away faster.
                                ParallelAnimation {
                                    id: inlineIn
                                    NumberAnimation { target: readingPane; property: "replyGrow"; from: 0; to: 1; duration: UI.Style.motionNormal; easing: UI.Style.easeDecelerate }
                                    NumberAnimation { target: composePane; property: "opacity"; from: 0; to: 1; duration: UI.Style.motionNormal; easing: UI.Style.easeDecelerate }
                                }
                                ParallelAnimation {
                                    id: inlineOut
                                    NumberAnimation { target: readingPane; property: "replyGrow"; to: 0; duration: UI.Style.motionFast; easing.type: UI.Style.easeExit }
                                    NumberAnimation { target: composePane; property: "opacity"; to: 0; duration: UI.Style.motionFast; easing.type: UI.Style.easeExit }
                                    onFinished: {
                                        window.composeShown = false;
                                        window.inlineReply = false;
                                    }
                                }
                                canPopOut: true
                                onClosed: window.composing = false
                                onPopOut: window.popOut()
                                onProblem: function (text) {
                                    toast.show(text);
                                }
                                onSentMessage: toast.show(MailEngine.online ? qsTr("Sending") : qsTr("Saved in the Outbox. It goes when you're back online."))
                                onNeedsSignature: window.makeSignature()
                                onNeedsKey: window.makeKey()
                                onSentWithUndo: function (name, seconds) {
                                    window.sendingFrom = null;
                                    sendingBar.show(name, seconds);
                                }
                                onScheduled: function (when) {
                                    toast.show(qsTr("Scheduled for %1. It waits in the Outbox until then.").arg(when));
                                }
                            }
                        }
                    }

                    SettingsPage {
                        id: settingsPage
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: window.showSettings
                        // Fades and rises 8 px into place (MailMsMotion.dc);
                        // closing is instant.
                        transform: Translate {
                            id: settingsRise
                        }
                        onVisibleChanged: if (visible) settingsIn.restart()
                        ParallelAnimation {
                            id: settingsIn
                            NumberAnimation { target: settingsPage; property: "opacity"; from: 0; to: 1; duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
                            NumberAnimation { target: settingsRise; property: "y"; from: UI.Style.travelSmall; to: 0; duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
                        }
                        readingPane: prefs.readingPane
                        onReadingPaneChanged: prefs.readingPane = readingPane
                        onCloseRequested: window.showSettings = false
                        onAddAccount: addAccount.open()
                        onSignIn: function (accountId) {
                            signInDialog.ask(accountId);
                        }
                        onEditServers: function (accountId) {
                            editAccount.edit(accountId);
                        }
                    }

                    // No account yet.
                    Item {
                        Layout.fillWidth: true
                        Layout.fillHeight: true
                        visible: !MailEngine.hasAccounts && !window.showSettings

                    ColumnLayout {
                        anchors.centerIn: parent
                        width: Math.min(460, parent.width - 48)
                        spacing: 12
                        MailIcon {
                            Layout.alignment: Qt.AlignHCenter
                            name: "mail"
                            size: 56
                            strokeWidth: 1.2
                            color: UI.Style.iconMuted
                        }
                        UI.Label {
                            Layout.alignment: Qt.AlignHCenter
                            text: qsTr("Bring your mail to Wild OS")
                            size: 22
                            font.weight: UI.Style.weightSemiBold
                        }
                        UI.Button {
                            Layout.alignment: Qt.AlignHCenter
                            Layout.topMargin: 8
                            kind: "primary"
                            size: "large"
                            text: qsTr("Add an account")
                            onClicked: addAccount.open()
                        }
                    }
                    }
                }
            }
        }
    }

    AddAccount {
        id: addAccount
    }

    EditAccount {
        id: editAccount
        onSignIn: function (accountId) {
            signInDialog.ask(accountId);
        }
    }

    SweepDialog {
        id: sweepDialog
    }

    // A message dropped on Calendar or Tasks: an event or a task named after
    // it, with who sent it and its text in the notes, as Outlook makes them.
    property string pendingTaskNotes: ""
    function makeFromMessage(app, key) {
        const info = MailEngine.messageInfo(key);
        if (!info.subject && !info.from) {
            return;
        }
        const subject = info.subject || qsTr("(No subject)");
        const body = readingPane.view.key === key && readingPane.view.plainText && !readingPane.view.protection.encrypted ? readingPane.view.plainText : (info.preview || "");
        const notes = qsTr("From: %1").arg(info.from) + "\n" + qsTr("Subject: %1").arg(subject) + "\n\n" + body;
        if (app === "calendar") {
            window.section = "calendar";
            whenLoaded(calendarLoader, page => page.newEvent({ title: subject, notes: notes }));
        } else {
            pendingTaskNotes = notes;
            TasksEngine.addTask(subject, "all", {});
            window.section = "tasks";
        }
    }
    Connections {
        target: TasksEngine
        function onAdded(key) {
            if (window.pendingTaskNotes.length > 0) {
                TasksEngine.setNotes(key, window.pendingTaskNotes);
                window.pendingTaskNotes = "";
            }
        }
    }

    // Quick steps, as in Outlook: named lists of actions run on the selected
    // messages in one click. Kept as JSON; until one is changed Mail offers
    // Outlook's own three.
    Settings {
        id: stepPrefs
        category: "QuickSteps"
        property string steps: ""
    }
    readonly property var defaultQuickSteps: [
        { id: "move", name: qsTr("Move to folder"), actions: [{ type: "move", folder: "" }] },
        { id: "done", name: qsTr("Done"), actions: [{ type: "read" }, { type: "archive" }] },
        { id: "replydelete", name: qsTr("Reply and delete"), actions: [{ type: "reply" }, { type: "delete" }] }
    ]
    readonly property var quickSteps: {
        try {
            return stepPrefs.steps.length > 0 ? JSON.parse(stepPrefs.steps) : defaultQuickSteps;
        } catch (e) {
            return defaultQuickSteps;
        }
    }
    function runQuickStep(step) {
        const keys = MailEngine.selection;
        if (keys.length === 0) {
            toast.show(qsTr("Select a message first."));
            return;
        }
        const account = MailEngine.accountForKey(keys[0]);
        for (const a of step.actions || []) {
            switch (a.type) {
            case "move":
                if (!a.folder) {
                    // Outlook's Move to folder asks where the first time it's
                    // used; here it asks each time, from the same menu as Move.
                    moveMenu.openFor(quickStepsButton);
                    return;
                }
                if (step.accountId && step.accountId !== account) {
                    toast.show(qsTr("%1 moves mail in another account.").arg(step.name));
                    return;
                }
                MailEngine.moveKeys(keys, a.folder);
                return;
            case "categorise":
                if (a.category) {
                    MailEngine.setCategory(keys, a.category, true);
                }
                break;
            case "read":
                MailEngine.setReadKeys(keys, true);
                break;
            case "unread":
                MailEngine.setReadKeys(keys, false);
                break;
            case "flag":
                MailEngine.setFlaggedKeys(keys, true);
                break;
            case "pin":
                keys.forEach(k => MailEngine.togglePin(k));
                break;
            case "reply":
            case "replyAll":
            case "forward":
                window.reply(a.type);
                break;
            case "archive":
                MailEngine.archiveKeys(keys);
                return;
            case "junk":
                MailEngine.junkKeys(keys);
                return;
            case "delete":
                MailEngine.removeKeys(keys);
                return;
            }
        }
    }
    UI.Menu {
        id: quickStepsMenu
        entries: window.quickSteps.map(step => ({ text: step.name, enabled: MailEngine.selection.length > 0, run: () => window.runQuickStep(step) }))
            .concat([
                { separator: true },
                { text: qsTr("New quick step"), icon: "plus", run: () => newStepEditor.edit({}) },
                // Outlook's own starting point for one: tag it, then file it.
                { text: qsTr("Categorise and move…"), icon: "tag", run: () => newStepEditor.edit({ name: qsTr("Categorise and move"),
                    actions: [{ type: "categorise", category: (MailEngine.messages.categories[0] || {}).name || "" }, { type: "move", folder: "" }] }) },
                { text: qsTr("Manage quick steps"), icon: "pencil", run: () => { quickStepsDialog.steps = window.quickSteps; quickStepsDialog.open(); } }
            ])
    }
    QuickStepsDialog {
        id: quickStepsDialog
        onChanged: function (list) {
            stepPrefs.steps = JSON.stringify(list);
            steps = list;
        }
    }
    QuickStepEditor {
        id: newStepEditor
        onSaved: function (step) {
            stepPrefs.steps = JSON.stringify(window.quickSteps.concat([Object.assign({}, step, { id: String(Date.now()) })]));
        }
    }
    SourceDialog {
        id: sourceDialog
    }
    // The Date and Time card opens beside the menu it was chosen from.
    function besideMenu() {
        const host = messageMenu.parent || window.contentItem;
        const p = host.mapToItem(window.contentItem, messageMenu.x + messageMenu.width + 6, messageMenu.y);
        return p;
    }
    DateTimePopup {
        id: snoozePicker
        parent: window.contentItem
        action: qsTr("Snooze")
        needsTime: true
        onChosen: function (when, allDay) {
            MailEngine.snooze(MailEngine.selected, when);
        }
    }
    DateTimePopup {
        id: flagPicker
        parent: window.contentItem
        action: qsTr("Flag")
        needsTime: false
        property var keys: []
        onChosen: function (when, allDay) {
            const due = new Date(when);
            if (allDay) {
                due.setHours(17, 0, 0, 0);
            }
            MailEngine.flagFor(keys, due);
        }
    }

    UI.Menu {
        id: messageMenu
        entries: {
            const k = MailEngine.selected;
            const keys = MailEngine.selection;
            const several = keys.length > 1;
            return several ? [
                { text: qsTr("Mark as read"), run: () => MailEngine.setReadKeys(keys, true) },
                { text: qsTr("Mark as unread"), run: () => MailEngine.setReadKeys(keys, false) },
                { text: qsTr("Categorise"), icon: "tag", submenu: categories.entries(keys) },
                { text: qsTr("Flag"), submenu: flagEntries(keys) },
                { separator: true },
                { text: qsTr("Archive"), run: () => MailEngine.archiveKeys(keys) },
                { text: qsTr("Move to"), submenu: moveEntries() },
                { text: qsTr("Report as junk"), run: () => MailEngine.junkKeys(keys) },
                { separator: true },
                { text: qsTr("Delete %1 messages").arg(keys.length), icon: "delete", danger: true, run: () => MailEngine.removeKeys(keys) }
            ] : [
                { text: qsTr("Open in a new window"), icon: "external", run: () => window.openMessage(k) },
                { separator: true },
                { text: qsTr("Reply"), icon: "back", run: () => window.reply("reply") },
                { text: qsTr("Reply all"), run: () => window.reply("replyAll") },
                { text: qsTr("Forward"), icon: "forward", run: () => window.reply("forward") },
                { separator: true },
                { text: qsTr("Read or unread"), run: () => MailEngine.toggleRead(k) },
                { text: qsTr("Categorise"), icon: "tag", submenu: categories.entries([k]) },
                { text: qsTr("Flag"), submenu: flagEntries([k]) },
                { text: qsTr("Snooze"), icon: "clock", submenu: snoozeEntries() },
                { text: qsTr("Pin"), icon: "pin", run: () => MailEngine.togglePin(k) },
                window.muteEntry(k),
                { separator: true },
                { text: qsTr("Archive"), run: () => MailEngine.archiveKeys([k]) },
                { text: qsTr("Move to"), submenu: moveEntries() },
                { text: MailEngine.folderRole === "junk" ? qsTr("Not junk") : qsTr("Report as junk"), run: () => MailEngine.folderRole === "junk" ? MailEngine.notJunk(k) : MailEngine.reportJunk(k) },
                { separator: true },
                { text: qsTr("Sweep…"), icon: "brush", run: () => sweepDialog.ask(k) },
                { text: qsTr("Block sender"), icon: "shield-alert", run: () => MailEngine.blockSender(k) },
                { text: qsTr("Never block sender"), run: () => MailEngine.neverBlockSender(k) },
                ...(!Focused.active ? [] : Focused.isOther(k) ? [{ text: qsTr("Always move to Focused"), run: () => Focused.alwaysMove(k, false) }]
                    : [{ text: qsTr("Always move to Other"), run: () => Focused.alwaysMove(k, true) }]),
                { separator: true },
                { text: qsTr("Find in this message"), shortcut: "F4", enabled: readingPane.hasMessage, run: () => readingPane.openFind() },
                ...(readingPane.view.key === k && readingPane.view.offersKey ? [{ text: qsTr("Add the sender's key"), icon: "key", run: () => { keyAdder.active = true; keyAdder.item.keys.offer(readingPane.view.offeredKey()); } }] : []),
                { text: qsTr("View message source"), icon: "code", run: () => sourceDialog.ask(k) },
                { text: qsTr("Print"), icon: "printer", shortcut: "Ctrl+P", enabled: readingPane.hasMessage, run: () => readingPane.print() },
                { separator: true },
                { text: qsTr("Delete"), icon: "delete", danger: true, run: () => MailEngine.removeKeys([k]) }
            ];
        }
    }

    // Asked again when mutedConversations changes. Run once the menu has
    // closed: that change makes its rows anew, and a menu whose row went
    // while being clicked stayed open.
    function muteEntry(key) {
        return MailEngine.mutedConversations.length > 0 && MailEngine.isMuted(key)
            ? { text: qsTr("Unmute conversation"), run: () => Qt.callLater(MailEngine.unmuteConversation, key) }
            : { text: qsTr("Mute conversation"), enabled: MailEngine.canMute(key), run: () => Qt.callLater(MailEngine.muteConversation, key) };
    }

    // Made the first time a key is added from a message.
    Loader {
        id: keyAdder
        active: false
        sourceComponent: Item {
            readonly property alias keys: ring
            KeyRing {
                id: ring
                onSaid: text => keyOffer.failed(text)
                onKept: {
                    toast.show(qsTr("Added. Mark it as checked in Settings once you've compared the fingerprint."));
                    readingPane.view.reload();
                }
            }
            KeyOffer {
                id: keyOffer
                keys: ring
                parent: window.contentItem
            }
        }
    }

    function snoozeEntries() {
        const at = choice => Formats.time(snoozeUntil(choice));
        return [
            { text: qsTr("Later today"), shortcut: at("later"), run: () => MailEngine.snooze(MailEngine.selected, snoozeUntil("later")) },
            { text: qsTr("Tomorrow"), shortcut: at("tomorrow"), run: () => MailEngine.snooze(MailEngine.selected, snoozeUntil("tomorrow")) },
            { text: qsTr("This weekend"), shortcut: Formats.names().dayName(snoozeUntil("weekend").getDay(), Locale.ShortFormat) + " " + at("weekend"), run: () => MailEngine.snooze(MailEngine.selected, snoozeUntil("weekend")) },
            { text: qsTr("Next week"), shortcut: Formats.names().dayName(snoozeUntil("week").getDay(), Locale.ShortFormat) + " " + at("week"), run: () => MailEngine.snooze(MailEngine.selected, snoozeUntil("week")) },
            { separator: true },
            { text: qsTr("Choose a date"), icon: "clock", run: () => { const p = besideMenu(); snoozePicker.ask(snoozeUntil("tomorrow"), true, p.x, p.y); } }
        ];
    }
    // Outlook's follow-up dates. The flag is due at the end of the working
    // day it names, and the message shows in Tasks on that day.
    function flagDay(choice) {
        const d = new Date();
        if (choice === "tomorrow") {
            d.setDate(d.getDate() + 1);
        } else if (choice === "thisweek") {
            d.setDate(d.getDate() + Math.max(0, 5 - d.getDay()));
        } else if (choice === "nextweek") {
            d.setDate(d.getDate() + ((8 - d.getDay()) % 7 || 7));
        }
        d.setHours(17, 0, 0, 0);
        return d;
    }
    function flagEntries(keys) {
        return [
            { header: qsTr("Flag") },
            { text: qsTr("Today"), run: () => MailEngine.flagFor(keys, flagDay("today")) },
            { text: qsTr("Tomorrow"), run: () => MailEngine.flagFor(keys, flagDay("tomorrow")) },
            { text: qsTr("This week"), run: () => MailEngine.flagFor(keys, flagDay("thisweek")) },
            { text: qsTr("Next week"), run: () => MailEngine.flagFor(keys, flagDay("nextweek")) },
            { text: qsTr("No date"), run: () => MailEngine.flagFor(keys, new Date(NaN)) },
            { text: qsTr("Custom…"), run: () => { const p = besideMenu(); flagPicker.keys = keys; flagPicker.ask(flagDay("tomorrow"), false, p.x, p.y); } },
            { separator: true },
            { text: qsTr("Mark complete"), icon: "check", run: () => MailEngine.completeFlag(keys) },
            { text: qsTr("Clear flag"), run: () => MailEngine.clearFlag(keys) }
        ];
    }
    function moveEntries() {
        const account = MailEngine.accountForKey(MailEngine.selected);
        const here = MailEngine.selected.split("\x1f")[1];
        return MailEngine.moveTargets(account).filter(f => f.fullName !== here).map(f => ({ text: "    ".repeat(Math.max(0, f.depth)) + f.name, run: () => MailEngine.moveKeys(MailEngine.selection, f.fullName) }));
    }

    // Where the right-clicked folder can go: the top of its account, or any
    // folder that isn't it or inside it.
    function folderMoveEntries() {
        const from = folderMenu.fullName;
        const parentOf = from.lastIndexOf("/") >= 0 ? from.slice(0, from.lastIndexOf("/")) : "";
        const out = [{ text: qsTr("Top level"), enabled: parentOf !== "", run: () => MailEngine.moveFolder(folderMenu.accountId, from, "") }];
        for (const f of MailEngine.moveTargets(folderMenu.accountId)) {
            if (f.fullName === from || f.fullName.startsWith(from + "/")) {
                continue;
            }
            out.push({ text: "    ".repeat(Math.max(0, f.depth)) + f.name, enabled: f.fullName !== parentOf,
                       run: () => MailEngine.moveFolder(folderMenu.accountId, from, f.fullName) });
        }
        return out;
    }

    UI.Menu {
        id: folderMenu
        property string accountId
        property string fullName
        property string name
        property string role
        readonly property bool special: role !== "folder"
        entries: [
            { text: qsTr("Mark all as read"), run: () => MailEngine.markFolderRead(folderMenu.accountId, folderMenu.fullName) },
            { text: qsTr("Empty folder"), visible: true, enabled: role === "trash" || role === "junk", run: () => emptyConfirm.ask(folderMenu.accountId, folderMenu.fullName, folderMenu.name) },
            { separator: true },
            { text: MailEngine.isFavourite(folderMenu.accountId, folderMenu.fullName) ? qsTr("Remove from Favourites") : qsTr("Add to Favourites"), icon: "star",
              run: () => MailEngine.setFavourite(folderMenu.accountId, folderMenu.fullName, !MailEngine.isFavourite(folderMenu.accountId, folderMenu.fullName)) },
            { text: qsTr("New subfolder"), icon: "plus", run: () => newFolderDialog.ask(folderMenu.accountId, folderMenu.fullName) },
            { separator: true },
            { text: qsTr("Create new folder"), icon: "new-folder", run: () => newFolderDialog.ask(folderMenu.accountId, "") },
            { text: qsTr("Rename"), enabled: !special, run: () => renameDialog.ask(folderMenu.accountId, folderMenu.fullName, folderMenu.name) },
            { text: qsTr("Move"), enabled: !special, submenu: folderMoveEntries() },
            { text: qsTr("Delete folder"), icon: "delete", danger: true, enabled: !special, run: () => deleteFolderConfirm.ask(folderMenu.accountId, folderMenu.fullName, folderMenu.name) }
        ]
    }

    UI.Dialog {
        id: renameDialog
        property string accountId
        property string fullName
        function ask(account, full, name) {
            accountId = account;
            fullName = full;
            renameField.text = name;
            open();
            renameField.forceActiveFocus();
            renameField.selectAll();
        }
        title: qsTr("Rename folder")
        UI.TextField {
            id: renameField
            Layout.fillWidth: true
            onAccepted: renameButton.clicked()
        }
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: renameDialog.close()
            },
            UI.Button {
                id: renameButton
                kind: "primary"
                text: qsTr("Rename")
                enabled: renameField.text.trim().length > 0 && renameField.text.indexOf("/") < 0
                onClicked: {
                    MailEngine.renameFolder(renameDialog.accountId, renameDialog.fullName, renameField.text);
                    renameDialog.close();
                }
            }
        ]
    }

    UI.Dialog {
        id: deleteFolderConfirm
        property string accountId
        property string fullName
        property string name
        function ask(account, full, n) {
            accountId = account;
            fullName = full;
            name = n;
            open();
        }
        title: qsTr("Delete %1?").arg(name)
        text: qsTr("The folder and the mail in it are deleted from your email provider too. This can't be undone.")
        iconName: "warning"
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: deleteFolderConfirm.close()
            },
            UI.Button {
                kind: "primary"
                danger: true
                text: qsTr("Delete folder")
                onClicked: {
                    MailEngine.deleteFolder(deleteFolderConfirm.accountId, deleteFolderConfirm.fullName);
                    deleteFolderConfirm.close();
                }
            }
        ]
    }

    UI.Dialog {
        id: emptyConfirm
        property string accountId
        property string fullName
        property string name
        function ask(account, full, n) {
            accountId = account;
            fullName = full;
            name = n;
            open();
        }
        title: qsTr("Empty %1?").arg(name)
        text: qsTr("Everything in it is deleted for good, from your email provider too.")
        iconName: "warning"
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: emptyConfirm.close()
            },
            UI.Button {
                kind: "primary"
                danger: true
                text: qsTr("Empty")
                onClicked: {
                    MailEngine.emptyFolder(emptyConfirm.accountId, emptyConfirm.fullName);
                    emptyConfirm.close();
                }
            }
        ]
    }

    UI.Menu {
        id: snoozeMenu
        entries: window.snoozeEntries()
    }
    UI.Menu {
        id: categoriseMenu
        entries: categories.entries(MailEngine.selection)
    }
    Categories {
        id: categories
    }
    UI.Menu {
        id: moveMenu
        function openFor(item) {
            entries = window.moveEntries();
            popup(item, 0, item.height + 4);
        }
    }
    UI.Menu {
        id: viewFilterMenu
        entries: [
            { text: qsTr("All"), radio: true, checked: MailEngine.messages.filter === "all", run: () => MailEngine.messages.filter = "all" },
            { text: qsTr("Unread"), radio: true, checked: MailEngine.messages.filter === "unread", run: () => MailEngine.messages.filter = "unread" },
            { text: qsTr("Flagged"), radio: true, checked: MailEngine.messages.filter === "flagged", run: () => MailEngine.messages.filter = "flagged" },
            { text: qsTr("Has attachments"), radio: true, checked: MailEngine.messages.filter === "attachments", run: () => MailEngine.messages.filter = "attachments" }
        ]
    }

    LinkConfirm {
        id: linkConfirm
    }

    UI.Dialog {
        id: newFolderDialog
        property string accountId
        property string parentFullName
        function ask(id, parent) {
            accountId = id;
            parentFullName = parent || "";
            folderName.text = "";
            open();
            folderName.forceActiveFocus();
        }
        title: parentFullName.length > 0 ? qsTr("New subfolder") : qsTr("Create new folder")
        UI.TextField {
            id: folderName
            Layout.fillWidth: true
            placeholderText: qsTr("Folder name")
            onAccepted: createButton.clicked()
        }
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: newFolderDialog.close()
            },
            UI.Button {
                id: createButton
                kind: "primary"
                text: qsTr("Create")
                enabled: folderName.text.trim().length > 0
                onClicked: {
                    MailEngine.createFolder(newFolderDialog.accountId, folderName.text, newFolderDialog.parentFullName);
                    newFolderDialog.close();
                }
            }
        ]
    }

    UI.Dialog {
        id: signInDialog
        property string accountId
        // An account signed in with Google or Microsoft signs in again on
        // their page.
        property string googleAccount
        property string microsoftAccount
        function ask(id) {
            const account = MailEngine.account(id);
            if (account.auth === "google") {
                googleAccount = id;
                GoogleSignIn.start(account.email);
                toast.show(qsTr("Sign in on Google's page in your browser."));
                return;
            }
            if (account.auth === "microsoft") {
                microsoftAccount = id;
                MicrosoftSignIn.start(account.email);
                toast.show(qsTr("Sign in on Microsoft's page in your browser."));
                return;
            }
            accountId = id;
            signInPassword.text = "";
            open();
            signInPassword.forceActiveFocus();
        }
        title: qsTr("Sign in again")
        text: qsTr("Type the password for %1. For Gmail, iCloud, Yahoo and Fastmail, that's an app password.").arg(MailEngine.account(accountId).email || "")
        UI.TextField {
            id: signInPassword
            Layout.fillWidth: true
            revealable: true
            onAccepted: signInButton.clicked()
        }
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: signInDialog.close()
            },
            UI.Button {
                id: signInButton
                kind: "primary"
                text: qsTr("Sign in")
                enabled: signInPassword.text.length > 0
                onClicked: {
                    MailEngine.signInAgain(signInDialog.accountId, signInPassword.text);
                    signInPassword.text = "";
                    signInDialog.close();
                }
            }
        ]
    }

    UI.Dialog {
        id: shortcutsDialog
        title: qsTr("Keyboard shortcuts")
        text: qsTr("New mail: Ctrl+N\nReply: Ctrl+R\nReply all: Ctrl+Shift+R\nForward: Ctrl+Shift+F\nSend: Ctrl+Enter\nSearch: Ctrl+E\nMark as read: Ctrl+Q\nMark as unread: Ctrl+U\nArchive: Backspace\nDelete: Delete\nCheck for new mail: F5, Ctrl+M\nPrint: Ctrl+P\nMove an account up or down: Alt+Up, Alt+Down")
        buttons: [
            UI.Button {
                kind: "primary"
                text: qsTr("Close")
                onClicked: shortcutsDialog.close()
            }
        ]
    }

    // The bars and notes at the foot of the window, one above another with
    // a gap, sliding up and down as one comes or goes rather than sitting
    // on top of each other.
    Column {
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        spacing: 8
        z: 60
        move: Transition {
            NumberAnimation {
                properties: "y"
                duration: UI.Style.motionNormal
                easing: UI.Style.easeOut
            }
        }

        Item {
            anchors.horizontalCenter: parent.horizontalCenter
            width: toast.width
            height: toast.height
            // Not toast.visible, which is false for as long as this hides it.
            visible: toast.opacity > 0

            // The shared toast draws no shadow of its own.
            UI.BoxShadow {
                anchors.fill: parent
                radius: toast.radius
                cutOut: true
                surfaceColor: UI.Style.glassMenu
                color: UI.Style.shadowFlyout
                verticalOffset: 8
                blurMax: 24
                opacity: toast.opacity
                transform: Translate {
                    y: (1 - toast.opacity) * UI.Style.travelSmall
                }
            }
            UI.Toast {
                id: toast
                onActionClicked: MailEngine.undo()
            }
        }

        UndoBar {
            id: undoBar
            anchors.horizontalCenter: parent.horizontalCenter
        }

        SendingBar {
            id: sendingBar
            anchors.horizontalCenter: parent.horizontalCenter
            onUndo: {
                // Sent from a window of its own: that window comes back with it.
                if (window.sendingFrom) {
                    const w = window.sendingFrom;
                    window.sendingFrom = null;
                    if (w.pane.composer.undoSend()) {
                        w.backFromUndo();
                    } else {
                        toast.show(qsTr("It had already gone."));
                    }
                    return;
                }
                // Another new message already open keeps its place; the stopped
                // one waits in Drafts.
                if (window.composing) {
                    toast.show(composePane.composer.undoSendToDrafts() ? qsTr("Sending stopped. The message is in Drafts.") : qsTr("It had already gone."));
                    return;
                }
                window.section = "mail";
                window.showSettings = false;
                window.inlineReply = false;
                window.composing = true;
                if (!composePane.composer.undoSend()) {
                    window.composing = false;
                    toast.show(qsTr("It had already gone."));
                }
            }
        }
    }

    // Ctrl Z puts back the last of the ten most recent moves and deletes;
    // in a text box it undoes typing as usual.
    Shortcut {
        sequences: [StandardKey.Undo]
        enabled: window.section === "mail" && !window.composing && !window.showSettings && MailEngine.canUndo
            && !(window.activeFocusItem && window.activeFocusItem.hasOwnProperty("selectByMouse"))
        onActivated: {
            undoBar.shown = false;
            MailEngine.undo();
        }
    }

    Component.onCompleted: {
        showSection(prefs.section);
        if (MailEngine.hasAccounts) {
            MailEngine.openLastFolder();
        }
    }
}
