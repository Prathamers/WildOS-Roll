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
// bar, and the words with the message being answered under them. Send (with
// Schedule send on its arrow) is at the top beside To, as in Outlook.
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
    property bool askedFrom: false
    property bool askedSubject: false
    // Answers or passes on a message, for which signature goes in.
    property bool replying: false
    // How the message answered was being read: its pictures shown or not, and
    // whether it brings a white page of its own. Unknown for a draft, where
    // its pictures stay off and the page is taken to be white.
    property bool originalPictures: false
    property bool originalPaper: true
    // Where the message answered starts among the words, while a message
    // sent with Undo may still come back.
    property int sentOriginalAt: -1
    // The colours the text colour and highlight buttons show and put on
    // next, as Outlook's remember the last one picked.
    property color textColour: "#d9534f"
    property color highlightColour: "#ffe9a8"

    // In the main window the message can move to a window of its own.
    property bool canPopOut: false
    // A reply written inside the reading pane, which keeps to what a reply
    // needs: From and Subject only when asked for.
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
    // Nothing to sign or encrypt with: the window opens Settings for it.
    signal needsKey()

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
        attachmentView.close();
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
        askedFrom = false;
        askedSubject = false;
        replying = composer.inReplyTo.length > 0 || composer.quote.length > 0;
        originalPictures = !!(data && data.originalPictures);
        originalPaper = !(data && data.originalPaper === false);
        sentOriginalAt = -1;
        fill(-1);
        if (data && data.originalEditable) {
            mergeOriginal();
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
    // The words into the editor, never fetching a picture from the web.
    function fill(originalAt) {
        spelling.setOriginalAt(-1);
        // Emptied, the box goes on in the font and bold at its caret, which
        // would be the last message's. Beside a plain letter it has neither.
        editor.text = "<p>.</p>";
        editor.cursorPosition = 1;
        editor.text = "";
        editor.text = composer.bodyHtml.length > 0 ? formatter.safe(composer.bodyHtml)
            : composer.bodyText.replace(/&/g, "&amp;").replace(/</g, "&lt;").replace(/\n/g, "<br>");
        spelling.setOriginalAt(originalAt);
    }
    // The message answered becomes part of the words, to be edited or cut
    // down like any other text.
    function mergeOriginal() {
        const at = formatter.appendOriginal(composer.originalHtml.replace(";font-size:11pt", ""), originalLoader.item ? originalLoader.item.view : null);
        dropOriginal();
        spelling.setOriginalAt(at);
    }
    function dropOriginal() {
        composer.originalHtml = "";
        composer.quoteHeader = "";
        composer.quote = "";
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
        askedFrom = other.askedFrom;
        askedSubject = other.askedSubject;
        replying = other.replying;
        originalPictures = other.originalPictures;
        originalPaper = other.originalPaper;
        fill(other.originalAt());
        openedWith = other.written ? "" : formatter.plainText();
        written = other.written;
        filling = false;
        spelling.reload();
        editor.forceActiveFocus();
        editor.cursorPosition = Math.min(at, editor.length);
    }
    readonly property int cursorAt: editor.cursorPosition
    function originalAt() {
        return spelling.originalAt();
    }
    function sync() {
        composer.to = to.text;
        composer.cc = cc.text;
        composer.bcc = bcc.text;
        composer.replyTo = showReplyTo ? replyToField.text : "";
        composer.subject = subject.text;
        composer.bodyHtml = formatter.html();
        composer.bodyText = formatter.plainText();
    }
    // The message says something is attached and nothing is: Outlook asks
    // before it goes. Only the writer's own words count.
    function forgotFiles() {
        const original = spelling.originalAt();
        const own = editor.getText(0, original >= 0 ? original : editor.length);
        return !composer.carriesFiles() && own.indexOf("\ufffc") < 0 && composer.mentionsFiles(own);
    }
    function send(asked) {
        if (!asked && forgotFiles()) {
            forgotDialog.ask(() => pane.send(true));
            return;
        }
        sync();
        sentOriginalAt = spelling.originalAt();
        prepare(() => pane.sendNow());
    }
    // Asks before an encrypted message is answered in the open, then has the
    // message signed and encrypted if it is to be.
    property var protectedThen: null
    function prepare(then, asked) {
        if (!asked && composer.quotesEncrypted && !composer.encrypt) {
            exposedDialog.ask(() => pane.prepare(then, true), () => { composer.encrypt = true; pane.prepare(then, true); });
            return;
        }
        if (!composer.needsProtecting()) {
            then();
            return;
        }
        protectedThen = then;
        composer.protect();
    }
    function sendNow() {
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
    function sendAt(when, asked) {
        if (!asked && forgotFiles()) {
            forgotDialog.ask(() => pane.sendAt(when, true));
            return;
        }
        sync();
        prepare(() => {
            if (composer.sendAt(when)) {
                pane.scheduled(Formats.dayAndShortDate(when) + " " + Formats.time(when));
                pane.closed();
            }
        });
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
        replying = composer.inReplyTo.length > 0 || composer.quote.length > 0;
        fill(sentOriginalAt);
        sentOriginalAt = -1;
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
        composer.stopProtecting();
        sync();
        composer.flushDraft();
        pane.closed();
    }
    // Another message picked while replying: the reply is filed in Drafts
    // and set aside under the message it answers, until that is picked again.
    property var parkedAt: ({})
    function park(key) {
        composer.stopProtecting();
        sync();
        parkedAt[key] = spelling.originalAt();
        composer.park(key);
        pane.closed();
    }
    function resume(key) {
        if (!composer.resume(key)) {
            return false;
        }
        askedFrom = false;
        askedSubject = false;
        originalPictures = false;
        originalPaper = true;
        const kept = parkedAt[key];
        sentOriginalAt = kept === undefined ? -1 : kept;
        restore();
        return true;
    }
    function attach() {
        fileDialog.open();
    }
    // Text menu words come from Wild OS's own text menu, already translated.
    function menuWord(word) {
        return qsTranslate("TextMenu", word);
    }
    // The right-click menu: on a misspelt word its suggestions, then what
    // every text box offers. A click has to be on the word itself: the place
    // nearest a click in empty space doesn't count.
    function writingMenu(position, x, y, clicked) {
        const chosen = clicked ? pictureFrame.at(x, y) : pictureFrame.chosen ? pictureFrame.picture.position : -1;
        if (chosen >= 0) {
            pictureFrame.choose(chosen);
            writeMenu.entries = pane.pictureEntries(chosen);
            writeMenu.popup(editor, x, y);
            return;
        }
        let found = spelling.wordAt(position);
        if (found.word !== undefined && clicked) {
            const from = editor.positionToRectangle(found.start);
            const until = editor.positionToRectangle(found.end);
            if (y < from.y || y > until.y + until.height
                || (from.y === until.y && (x < Math.min(from.x, until.x) - 2 || x > Math.max(from.x, until.x) + 2))) {
                found = {};
            }
        }
        writeMenu.entries = pane.writingEntries(found);
        editor.forceActiveFocus(Qt.PopupFocusReason);
        writeMenu.popup(editor, x, y);
    }
    function pictureEntries(position) {
        return [
            { text: qsTr("Small"), run: () => pictureFrame.fit(position, 240) },
            { text: qsTr("Best fit"), run: () => pictureFrame.fit(position, Math.floor(pictureFrame.room)) },
            { text: qsTr("Original size"), run: () => pictureFrame.fit(position, Infinity) },
            { separator: true },
            { text: qsTr("Remove"), icon: "delete", shortcut: "Del", run: () => editor.remove(position, position + 1) }
        ];
    }
    function lookForMention() {
        mentions.originalAt = spelling.originalAt();
        mentions.look(true);
    }
    function undo() {
        if (!autocorrect.putBack()) {
            editor.undo();
        }
    }
    // Someone named with "@" in the message gets it too.
    function mention(person, start, end) {
        editor.cursorPosition = formatter.insertMention(start, end, person.name, person.address);
        if (![to, cc, bcc].some(field => field.includes(person.address))) {
            to.addPerson(person);
        }
        editor.forceActiveFocus();
    }
    function writingEntries(found) {
        const f = found;
        const list = [];
        if (f.word !== undefined) {
            for (const s of f.suggestions) {
                list.push({ text: s, bold: true, run: () => spelling.replace(f.start, f.end, s) });
            }
            if (list.length === 0) {
                list.push({ text: qsTr("No suggestions"), enabled: false });
            }
            list.push({ separator: true },
                { text: qsTr("Add to dictionary"), icon: "plus", run: () => spelling.learn(f.word) },
                { text: qsTr("Ignore"), run: () => spelling.ignore(f.word) },
                { separator: true });
        } else {
            list.push({ text: pane.menuWord("Undo"), icon: "undo", shortcut: "Ctrl+Z", enabled: editor.canUndo, run: () => pane.undo() },
                { separator: true });
        }
        const chosen = editor.selectedText.length > 0;
        list.push({ text: pane.menuWord("Cut"), icon: "menu-cut", shortcut: "Ctrl+X", enabled: chosen, run: () => editor.cut() },
            { text: pane.menuWord("Copy"), icon: "menu-copy", shortcut: "Ctrl+C", enabled: chosen, run: () => editor.copy() },
            { text: pane.menuWord("Paste"), icon: "menu-paste", shortcut: "Ctrl+V", enabled: editor.canPaste || formatter.canPastePicture(), run: () => pane.paste() },
            { text: pane.menuWord("Paste as plain text"), icon: "menu-paste", shortcut: "Ctrl+Shift+V", enabled: editor.canPaste, run: () => editorMenu.pastePlain() },
            { separator: true },
            { text: pane.menuWord("Select all"), icon: "select-all", shortcut: "Ctrl+A", enabled: editor.length > 0, run: () => editor.selectAll() });
        if (f.word === undefined) {
            list.push({ text: qsTr("Link"), icon: "link", shortcut: "Ctrl+K", run: () => pane.openLink() },
                { text: pane.menuWord("Emoji"), icon: "emoji", run: () => emojiPicker.open() });
        }
        return list;
    }
    function paste() {
        if (!formatter.pastePicture()) {
            editor.paste();
        }
    }
    function openLink() {
        linkUrl.text = "";
        linkDialog.open();
        linkUrl.forceActiveFocus();
    }

    Composer {
        id: composer
        onProblem: function (text) {
            pane.problem(text);
        }
        onRestored: pane.restore()
        onProtectFinished: function (ok) {
            const then = pane.protectedThen;
            pane.protectedThen = null;
            if (ok && then) {
                then();
            } else {
                editor.forceActiveFocus();
            }
        }
        onUncheckedFound: function (addresses) {
            uncheckedDialog.addresses = addresses;
            uncheckedDialog.open();
        }
        onProtectionChanged: keyCheck.restart()
        // The fields only hold what the editor had when last copied, so the
        // draft is built from what is typed now.
        onAboutToSave: pane.sync()
    }

    // Whose keys are here, a moment after the names change. Asks GnuPG
    // nothing unless the message is to be signed or encrypted.
    readonly property string keyPeople: [to.text, cc.text, bcc.text, composer.accountId, composer.fromAddress].join("\n")
    onKeyPeopleChanged: keyCheck.restart()
    Timer {
        id: keyCheck
        interval: 400
        onTriggered: composer.checkKeys([to.text, cc.text, bcc.text])
    }
    Connections {
        target: MailEngine.accounts.length > 0 ? pane.Window.window : null
        function onActiveChanged() {
            // Back from adding a key somewhere else.
            keyCheck.restart();
        }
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
        const html = MailEngine.signatureHtml(composer.accountId, pane.replying);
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
    readonly property var tableEntries: [[2, 2], [2, 3], [3, 3], [4, 3], [5, 4]].map(t => ({ text: qsTr("%1 by %2").arg(t[1]).arg(t[0]), run: () => { formatter.insertTable(t[0], t[1]); editor.forceActiveFocus(); } }))
    readonly property bool fromShown: !inlineMode || askedFrom
    readonly property bool subjectShown: !inlineMode || askedSubject
    readonly property Item afterPeople: subjectShown ? subject : editor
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
        minimumWidth: 250
    }
    // Made as the menu opens: rebuilding it, submenus and all, each time the
    // cursor lands on other formatting is wasted work, and Qt can crash
    // taking a submenu's rows away.
    function optionEntries() {
        return [
            { text: qsTr("Strikethrough"), icon: "strike", checked: formatter.strikeOut, run: () => { formatter.toggleStrikeOut(); editor.forceActiveFocus(); } },
            { text: qsTr("Alignment"), icon: "align-" + formatter.alignment, submenu: [
                { text: qsTr("Left"), icon: "align-left", shortcut: "Ctrl+L", run: () => { formatter.align("left"); editor.forceActiveFocus(); } },
                { text: qsTr("Centre"), icon: "align-center", shortcut: "Ctrl+E", run: () => { formatter.align("center"); editor.forceActiveFocus(); } },
                { text: qsTr("Right"), icon: "align-right", shortcut: "Ctrl+R", run: () => { formatter.align("right"); editor.forceActiveFocus(); } }
            ] },
            { text: qsTr("Increase indent"), icon: "indent", shortcut: "Ctrl+M", run: () => { formatter.indent(1); editor.forceActiveFocus(); } },
            { text: qsTr("Decrease indent"), icon: "outdent", shortcut: "Ctrl+Shift+M", run: () => { formatter.indent(-1); editor.forceActiveFocus(); } },
            { separator: true },
            { text: qsTr("Table"), icon: "table", submenu: pane.tableEntries, submenuWidth: 160 },
            { text: qsTr("Templates"), icon: "template", run: () => templateMenu.popup(moreButton, 0, moreButton.height + 4) },
            { text: qsTr("Signature"), icon: "signature", run: () => pane.insertSignature() },
            { header: qsTr("Importance") },
            { text: qsTr("High importance"), icon: "importance-high", checked: composer.importance === "high", run: () => { composer.importance = composer.importance === "high" ? "" : "high"; composer.touch(); } },
            { text: qsTr("Low importance"), icon: "importance-low", checked: composer.importance === "low", run: () => { composer.importance = composer.importance === "low" ? "" : "low"; composer.touch(); } },
            { separator: true },
            { text: qsTr("Request a read receipt"), checked: composer.readReceipt, run: () => { composer.readReceipt = !composer.readReceipt; composer.touch(); } },
            { text: qsTr("Request a delivery receipt"), checked: composer.deliveryReceipt, run: () => { composer.deliveryReceipt = !composer.deliveryReceipt; composer.touch(); } },
            { separator: true },
            { text: qsTr("Sign"), icon: "signature", checked: composer.sign, run: () => composer.sign = !composer.sign },
            { text: qsTr("Encrypt"), icon: "lock", checked: composer.encrypt, run: () => composer.encrypt = !composer.encrypt },
            { text: qsTr("Attach my public key"), icon: "key", run: () => composer.attachKey() },
            { separator: true },
            { text: qsTr("From"), checked: pane.fromShown, enabled: pane.inlineMode, run: () => pane.askedFrom = !pane.askedFrom },
            { text: qsTr("Subject"), checked: pane.subjectShown, enabled: pane.inlineMode, run: () => { pane.askedSubject = !pane.askedSubject; if (pane.askedSubject) subject.forceActiveFocus(); } },
            { text: qsTr("Show Reply to"), checked: pane.showReplyTo, run: () => { pane.showReplyTo = !pane.showReplyTo; if (pane.showReplyTo) replyToField.forceActiveFocus(); } }
        ];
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
        id: forgotDialog
        title: qsTr("Nothing is attached")
        text: qsTr("Your message mentions an attachment, but there isn't one. Send it anyway?")
        property var go: null
        function ask(then) {
            go = then;
            open();
        }
        buttons: [
            UI.Button {
                text: qsTr("Send anyway")
                onClicked: {
                    forgotDialog.close();
                    forgotDialog.go();
                }
            },
            UI.Button {
                kind: "primary"
                text: qsTr("Attach file")
                onClicked: {
                    forgotDialog.close();
                    pane.attach();
                }
            }
        ]
    }

    UI.Dialog {
        id: uncheckedDialog
        property var addresses: []
        title: qsTr("Send without checking the key?")
        text: qsTr("You haven't checked the key for %1. If it isn't really theirs, someone else could read this message.").arg(addresses.join(", "))
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: {
                    uncheckedDialog.close();
                    editor.forceActiveFocus();
                }
            },
            UI.Button {
                kind: "primary"
                text: qsTr("Send anyway")
                onClicked: {
                    uncheckedDialog.close();
                    composer.protect(uncheckedDialog.addresses);
                }
            }
        ]
    }

    UI.Dialog {
        id: exposedDialog
        title: qsTr("Send this unencrypted?")
        text: qsTr("You're answering an encrypted message. Anyone who handles this email on its way could read it, with any words quoted from the original.")
        property var inTheOpen: null
        property var encrypted: null
        function ask(openly, secretly) {
            inTheOpen = openly;
            encrypted = secretly;
            open();
        }
        buttons: [
            UI.Button {
                text: qsTr("Send unencrypted")
                onClicked: {
                    exposedDialog.close();
                    exposedDialog.inTheOpen();
                }
            },
            UI.Button {
                kind: "primary"
                text: qsTr("Encrypt and send")
                onClicked: {
                    exposedDialog.close();
                    exposedDialog.encrypted();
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
        ink: UI.Style.ink
        surface: MailStyle.paneSolid
    }

    AutoCorrect {
        id: autocorrect
        document: editor.textDocument
        spelling: spelling
    }

    MentionPopup {
        id: mentions
        editor: editor
        formatter: formatter
        onPicked: (person, start, end) => pane.mention(person, start, end)
    }

    UI.Menu {
        id: writeMenu
        minimumWidth: 236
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
        // What goes is what was signed.
        enabled: !composer.protecting

        ColumnLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 22
            Layout.rightMargin: 22
            Layout.topMargin: 12
            spacing: 0

            RowLayout {
                Layout.fillWidth: true
                spacing: 8

                SendButton {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 5
                    busy: composer.sending
                    menu: scheduleMenu
                    onSend: pane.send()
                }
                ColumnLayout {
                    Layout.fillWidth: true
                    spacing: 0

                    RecipientField {
                        id: to
                        Layout.fillWidth: true
                        label: qsTr("To")
                        next: pane.showCc ? cc : pane.showBcc ? bcc : pane.showReplyTo ? replyToField : pane.afterPeople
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

                    // From, with a choice when there is more than one account.
                    Item {
                        visible: pane.fromShown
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
                            entries: pane.fromChoices.map(c => ({ text: c.text, radio: true, checked: c.accountId === composer.accountId && c.address === pane.currentFrom, run: () => composer.sendFrom(c.accountId, c.index === 0 ? "" : c.address) }))
                        }
                    }

                    RecipientField {
                        id: cc
                        visible: pane.showCc
                        Layout.fillWidth: true
                        label: qsTr("Cc")
                        next: pane.showBcc ? bcc : pane.showReplyTo ? replyToField : pane.afterPeople
                        onEdited: composer.touch()
                    }
                    RecipientField {
                        id: bcc
                        visible: pane.showBcc
                        Layout.fillWidth: true
                        label: qsTr("Bcc")
                        next: pane.showReplyTo ? replyToField : pane.afterPeople
                        onEdited: composer.touch()
                    }
                    RecipientField {
                        id: replyToField
                        visible: pane.showReplyTo
                        Layout.fillWidth: true
                        label: qsTr("Reply to")
                        next: pane.afterPeople
                        onEdited: composer.touch()
                    }

                    Item {
                        visible: pane.subjectShown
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
                UI.IconButton {
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 5
                    iconName: "trash"
                    iconSize: 14
                    tip: qsTr("Discard")
                    implicitWidth: 30
                    implicitHeight: 30
                    onClicked: {
                        composer.discard();
                        pane.closed();
                    }
                }
                UI.IconButton {
                    visible: pane.canPopOut
                    Layout.leftMargin: -6
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 5
                    iconName: "external"
                    iconSize: 14
                    tip: qsTr("Pop out")
                    implicitWidth: 30
                    implicitHeight: 30
                    onClicked: pane.popOut()
                }
                UI.IconButton {
                    Layout.leftMargin: -6
                    Layout.alignment: Qt.AlignTop
                    Layout.topMargin: 5
                    iconName: "close"
                    iconSize: 14
                    tip: qsTr("Close and keep the draft")
                    implicitWidth: 30
                    implicitHeight: 30
                    onClicked: pane.close()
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
                id: bar
                // The font and size step aside where there is no room.
                readonly property bool roomy: pane.width >= 640
                anchors.left: parent.left
                anchors.right: parent.right
                anchors.leftMargin: 22
                anchors.rightMargin: 22
                anchors.verticalCenter: parent.verticalCenter
                spacing: 4

                FormatSelect {
                    visible: bar.roomy
                    Layout.preferredWidth: 124
                    text: formatter.fontFamily || "Albert Sans"
                    menu: fontMenu
                }
                FormatSelect {
                    text: String(formatter.pointSize || 11)
                    visible: bar.roomy
                    menu: sizeMenu
                }
                BarDivider {
                    visible: bar.roomy
                }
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
                    tip: qsTr("Link") + " (Ctrl+K)"
                    onClicked: pane.openLink()
                }
                FormatButton {
                    iconName: "picture"
                    tip: qsTr("Picture")
                    onClicked: pictureDialog.open()
                }
                FormatButton {
                    id: emojiButton
                    iconName: "emoji"
                    tip: qsTr("Emoji")
                    on: emojiPicker.visible
                    onClicked: emojiPicker.visible ? emojiPicker.close() : emojiPicker.open()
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
                    id: moreButton
                    iconName: "more"
                    tip: qsTr("More options")
                    on: composer.importance.length > 0 || composer.readReceipt || composer.deliveryReceipt || composer.sign || composer.encrypt
                    onClicked: {
                        optionsMenu.entries = pane.optionEntries();
                        optionsMenu.popup(moreButton, 0, moreButton.height + 4);
                    }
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
                delegate: AttachmentTile {
                    id: att
                    required property var modelData
                    width: 240
                    name: modelData.name
                    type: modelData.type
                    note: modelData.photo ? qsTr("%1, location removed").arg(modelData.size)
                        : modelData.uncleaned ? qsTr("%1, location couldn't be removed").arg(modelData.size) : modelData.size
                    noteColor: modelData.uncleaned ? UI.Style.warning : UI.Style.inkMuted
                    thumbnail: modelData.thumbnail
                    fileFor: () => composer.previewFile(modelData.index)
                    onPreview: attachmentView.show(composer, modelData.index, true)
                    onOpenFile: composer.openAttachment(modelData.index)
                    menu: [
                        { text: qsTr("Preview"), run: () => attachmentView.show(composer, att.modelData.index, false) },
                        { text: qsTr("Open"), run: () => composer.openAttachment(att.modelData.index) },
                        { separator: true },
                        { text: qsTr("Remove"), run: () => composer.removeAttachment(att.modelData.index) }
                    ]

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

        QQC.ScrollView {
            id: scroller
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
                    onTextChanged: {
                        pane.wordsChanged();
                        if (!pane.filling && activeFocus) {
                            // Once the caret has caught up with the words.
                            Qt.callLater(pane.lookForMention);
                        }
                    }
                    onLinkActivated: function (link) {
                        // A person named in the words, not somewhere to go.
                        if (!link.startsWith("mailto:")) {
                            Qt.openUrlExternally(link);
                        }
                    }
                    Keys.onPressed: function (event) {
                        const chord = event.modifiers & (Qt.ControlModifier | Qt.ShiftModifier | Qt.AltModifier | Qt.MetaModifier);
                        const ctrl = chord === Qt.ControlModifier;
                        const inList = formatter.bulleted || formatter.numbered;
                        event.accepted = true;
                        if (mentions.key(event)) {
                            return;
                        } else if (event.key === Qt.Key_Escape && pictureFrame.chosen) {
                            if (pictureFrame.dragging) {
                                pictureFrame.cancel();
                            } else {
                                editor.deselect();
                            }
                        } else if (event.matches(StandardKey.Undo)) {
                            pane.undo();
                        } else if (ctrl && (event.key === Qt.Key_Return || event.key === Qt.Key_Enter)) {
                            pane.send();
                        } else if (ctrl && event.key === Qt.Key_B) {
                            formatter.toggleBold();
                        } else if (ctrl && event.key === Qt.Key_I) {
                            formatter.toggleItalic();
                        } else if (ctrl && event.key === Qt.Key_U) {
                            formatter.toggleUnderline();
                        } else if (ctrl && event.key === Qt.Key_K) {
                            pane.openLink();
                        } else if (ctrl && event.key === Qt.Key_L) {
                            formatter.align("left");
                        } else if (ctrl && event.key === Qt.Key_E) {
                            formatter.align("center");
                        } else if (ctrl && event.key === Qt.Key_R) {
                            formatter.align("right");
                        } else if (event.key === Qt.Key_M && (ctrl || chord === (Qt.ControlModifier | Qt.ShiftModifier))) {
                            formatter.indent(ctrl ? 1 : -1);
                        } else if (inList && ((event.key === Qt.Key_Tab && !chord) || event.key === Qt.Key_Backtab)) {
                            formatter.indent(event.key === Qt.Key_Tab ? 1 : -1);
                        } else if (event.matches(StandardKey.Paste) && formatter.pastePicture()) {
                            return;
                        } else if (event.key === Qt.Key_Space && !chord && formatter.startList()) {
                            return;
                        } else if ((event.key === Qt.Key_Return || event.key === Qt.Key_Backspace) && !chord && formatter.endList()) {
                            return;
                        } else if (editorMenu.isMenuKey(event)) {
                            const caret = editor.cursorRectangle;
                            pane.writingMenu(editor.cursorPosition, caret.x, caret.y + caret.height, false);
                        } else {
                            event.accepted = false;
                        }
                    }

                    // The empty space under the words is part of the page, so
                    // a click there writes on from the end.
                    MouseArea {
                        parent: scroller
                        z: 1
                        y: Math.min(scroller.contentHeight, scroller.height)
                        width: scroller.width
                        height: scroller.height - y
                        visible: height > 0 && !originalLoader.active
                        cursorShape: Qt.IBeamCursor
                        onPressed: {
                            editor.forceActiveFocus();
                            editor.cursorPosition = editor.length;
                        }
                    }

                    // Misspelt words, underlined as Outlook does it.
                    Repeater {
                        model: spelling.marks
                        delegate: Squiggle {
                            required property var modelData
                            // Read so the line moves when the text is laid out again.
                            readonly property real laidOut: editor.contentHeight + editor.width
                            readonly property rect from: laidOut >= 0 ? editor.positionToRectangle(modelData.start) : Qt.rect(0, 0, 0, 0)
                            readonly property rect until: laidOut >= 0 ? editor.positionToRectangle(modelData.end) : Qt.rect(0, 0, 0, 0)
                            x: Math.min(from.x, until.x)
                            y: from.y + from.height - 3
                            width: from.y === until.y ? Math.abs(until.x - from.x) : Math.max(0, editor.width - editor.rightPadding - from.x)
                            height: 4
                            color: UI.Style.danger
                        }
                    }

                    PictureFrame {
                        id: pictureFrame
                        editor: editor
                        formatter: formatter
                        onResized: {
                            pane.written = true;
                            composer.touch();
                        }
                    }
                    TapHandler {
                        onTapped: eventPoint => {
                            const picture = pictureFrame.at(eventPoint.position.x, eventPoint.position.y);
                            if (picture >= 0) {
                                // The same click has yet to move the caret.
                                Qt.callLater(pictureFrame.choose, picture);
                            }
                        }
                    }

                    // Keeps the selection for the handler under it, which
                    // opens one menu with the spelling suggestions in it.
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
                            pane.writingMenu(editor.positionAt(p.x, p.y), p.x, p.y, true);
                        }
                    }
                }

                // The message being answered as its sender made it, until
                // someone chooses to edit it.
                Loader {
                    id: originalLoader
                    active: composer.originalHtml.length > 0
                    visible: active
                    Layout.fillWidth: true
                    Layout.topMargin: 6
                    Layout.preferredHeight: item ? item.implicitHeight : 0
                    sourceComponent: Item {
                        id: original
                        readonly property bool sheet: pane.originalPaper && !UI.Style.dark
                        readonly property alias view: originalHtml
                        implicitHeight: originalHtml.bodyTop + originalHtml.contentHeight + 24

                        Row {
                            x: 22
                            spacing: 10
                            UI.LinkButton {
                                text: qsTr("Edit the original message")
                                size: 12
                                onClicked: {
                                    pane.mergeOriginal();
                                    pane.written = true;
                                    composer.touch();
                                    editor.forceActiveFocus();
                                }
                            }
                            UI.LinkButton {
                                text: qsTr("Leave it out")
                                size: 12
                                onClicked: {
                                    pane.dropOriginal();
                                    pane.written = true;
                                    composer.touch();
                                    editor.forceActiveFocus();
                                }
                            }
                        }
                        Rectangle {
                            visible: original.sheet
                            x: 14
                            y: originalHtml.bodyTop - 8
                            width: parent.width - 28
                            height: originalHtml.contentHeight + 20
                            radius: UI.Style.radiusSm
                            color: "#ffffff"
                        }
                        // Draws only the part on screen, as the reading pane does.
                        HtmlView {
                            id: originalHtml
                            readonly property real bodyTop: 34
                            readonly property Flickable flick: scroller.contentItem
                            readonly property real above: {
                                const moved = editor.height + original.y;
                                return moved >= 0 ? flick.contentY - originalLoader.y - bodyTop : 0;
                            }
                            readonly property real skipped: Math.max(0, Math.min(above, contentHeight))
                            x: 26
                            y: bodyTop + skipped
                            width: parent.width - 52
                            height: Math.max(0, Math.min(contentHeight - skipped, flick.height + Math.min(0, above)))
                            contentY: skipped
                            // At the editor's own size, like the words above it.
                            html: composer.originalHtml.replace(";font-size:11pt", "")
                            paper: original.sheet
                            darken: pane.originalPaper && UI.Style.dark
                            surfaceColor: MailStyle.paneSolid
                            allowRemote: pane.originalPictures
                            textColor: UI.Style.ink
                            linkColor: UI.Style.accent
                            quoteColor: UI.Style.inkMuted
                            selectionColor: Qt.alpha(UI.Style.accent, 0.3)
                            fontSize: 14.5 * UI.Style.textScale * MailPrefs.textScale
                        }
                    }
                }
            }
        }

        ComposeProtection {
            Layout.fillWidth: true
            Layout.leftMargin: 26
            Layout.rightMargin: 22
            Layout.topMargin: 6
            composer: composer
            onNeedsKey: pane.needsKey()
        }
        RowLayout {
            Layout.fillWidth: true
            Layout.leftMargin: 26
            Layout.rightMargin: 22
            Layout.preferredHeight: 30
            spacing: 8

            MailIcon {
                visible: promise.visible
                name: "shield-check"
                size: 14
                color: UI.Style.success
            }
            UI.Label {
                id: promise
                visible: composer.attachments.some(a => a.type.startsWith("image/"))
                Layout.fillWidth: true
                text: qsTr("Photos you attach have their location removed before sending.")
                size: 12
                color: UI.Style.inkMuted
                elide: Text.ElideRight
            }
            Item {
                visible: !promise.visible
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

    // A link in a previewed file, which the window asks about before opening.
    signal followLink(string url, string text)
    readonly property bool previewing: attachmentView.opened
    function previewBack() {
        attachmentView.back();
    }
    AttachmentView {
        id: attachmentView
        anchors.fill: parent
        canSave: false
        onOpenLink: function (url, text) {
            pane.followLink(url, text);
        }
    }

    // Files dragged in from Files or the desktop are attached. Always as a
    // copy: taking the drop as a move would let the other side delete them.
    DropArea {
        id: fileDrop
        anchors.fill: parent
        keys: ["text/uri-list"]
        onDropped: function (drop) {
            // One of this message's own files, picked up and put down again.
            const own = drop.getDataAsString("application/x-wildos-mail-attachment");
            if (!drop.hasUrls || (own.length > 0 && composer.attachments.some(a => a.name === own))) {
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
