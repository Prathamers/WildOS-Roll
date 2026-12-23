import QtCore
import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Dialogs
import QtQuick.Layouts
import QtQuick.Templates as T
import WildOS.Mail
import WildOS.UI as UI
import "Formats.js" as Formats

// Writing a message, in the reading pane's place (MailMsCompose.dc and the
// Mail additions board): New message and its close, From, To, Cc, Bcc and
// Reply to with suggestions as an address is typed, Subject, the formatting
// bar, the words, the message being answered under them, the
// photo-location promise, and Send (with Schedule send on its arrow) and
// Discard at the foot.
Rectangle {
    id: pane

    readonly property alias composer: composer
    // Every address there is to send from: each account's own, then its
    // extra From addresses.
    readonly property var fromChoices: {
        const out = [];
        for (const a of MailEngine.accounts) {
            MailEngine.fromAddresses(a.id).forEach((address, i) => out.push({ accountId: a.id, address: address, index: i, text: address }));
        }
        return out;
    }
    readonly property string currentFrom: composer.fromAddress.length > 0 ? composer.fromAddress : (MailEngine.fromAddresses(composer.accountId)[0] || "")
    // The address alone, as the board shows it; the name goes with it.
    readonly property string shownFrom: {
        const m = currentFrom.match(/<([^>]+)>/);
        return m ? m[1] : currentFrom;
    }
    readonly property alias formatter: formatter
    property bool showCc: false
    property bool showBcc: false
    property bool showReplyTo: false
    // The colours the text colour and highlight buttons show and put on
    // next, as Outlook's remember the last one picked.
    property color textColour: "#d9534f"
    property color highlightColour: "#ffe9a8"

    // In the main window the message can move to a window of its own.
    property bool canPopOut: false
    // A reply written inside the reading pane, over the message it answers,
    // which stays in view under it: no title and no quoted copy.
    property bool inlineMode: false
    // The height everything needs with the words written so far, for the
    // reading pane to give it.
    readonly property real naturalHeight: layout.implicitHeight

    signal closed()
    signal popOut()
    signal problem(string text)
    signal sentMessage()
    // Sent with Undo: the window shows the Sending bar for these seconds.
    signal sentWithUndo(string name, int seconds)
    // Scheduled: when it goes, already worded ("Tue 12 Nov 08:00").
    signal scheduled(string when)
    // No signature to put in yet: the window opens Settings to make one.
    signal needsSignature()

    radius: UI.Style.radiusPanel
    color: MailStyle.pane
    border.width: 1
    border.color: UI.Style.borderSubtle
    clip: true

    // True while start() fills the fields, so filling them isn't taken for
    // writing and no empty draft is saved.
    property bool filling: false
    // The words the message opened with. Spelling underlines and other
    // formatting change the document without changing them, and a reply
    // nobody wrote in must not be filed in Drafts.
    property string openedWith: ""
    property bool written: false
    function wordsChanged() {
        if (filling) {
            return;
        }
        if (!written) {
            if (formatter.plainText() === openedWith) {
                return;
            }
            written = true;
        }
        composer.touch();
    }

    function start(data) {
        filling = true;
        composer.start(data || {});
        to.setText(composer.to);
        cc.setText(composer.cc);
        bcc.setText(composer.bcc);
        replyToField.setText(composer.replyTo);
        showCc = composer.cc.length > 0;
        showBcc = composer.bcc.length > 0;
        showReplyTo = composer.replyTo.length > 0;
        subject.text = composer.subject;
        editor.text = "";
        if (data && data.body) {
            editor.text = data.body;
        } else if (composer.bodyHtml.length > 0) {
            editor.text = composer.bodyHtml;
        } else if (composer.bodyText.length > 0) {
            editor.text = composer.bodyText.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/\n/g, "<br>");
        }
        openedWith = formatter.plainText();
        written = false;
        filling = false;
        spelling.reload();
        if (to.people.length === 0) {
            to.forceActiveFocus();
        } else {
            editor.forceActiveFocus();
            editor.cursorPosition = 0;
        }
    }
    // Takes over what another pane was writing, as Pop out moves it here:
    // the words where they were, the draft carrying on.
    function adopt(other) {
        other.sync();
        const at = other.cursorAt;
        filling = true;
        composer.takeOver(other.composer);
        to.setText(composer.to);
        cc.setText(composer.cc);
        bcc.setText(composer.bcc);
        replyToField.setText(composer.replyTo);
        showCc = other.showCc || composer.cc.length > 0;
        showBcc = other.showBcc || composer.bcc.length > 0;
        showReplyTo = other.showReplyTo || composer.replyTo.length > 0;
        subject.text = composer.subject;
        editor.text = composer.bodyHtml;
        openedWith = other.written ? "" : formatter.plainText();
        written = other.written;
        filling = false;
        spelling.reload();
        editor.forceActiveFocus();
        editor.cursorPosition = Math.min(at, editor.length);
    }
    readonly property int cursorAt: editor.cursorPosition
    function sync() {
        composer.to = to.text;
        composer.cc = cc.text;
        composer.bcc = bcc.text;
        composer.replyTo = showReplyTo ? replyToField.text : "";
        composer.subject = subject.text;
        composer.bodyHtml = formatter.html();
        composer.bodyText = formatter.plainText();
    }
    function send() {
        sync();
        const seconds = sendPrefs.undoSend;
        const name = pane.firstRecipient();
        if (seconds > 0 ? composer.sendWithUndo(seconds) : composer.send()) {
            if (seconds > 0) {
                pane.sentWithUndo(name, seconds);
            } else {
                pane.sentMessage();
            }
            pane.closed();
        }
    }
    function sendAt(when) {
        sync();
        if (composer.sendAt(when)) {
            pane.scheduled(Formats.dayAndShortDate(when) + " " + Formats.time(when));
            pane.closed();
        }
    }
    // Back from Undo send: the message as it was, a draft again.
    function restore() {
        filling = true;
        to.setText(composer.to);
        cc.setText(composer.cc);
        bcc.setText(composer.bcc);
        replyToField.setText(composer.replyTo);
        showCc = composer.cc.length > 0;
        showBcc = composer.bcc.length > 0;
        showReplyTo = composer.replyTo.length > 0;
        subject.text = composer.subject;
        editor.text = composer.bodyHtml.length > 0 ? composer.bodyHtml
            : composer.bodyText.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/\n/g, "<br>");
        written = true;
        filling = false;
        editor.forceActiveFocus();
    }
    // "Maya Price" for the Sending bar: the first person it goes to.
    function firstRecipient() {
        const first = (to.people[0] || cc.people[0] || bcc.people[0] || "");
        return to.nameOf(first);
    }
    // The next morning, afternoon or Monday at the given hour, as Outlook's
    // Schedule send offers them.
    function nextAt(days, hour) {
        const d = new Date();
        d.setDate(d.getDate() + days);
        d.setHours(hour, 0, 0, 0);
        return d;
    }
    function daysToMonday() {
        const day = new Date().getDay();
        return ((8 - day) % 7) || 7;
    }
    function close() {
        sync();
        composer.flushDraft();
        pane.closed();
    }
    // Another message picked while replying: the reply is filed in Drafts
    // and set aside under the message it answers, until that is picked again.
    function park(key) {
        sync();
        composer.park(key);
        pane.closed();
    }
    function resume(key) {
        if (!composer.resume(key)) {
            return false;
        }
        restore();
        return true;
    }
    function attach() {
        fileDialog.open();
    }
    // Opens the spelling menu for a misspelt word at this place in the
    // text, and says whether there was one. A click has to be on the word
    // itself: the place nearest a click in empty space doesn't count.
    function spellingMenu(position, x, y, clicked) {
        const found = spelling.wordAt(position);
        if (found.word === undefined) {
            return false;
        }
        if (clicked) {
            const from = editor.positionToRectangle(found.start);
            const until = editor.positionToRectangle(found.end);
            if (y < from.y || y > until.y + until.height || (from.y === until.y && (x < from.x - 2 || x > until.x + 2))) {
                return false;
            }
        }
        spellMenu.found = found;
        editor.forceActiveFocus(Qt.PopupFocusReason);
        spellMenu.popup(editor, x, y);
        return true;
    }

    Composer {
        id: composer
        onProblem: function (text) {
            pane.problem(text);
        }
        onRestored: pane.restore()
        // The fields only hold what the editor had when last copied, so the
        // draft is built from what is typed now.
        onAboutToSave: pane.sync()
    }

    // Save, as in Outlook: files the draft now, written in or not.
    Shortcut {
        sequences: [StandardKey.Save]
        enabled: pane.visible
        onActivated: {
            pane.written = true;
            composer.touch();
            composer.flushDraft();
        }
    }

    // The account's signature with its formatting where the cursor is.
    function insertSignature() {
        const reply = composer.inReplyTo.length > 0 || composer.quote.length > 0;
        const html = MailEngine.signatureHtml(composer.accountId, reply);
        if (html.trim().length === 0) {
            pane.needsSignature();
            return;
        }
        formatter.insertHtml("<br>" + html);
        composer.touch();
        editor.forceActiveFocus();
    }

    // Settings > Layout > Undo send, shared with the settings page.
    Settings {
        id: sendPrefs
        category: "Mail"
        property int undoSend: 10
    }

    UI.Menu {
        id: scheduleMenu
        entries: [
            { header: qsTr("Schedule send") },
            { text: qsTr("Tomorrow morning"), shortcut: Formats.time(pane.nextAt(1, 8)), run: () => pane.sendAt(pane.nextAt(1, 8)) },
            { text: qsTr("Tomorrow afternoon"), shortcut: Formats.time(pane.nextAt(1, 13)), run: () => pane.sendAt(pane.nextAt(1, 13)) },
            { text: qsTr("Monday morning"), shortcut: Formats.time(pane.nextAt(pane.daysToMonday(), 8)), run: () => pane.sendAt(pane.nextAt(pane.daysToMonday(), 8)) },
            { separator: true },
            { text: qsTr("Custom time"), icon: "clock", run: () => customTime.ask(qsTr("Schedule send"), pane.nextAt(1, 9), true) }
        ]
    }

    DueDialog {
        id: customTime
        needsTime: true
        onChosen: function (when) {
            if (when.getTime() <= Date.now()) {
                pane.problem(qsTr("Pick a time that hasn't passed yet."));
                return;
            }
            pane.sendAt(when);
        }
    }

    readonly property var fonts: ["Albert Sans", "Arial", "Georgia", "Times New Roman", "Courier New", "Verdana"]
    readonly property var sizes: [8, 9, 10, 11, 12, 14, 16, 18, 20, 24, 28, 36]

    UI.Menu {
        id: fontMenu
        minimumWidth: 180
        entries: pane.fonts.map(f => ({ text: f, radio: true, checked: (formatter.fontFamily || "Albert Sans") === f, run: () => { formatter.setFontFamily(f); editor.forceActiveFocus(); } }))
    }
    UI.Menu {
        id: sizeMenu
        minimumWidth: 90
        entries: pane.sizes.map(n => ({ text: String(n), radio: true, checked: (formatter.pointSize || 11) === n, run: () => { formatter.setPointSize(n); editor.forceActiveFocus(); } }))
    }
    UI.Menu {
        id: colourMenu
        minimumWidth: 160
        readonly property var colours: [
            { text: qsTr("Black"), value: "#1c1e24" }, { text: qsTr("Grey"), value: "#5f6470" }, { text: qsTr("Red"), value: "#d9534f" },
            { text: qsTr("Orange"), value: "#c98a12" }, { text: qsTr("Green"), value: "#3a9d6a" }, { text: qsTr("Blue"), value: "#2f5fd6" },
            { text: qsTr("Purple"), value: "#8a5bd6" }
        ]
        entries: colours.map(c => ({ text: c.text, run: () => { pane.textColour = c.value; formatter.setColour(c.value); editor.forceActiveFocus(); } }))
    }
    UI.Menu {
        id: highlightMenu
        minimumWidth: 160
        readonly property var colours: [
            { text: qsTr("Yellow"), value: "#ffe9a8" }, { text: qsTr("Green"), value: "#cdeccf" }, { text: qsTr("Blue"), value: "#cfe0fb" },
            { text: qsTr("Pink"), value: "#f9d3e0" }, { text: qsTr("Grey"), value: "#e2e4ea" }
        ]
        entries: colours.map(c => ({ text: c.text, run: () => { pane.highlightColour = c.value; formatter.setHighlight(c.value); editor.forceActiveFocus(); } }))
            .concat([{ separator: true }, { text: qsTr("No highlight"), run: () => { formatter.setHighlight("transparent"); editor.forceActiveFocus(); } }])
    }
    UI.Menu {
        id: tableMenu
        minimumWidth: 160
        entries: [[2, 2], [2, 3], [3, 3], [4, 3], [5, 4]].map(t => ({ text: qsTr("%1 by %2").arg(t[1]).arg(t[0]), run: () => { formatter.insertTable(t[0], t[1]); editor.forceActiveFocus(); } }))
    }
    UI.Menu {
        id: templateMenu
        minimumWidth: 240
        property var list: composer.templates()
        Connections {
            target: composer
            function onTemplatesChanged() {
                templateMenu.list = composer.templates();
            }
        }
        entries: [{ header: qsTr("Templates") }]
            .concat(list.map(t => ({ text: t.name, icon: "template", run: () => pane.useTemplate(t) })))
            .concat(list.length > 0 ? [{ text: qsTr("Remove a template"), submenu: list.map(t => ({ text: t.name, run: () => composer.removeTemplate(t.id) })) }] : [])
            .concat([{ separator: true }, { text: qsTr("Save this message as a template"), icon: "plus", run: () => templateDialog.ask() }])
    }
    UI.Menu {
        id: optionsMenu
        minimumWidth: 240
        entries: [
            { header: qsTr("Importance") },
            { text: qsTr("High importance"), icon: "importance-high", checked: composer.importance === "high", run: () => { composer.importance = composer.importance === "high" ? "" : "high"; composer.touch(); } },
            { text: qsTr("Low importance"), icon: "importance-low", checked: composer.importance === "low", run: () => { composer.importance = composer.importance === "low" ? "" : "low"; composer.touch(); } },
            { separator: true },
            { text: qsTr("Request a read receipt"), checked: composer.readReceipt, run: () => { composer.readReceipt = !composer.readReceipt; composer.touch(); } },
            { text: qsTr("Request a delivery receipt"), checked: composer.deliveryReceipt, run: () => { composer.deliveryReceipt = !composer.deliveryReceipt; composer.touch(); } },
            { separator: true },
            { text: qsTr("Show Reply to"), checked: pane.showReplyTo, run: () => { pane.showReplyTo = !pane.showReplyTo; if (pane.showReplyTo) replyToField.forceActiveFocus(); } }
        ]
    }

    function useTemplate(t) {
        if (subject.text.trim().length === 0 && (t.subject || "").length > 0) {
            subject.text = t.subject;
        }
        formatter.insertHtml(t.html);
        composer.touch();
        editor.forceActiveFocus();
    }

    UI.Dialog {
        id: templateDialog
        title: qsTr("Save as a template")
        text: qsTr("Templates keep this message's words and subject, ready to put in a new one.")
        function ask() {
            templateName.text = subject.text;
            open();
            templateName.forceActiveFocus();
            templateName.selectAll();
        }
        UI.TextField {
            id: templateName
            Layout.fillWidth: true
            placeholderText: qsTr("Template name")
            onAccepted: if (text.trim().length > 0) saveTemplateButton.clicked()
        }
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: templateDialog.close()
            },
            UI.Button {
                id: saveTemplateButton
                kind: "primary"
                text: qsTr("Save")
                enabled: templateName.text.trim().length > 0
                onClicked: {
                    composer.saveTemplate(templateName.text, subject.text, formatter.html());
                    templateDialog.close();
                    editor.forceActiveFocus();
                }
            }
        ]
    }

    UI.Dialog {
        id: linkDialog
        title: qsTr("Insert link")
        UI.TextField {
            id: linkUrl
            Layout.fillWidth: true
            placeholderText: "https://"
            onAccepted: if (text.trim().length > 0) insertLinkButton.clicked()
        }
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: linkDialog.close()
            },
            UI.Button {
                id: insertLinkButton
                kind: "primary"
                text: qsTr("Insert")
                enabled: linkUrl.text.trim().length > 0
                onClicked: {
                    let u = linkUrl.text.trim();
                    if (!/^[a-z]+:/i.test(u)) {
                        u = "https://" + u;
                    }
                    formatter.insertLink(u, "");
                    linkUrl.text = "";
                    linkDialog.close();
                    editor.forceActiveFocus();
                }
            }
        ]
    }

    FileDialog {
        id: pictureDialog
        title: qsTr("Insert a picture")
        nameFilters: [qsTr("Pictures (*.png *.jpg *.jpeg *.gif *.webp *.bmp)")]
        onAccepted: {
            formatter.insertPicture(selectedFile, 600);
            editor.forceActiveFocus();
        }
    }

    EmojiPicker {
        id: emojiPicker
        parent: emojiButton
        x: 0
        y: emojiButton.height + 4
        onPicked: function (emoji) {
            formatter.insertText(emoji);
            editor.forceActiveFocus();
        }
    }

    Formatter {
        id: formatter
        document: editor.textDocument
        selectionStart: editor.selectionStart
        selectionEnd: editor.selectionEnd
        cursorPosition: editor.cursorPosition
    }

    // Follows Settings > Typing: on when "Check spelling" is, in the
    // language chosen there.
    SpellCheck {
        id: spelling
        document: editor.textDocument
        cursorPosition: editor.cursorPosition
        color: UI.Style.danger
    }

    UI.Menu {
        id: spellMenu
        property var found: ({})
        entries: {
            const f = spellMenu.found;
            const list = (f.suggestions || []).map(s => ({ text: s, bold: true, run: () => spelling.replace(f.start, f.end, s) }));
            if (list.length === 0) {
                list.push({ text: qsTr("No suggestions"), enabled: false });
            }
            return list.concat([
                { separator: true },
                { text: qsTr("Add to dictionary"), icon: "plus", run: () => spelling.learn(f.word) },
                { text: qsTr("Ignore"), run: () => spelling.ignore(f.word) }
            ]);
        }
        // Typing carries on where it was, unless the click that closed the
        // menu went to another field.
        onClosed: {
            const w = editor.Window.window;
            const now = w ? w.activeFocusItem : null;
            if (!editor.activeFocus && (!now || now === w.contentItem)) {
                editor.forceActiveFocus(Qt.PopupFocusReason);
            }
        }
    }

    FileDialog {
        id: fileDialog
        title: qsTr("Attach files")
        fileMode: FileDialog.OpenFiles
        onAccepted: {
            for (const f of selectedFiles) {
                composer.addAttachment(f);
            }
        }
    }

    ColumnLayout {
        id: layout
        anchors.fill: parent
        spacing: 0

        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 22
            Layout.rightMargin: 22
            Layout.topMargin: 12
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                Layout.bottomMargin: 4
                spacing: 8

                UI.Label {
                    Layout.fillWidth: true
                    text: pane.inlineMode ? "" : qsTr("New message")
                    size: 15
                    font.weight: UI.Style.weightMedium
                    elide: Text.ElideRight
                }
                UI.IconButton {
                    visible: pane.canPopOut
                    iconName: "external"
                    iconSize: 14
                    tip: qsTr("Pop out")
                    implicitWidth: 30
                    implicitHeight: 30
                    onClicked: pane.popOut()
                }
                UI.IconButton {
                    iconName: "close"
                    iconSize: 14
                    tip: qsTr("Close and keep the draft")
                    implicitWidth: 30
                    implicitHeight: 30
                    onClicked: pane.close()
                }
            }

            // From, with a choice when there is more than one account.
            Item {
                Layout.fillWidth: true
                implicitHeight: 40

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: UI.Style.borderSubtle
                }
                UI.Label {
                    x: 4
                    width: 56
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("From")
                    size: 13
                    color: UI.Style.inkMuted
                }
                MouseArea {
                    id: fromArea
                    x: 70
                    width: Math.min(fromRow.implicitWidth + 8, parent.width - 74)
                    height: parent.height
                    enabled: pane.fromChoices.length > 1
                    activeFocusOnTab: enabled
                    cursorShape: enabled ? Qt.PointingHandCursor : Qt.ArrowCursor
                    Accessible.role: Accessible.ComboBox
                    Accessible.name: qsTr("From, %1").arg(fromLabel.text)
                    onClicked: fromMenu.popup(fromArea, 0, fromArea.height)
                    Keys.onSpacePressed: fromMenu.popup(fromArea, 0, fromArea.height)
                    Keys.onReturnPressed: fromMenu.popup(fromArea, 0, fromArea.height)
                    Keys.onDownPressed: fromMenu.popup(fromArea, 0, fromArea.height)

                    Rectangle {
                        anchors.fill: parent
                        anchors.topMargin: 6
                        anchors.bottomMargin: 6
                        anchors.leftMargin: -6
                        radius: UI.Style.radiusXs
                        color: fromArea.pressed ? UI.Style.surfacePressed : fromArea.containsMouse && fromArea.enabled ? MailStyle.paneHover : "transparent"
                        UI.FocusRing {
                            visible: fromArea.activeFocus
                            targetRadius: parent.radius
                        }
                    }
                    hoverEnabled: true

                    Row {
                        id: fromRow
                        anchors.verticalCenter: parent.verticalCenter
                        spacing: 6
                        UI.Label {
                            id: fromLabel
                            width: Math.min(implicitWidth, fromArea.parent.width - 74 - 30)
                            text: pane.shownFrom
                            size: 13
                            elide: Text.ElideRight
                        }
                        MailIcon {
                            visible: fromArea.enabled
                            anchors.verticalCenter: parent.verticalCenter
                            name: "chevron-down"
                            size: 13
                            color: UI.Style.inkMuted
                        }
                    }
                }
                UI.Menu {
                    id: fromMenu
                    minimumWidth: 260
                    entries: pane.fromChoices.map(c => ({ text: c.text, radio: true, checked: c.accountId === composer.accountId && c.address === pane.currentFrom, run: () => { composer.accountId = c.accountId; composer.fromAddress = c.index === 0 ? "" : c.address; composer.touch(); } }))
                }
            }

            RecipientField {
                id: to
                Layout.fillWidth: true
                label: qsTr("To")
                next: pane.showCc ? cc : pane.showBcc ? bcc : pane.showReplyTo ? replyToField : subject
                onEdited: composer.touch()

                UI.LinkButton {
                    visible: !pane.showCc
                    text: qsTr("Cc")
                    onClicked: {
                        pane.showCc = true;
                        cc.forceActiveFocus();
                    }
                }
                UI.LinkButton {
                    visible: !pane.showBcc
                    text: qsTr("Bcc")
                    onClicked: {
                        pane.showBcc = true;
                        bcc.forceActiveFocus();
                    }
                }
            }
            RecipientField {
                id: cc
                visible: pane.showCc
                Layout.fillWidth: true
                label: qsTr("Cc")
                next: pane.showBcc ? bcc : pane.showReplyTo ? replyToField : subject
                onEdited: composer.touch()
            }
            RecipientField {
                id: bcc
                visible: pane.showBcc
                Layout.fillWidth: true
                label: qsTr("Bcc")
                next: pane.showReplyTo ? replyToField : subject
                onEdited: composer.touch()
            }
            RecipientField {
                id: replyToField
                visible: pane.showReplyTo
                Layout.fillWidth: true
                label: qsTr("Reply to")
                next: subject
                onEdited: composer.touch()
            }

            Item {
                Layout.fillWidth: true
                implicitHeight: 40

                Rectangle {
                    anchors.left: parent.left
                    anchors.right: parent.right
                    anchors.bottom: parent.bottom
                    height: 1
                    color: UI.Style.borderSubtle
                }
                UI.Label {
                    x: 4
                    width: 56
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("Subject")
                    size: 13
                    color: UI.Style.inkMuted
                }
                TextInput {
                    id: subject
                    x: 70
                    width: parent.width - 74
                    anchors.verticalCenter: parent.verticalCenter
                    color: UI.Style.ink
                    selectionColor: UI.Style.textSelection
                    selectedTextColor: UI.Style.ink
                    font.family: UI.Style.fontFamily
                    font.letterSpacing: UI.Style.tracking(UI.Style.px(14))
                    font.pixelSize: UI.Style.px(14)
                    font.weight: UI.Style.weightMedium
                    clip: true
                    onTextEdited: composer.touch()
                    KeyNavigation.tab: editor
                    Keys.onPressed: event => {
                        if (subjectMenu.isMenuKey(event)) {
                            subjectMenu.openAtCaret();
                            event.accepted = true;
                        }
                    }

                    UI.TextMenu {
                        id: subjectMenu
                    }
                }
            }
        }

        // The formatting bar, as the board lays it out: font and size, bold,
        // italic, underline, text colour and highlight, lists, then link,
        // picture, table, emoji, templates and attach, with the message's
        // options at the end.
        Item {
            Layout.fillWidth: true
            implicitHeight: 46

            Rectangle {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.bottom: parent.bottom
                height: 1
                color: UI.Style.borderSubtle
            }

            component FormatSelect: T.AbstractButton {
                id: select
                property UI.Menu menu: null
                implicitHeight: 30
                implicitWidth: Math.max(48, selectRow.implicitWidth + 18)
                hoverEnabled: true
                focusPolicy: Qt.TabFocus
                Accessible.role: Accessible.ComboBox
                Accessible.name: text
                onClicked: if (menu) menu.popup(select, 0, select.height + 4)
                Keys.onDownPressed: clicked()
                background: Rectangle {
                    radius: UI.Style.radiusXs
                    color: select.down ? UI.Style.surfacePressed : select.hovered ? UI.Style.surfaceHover : UI.Style.surfaceControl
                    border.width: 1
                    border.color: UI.Style.borderControl
                    UI.FocusRing {
                        visible: select.visualFocus
                        targetRadius: parent.radius
                    }
                }
                contentItem: Item {
                    Row {
                        id: selectRow
                        anchors.verticalCenter: parent.verticalCenter
                        x: 9
                        spacing: 8
                        UI.Label {
                            anchors.verticalCenter: parent.verticalCenter
                            width: Math.min(implicitWidth, select.width - 36)
                            text: select.text
                            size: 12.5
                            elide: Text.ElideRight
                        }
                        MailIcon {
                            anchors.verticalCenter: parent.verticalCenter
                            name: "chevron-down"
                            size: 11
                            color: UI.Style.inkMuted
                        }
                    }
                }
            }
            component BarDivider: Rectangle {
                implicitWidth: 1
                implicitHeight: 20
                Layout.leftMargin: 5
                Layout.rightMargin: 5
                color: UI.Style.borderSubtle
            }

            RowLayout {
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: 22
                anchors.rightMargin: 22
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4

                FormatSelect {
                    Layout.preferredWidth: 124
                    text: formatter.fontFamily || "Albert Sans"
                    menu: fontMenu
                }
                FormatSelect {
                    text: String(formatter.pointSize || 11)
                    menu: sizeMenu
                }
                BarDivider {}
                FormatButton {
                    iconName: "bold"
                    tip: qsTr("Bold (Ctrl+B)")
                    on: formatter.bold
                    onClicked: { formatter.toggleBold(); editor.forceActiveFocus(); }
                }
                FormatButton {
                    iconName: "italic"
                    tip: qsTr("Italic (Ctrl+I)")
                    on: formatter.italic
                    onClicked: { formatter.toggleItalic(); editor.forceActiveFocus(); }
                }
                FormatButton {
                    iconName: "underline"
                    tip: qsTr("Underline (Ctrl+U)")
                    on: formatter.underline
                    onClicked: { formatter.toggleUnderline(); editor.forceActiveFocus(); }
                }
                FormatButton {
                    letter: "A"
                    swatch: pane.textColour
                    tip: qsTr("Font colour")
                    menu: colourMenu
                }
                FormatButton {
                    letter: "A"
                    highlightSwatch: true
                    swatch: pane.highlightColour
                    tip: qsTr("Highlight")
                    menu: highlightMenu
                }
                BarDivider {}
                FormatButton {
                    iconName: "bullets"
                    tip: qsTr("Bullets")
                    on: formatter.bulleted
                    onClicked: { formatter.bullets(); editor.forceActiveFocus(); }
                }
                FormatButton {
                    iconName: "numbering"
                    tip: qsTr("Numbering")
                    on: formatter.numbered
                    onClicked: { formatter.numbering(); editor.forceActiveFocus(); }
                }
                BarDivider {}
                FormatButton {
                    iconName: "link"
                    tip: qsTr("Link")
                    onClicked: {
                        linkUrl.text = "";
                        linkDialog.open();
                        linkUrl.forceActiveFocus();
                    }
                }
                FormatButton {
                    iconName: "picture"
                    tip: qsTr("Picture")
                    onClicked: pictureDialog.open()
                }
                FormatButton {
                    iconName: "table"
                    tip: qsTr("Table")
                    menu: tableMenu
                }
                FormatButton {
                    id: emojiButton
                    iconName: "emoji"
                    tip: qsTr("Emoji")
                    on: emojiPicker.visible
                    onClicked: emojiPicker.visible ? emojiPicker.close() : emojiPicker.open()
                }
                FormatButton {
                    iconName: "template"
                    tip: qsTr("Templates")
                    on: templateMenu.visible
                    menu: templateMenu
                }
                FormatButton {
                    iconName: "signature"
                    tip: qsTr("Signature")
                    onClicked: pane.insertSignature()
                }
                FormatButton {
                    iconName: "paperclip"
                    tip: qsTr("Attach file")
                    onClicked: pane.attach()
                }
                Item {
                    Layout.fillWidth: true
                }
                FormatButton {
                    iconName: "more"
                    tip: qsTr("More options")
                    on: composer.importance.length > 0 || composer.readReceipt || composer.deliveryReceipt
                    menu: optionsMenu
                }
            }
        }

        Flow {
            visible: composer.attachments.length > 0
            Layout.fillWidth: true
            Layout.leftMargin: 22
            Layout.rightMargin: 22
            Layout.topMargin: 10
            spacing: 8

            Repeater {
                model: composer.attachments
                delegate: Rectangle {
                    id: att
                    required property var modelData
                    width: 220
                    height: 44
                    radius: UI.Style.radiusXs
                    color: "transparent"
                    border.width: 1
                    border.color: UI.Style.borderSubtle

                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 10
                        anchors.rightMargin: 6
                        spacing: 8
                        MailIcon {
                            name: att.modelData.type.startsWith("image/") ? "picture" : "paperclip"
                            size: 16
                            color: UI.Style.iconMuted
                        }
                        ColumnLayout {
                            Layout.fillWidth: true
                            spacing: 0
                            UI.Label {
                                Layout.fillWidth: true
                                text: att.modelData.name
                                size: 12.5
                                elide: Text.ElideMiddle
                            }
                            UI.Label {
                                text: att.modelData.photo ? qsTr("%1, location removed").arg(att.modelData.size)
                                    : att.modelData.uncleaned ? qsTr("%1, location couldn't be removed").arg(att.modelData.size) : att.modelData.size
                                size: 11
                                color: att.modelData.uncleaned ? UI.Style.warning : UI.Style.inkMuted
                            }
                        }
                        UI.IconButton {
                            iconName: "close"
                            iconSize: 12
                            tip: qsTr("Remove")
                            implicitWidth: 26
                            implicitHeight: 26
                            onClicked: composer.removeAttachment(att.modelData.index)
                        }
                    }
                }
            }
        }

        QQC.ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.topMargin: 8
            clip: true
            QQC.ScrollBar.vertical: UI.ScrollBar {}

            ColumnLayout {
                width: pane.width
                spacing: 0

                WritingBox {
                    id: editor
                    Layout.fillWidth: true
                    Layout.minimumHeight: 100
                    leftPadding: 26
                    rightPadding: 26
                    topPadding: 10
                    textFormat: TextEdit.RichText
                    wrapMode: TextEdit.Wrap
                    color: UI.Style.ink
                    selectionColor: UI.Style.textSelection
                    selectedTextColor: UI.Style.ink
                    font.family: UI.Style.fontFamily
                    font.letterSpacing: UI.Style.tracking(UI.Style.px(14.5))
                    font.pixelSize: UI.Style.px(14.5)
                    font.weight: UI.Style.weightRegular
                    placeholderText: qsTr("Write your message")
                    placeholderTextColor: UI.Style.inkPlaceholder
                    background: null
                    onTextChanged: pane.wordsChanged()
                    onLinkActivated: function (link) {
                        Qt.openUrlExternally(link);
                    }
                    Keys.onPressed: function (event) {
                        if ((event.modifiers & Qt.ControlModifier) && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) {
                            pane.send();
                            event.accepted = true;
                        } else if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_B) {
                            formatter.toggleBold();
                            event.accepted = true;
                        } else if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_I) {
                            formatter.toggleItalic();
                            event.accepted = true;
                        } else if ((event.modifiers & Qt.ControlModifier) && event.key === Qt.Key_U) {
                            formatter.toggleUnderline();
                            event.accepted = true;
                        } else if (editorMenu.isMenuKey(event)) {
                            const caret = editor.cursorRectangle;
                            if (!pane.spellingMenu(editor.cursorPosition, caret.x, caret.y + caret.height, false)) {
                                editorMenu.openAtCaret();
                            }
                            event.accepted = true;
                        }
                    }

                    // Opened by the handler under it, which shows the
                    // spelling menu instead on a misspelt word.
                    UI.TextMenu {
                        id: editorMenu
                        enabled: false
                    }
                    TapHandler {
                        acceptedButtons: Qt.RightButton
                        // The press also moves the caret; Cut and Paste
                        // act on the selection it had, as in Outlook.
                        onPressedChanged: if (pressed) editorMenu.keepSelection()
                        onTapped: function (eventPoint) {
                            editorMenu.restoreSelection();
                            const p = eventPoint.position;
                            if (!pane.spellingMenu(editor.positionAt(p.x, p.y), p.x, p.y, true)) {
                                editorMenu.open(p.x, p.y);
                            }
                        }
                    }
                }

                // The message being answered, under the reply.
                ColumnLayout {
                    visible: composer.quote.length > 0 && !pane.inlineMode
                    Layout.fillWidth: true
                    Layout.leftMargin: 26
                    Layout.rightMargin: 26
                    Layout.topMargin: 6
                    Layout.bottomMargin: 16
                    spacing: 3

                    Rectangle {
                        Layout.fillWidth: true
                        implicitHeight: quoteColumn.implicitHeight
                        color: "transparent"

                        Rectangle {
                            width: 2
                            height: parent.height
                            color: UI.Style.borderSubtle
                        }
                        ColumnLayout {
                            id: quoteColumn
                            x: 12
                            width: parent.width - 12
                            spacing: 3
                            UI.Label {
                                Layout.fillWidth: true
                                text: composer.quoteHeader
                                size: 12
                                color: UI.Style.inkMuted
                                wrapMode: Text.WordWrap
                            }
                            UI.Label {
                                id: quoteText
                                property bool expanded: false
                                Layout.fillWidth: true
                                text: composer.quote
                                size: 13
                                color: UI.Style.inkMuted
                                wrapMode: Text.WordWrap
                                maximumLineCount: expanded ? 100000 : 2
                                elide: Text.ElideRight
                                MouseArea {
                                    anchors.fill: parent
                                    cursorShape: Qt.PointingHandCursor
                                    onClicked: quoteText.expanded = !quoteText.expanded
                                }
                            }
                        }
                    }
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.leftMargin: 14
            Layout.rightMargin: 14
            Layout.bottomMargin: 14
            implicitHeight: promise.implicitHeight + 20
            radius: UI.Style.radiusSm
            color: UI.Style.successSoft
            border.width: 1
            border.color: Qt.alpha(UI.Style.success, 0.25)

            RowLayout {
                id: promise
                anchors.fill: parent
                anchors.leftMargin: 12
                anchors.rightMargin: 12
                spacing: 10
                MailIcon {
                    name: "shield-check"
                    size: 16
                    color: UI.Style.success
                }
                UI.Label {
                    Layout.fillWidth: true
                    text: qsTr("Photos you attach have their location removed before sending.")
                    size: 12.5
                    wrapMode: Text.WordWrap
                }
            }
        }

        Rectangle {
            Layout.fillWidth: true
            implicitHeight: 1
            color: UI.Style.borderSubtle
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 22
            Layout.rightMargin: 22
            Layout.topMargin: 12
            Layout.bottomMargin: 12
            spacing: 8

            SendButton {
                busy: composer.sending
                menu: scheduleMenu
                onSend: pane.send()
            }
            UI.Button {
                size: "small"
                text: qsTr("Discard")
                onClicked: {
                    composer.discard();
                    pane.closed();
                }
            }
            Item {
                Layout.fillWidth: true
            }
            UI.Label {
                visible: composer.importance.length > 0
                text: composer.importance === "high" ? qsTr("High importance") : qsTr("Low importance")
                size: 12
                color: composer.importance === "high" ? UI.Style.danger : UI.Style.inkMuted
            }
            UI.Label {
                visible: composer.savedAt.length > 0
                Layout.leftMargin: 8
                text: qsTr("Draft saved at %1").arg(composer.savedAt)
                size: 12
                color: UI.Style.inkMuted
            }
        }
    }

    // Files dragged in from Files or the desktop are attached. Always as a
    // copy: taking the drop as a move would let the other side delete them.
    DropArea {
        id: fileDrop
        anchors.fill: parent
        keys: ["text/uri-list"]
        onDropped: function (drop) {
            if (!drop.hasUrls) {
                return;
            }
            for (const url of drop.urls) {
                composer.addAttachment(url);
            }
            drop.accept(Qt.CopyAction);
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: pane.radius
        color: UI.Style.windowOpaque
        border.width: 2
        border.color: UI.Style.accent
        opacity: fileDrop.containsDrag ? 0.94 : 0
        visible: opacity > 0
        Behavior on opacity {
            NumberAnimation { duration: UI.Style.hoverDuration }
        }

        Column {
            anchors.centerIn: parent
            spacing: 10

            MailIcon {
                anchors.horizontalCenter: parent.horizontalCenter
                name: "paperclip"
                size: 28
                color: UI.Style.accent
            }
            UI.Label {
                anchors.horizontalCenter: parent.horizontalCenter
                text: qsTr("Drop files here to attach them")
                size: 15
                font.weight: UI.Style.weightSemiBold
            }
        }
    }
}
