import QtQuick
import QtTest
import WildOS.Mail
import WildOS.UI as UI

// Writing signed and encrypted mail, and the keys in Settings. crypt.py
// opens what was sent with plain gpg, as the person it went to; cases.sh
// looks for the words on the server and on this PC.
TestCase {
    name: "crypt-write"
    when: windowShown
    width: 900
    height: 760
    visible: true

    Rectangle {
        anchors.fill: parent
        color: MailStyle.paneSolid
    }
    MessageView {
        id: view
    }
    ComposePane {
        id: pane
        anchors.fill: parent
        property string said
        property bool wantsKey: false
        onProblem: text => said = text
        onNeedsKey: wantsKey = true
    }
    SettingsEncryption {
        id: settings
        width: 700
        x: 20
        y: 20
        visible: false
        accountId: ""
        email: "me@good.test"
        fullName: "Me"
    }
    KeyRing {
        id: ring
    }
    SignalSpy {
        id: gone
        target: pane
        signalName: "closed"
    }
    readonly property Item editor: find(pane, i => i.placeholderText !== undefined && i.textDocument !== undefined)
    function find(item, test) {
        if (test(item)) {
            return item;
        }
        for (const c of item.children) {
            const f = find(c, test);
            if (f) {
                return f;
            }
        }
        return null;
    }
    function anywhere(test) {
        let top = pane;
        while (top.parent) {
            top = top.parent;
        }
        return find(top, test);
    }
    function button(words) {
        let b = null;
        tryVerify(() => (b = anywhere(i => i.visible && i.text === words && i.clicked !== undefined)) !== null, 5000, words);
        return b;
    }
    function picture(name) {
        wait(300);
        let done = false;
        let top = pane;
        while (top.parent) {
            top = top.parent;
        }
        verify(top.grabToImage(r => { r.saveToFile("/out/" + name + ".png"); done = true; }));
        tryVerify(() => done);
    }
    function file(path) {
        const x = new XMLHttpRequest();
        x.open("GET", "file://" + path, false);
        x.send();
        return x.responseText;
    }
    function prompts() {
        return file("/tmp/prompts").split("asked").length - 1;
    }
    function answer(words) {
        ClipboardTest.writeFile("/tmp/pinentry-answer", words);
    }
    function begin(data, words) {
        pane.start(data);
        editor.forceActiveFocus();
        for (const c of words) {
            c === " " ? keyClick(Qt.Key_Space) : keyClick(c);
        }
    }
    function hide(address) {
        pane.showBcc = true;
        find(pane, i => i.label === "Bcc" && i.setText !== undefined).setText(address);
    }
    function agree() {
        const yes = button("Send anyway");
        // Once it has stopped moving into place.
        wait(400);
        mouseClick(yes);
    }
    // unchecked: whether it asks first about a key nobody has checked.
    function sendIt(unchecked) {
        const before = gone.count;
        pane.said = "";
        pane.send(true);
        if (unchecked) {
            agree();
        }
        tryVerify(() => gone.count > before || pane.said.length > 0, 20000);
        compare(pane.said, "");
    }
    // Arrived at the server, after the time Undo has.
    function settled(count) {
        tryVerify(() => file("/tmp/work/kept/count-465") === String(count), 30000);
    }

    function test_1account() {
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        tryVerify(() => MailEngine.messages.count >= 4, 15000);
        settings.accountId = MailEngine.accounts[0].id;
        compare(prompts(), 0);
    }
    function test_2missing() {
        begin({ to: ["dan@good.test"], subject: "Never" }, "Quokka secret");
        compare(pane.composer.sign, false);
        compare(pane.composer.encrypt, false);
        pane.composer.encrypt = true;
        tryVerify(() => pane.composer.missingKeys.length === 1, 10000);
        compare(pane.composer.missingKeys[0], "dan@good.test");
        picture("missing");
        pane.send(true);
        tryVerify(() => pane.said.length > 0, 10000);
        verify(pane.said.indexOf("dan@good.test") > 0, pane.said);
        compare(MailEngine.outboxCount, 0);
        verify(editor.getText(0, editor.length).indexOf("Quokka secret") === 0);
        // The way round protect() is shut.
        verify(!pane.composer.send());
        compare(MailEngine.outboxCount, 0);
        pane.composer.discard();
    }
    function test_3refusedThenSent() {
        begin({ to: ["Ann <ann@good.test>"], subject: "Quokka subject" }, "Quokka words");
        hide("bob@good.test");
        pane.composer.sign = true;
        pane.composer.encrypt = true;
        tryVerify(() => pane.composer.uncheckedKeys.length === 2, 10000);
        picture("ready");
        answer("CANCEL");
        pane.said = "";
        let before = prompts();
        // Asked about the keys before the passphrase, and no is no.
        pane.send(true);
        const no = button("Cancel");
        verify(button("Send anyway") !== null);
        picture("unchecked");
        mouseClick(no);
        tryVerify(() => !no.visible);
        compare(prompts(), before);
        verify(!pane.composer.sending && MailEngine.outboxCount === 0);
        pane.send(true);
        agree();
        tryVerify(() => pane.said.length > 0, 10000);
        compare(pane.said, "Not sent, as the passphrase for your key wasn't given.");
        compare(prompts(), before + 1);
        compare(MailEngine.outboxCount, 0);
        verify(!pane.composer.sending && editor.enabled);
        answer("open sesame");
        before = prompts();
        sendIt(true);
        settled(2);
        // One prompt, though there are two messages.
        compare(prompts(), before + 1);
    }
    function test_4signed() {
        begin({ to: ["ann@good.test"], subject: "Wombat" }, "From here on, signed");
        pane.composer.sign = true;
        sendIt();
        settled(3);
    }
    function test_5replyAndKey() {
        let key = "";
        for (let i = 0; i < MailEngine.messages.count; ++i) {
            const k = MailEngine.messages.keyAt(i);
            if (MailEngine.messageInfo(k).subject === "Outer") {
                key = k;
            }
        }
        view.key = key;
        tryVerify(() => view.ready && view.html.indexOf("Zebrafinch") >= 0, 15000);
        begin(view.replyData("reply"), "Quokka answer");
        verify(pane.composer.encrypt && pane.composer.quotesEncrypted);
        // In the open only after a question.
        pane.composer.encrypt = false;
        pane.send(true);
        const encrypt = button("Encrypt and send");
        picture("question");
        verify(!pane.composer.encrypt);
        compare(MailEngine.outboxCount, 0);
        keyClick(Qt.Key_Escape);
        tryVerify(() => !encrypt.visible);
        pane.composer.sign = true;
        pane.composer.attachKey();
        tryVerify(() => pane.composer.attachments.some(a => a.name.startsWith("OpenPGP_0x")), 10000);
        pane.send(true);
        const before = gone.count;
        mouseClick(button("Encrypt and send"));
        agree();
        tryVerify(() => gone.count > before, 20000);
        settled(4);
    }
    function test_6plain() {
        begin({ to: ["ann@good.test"], subject: "Plain" }, "Just words");
        hide("bob@good.test");
        verify(!pane.composer.needsProtecting());
        const before = prompts();
        sendIt();
        settled(5);
        compare(prompts(), before);
    }
    function test_7draft() {
        begin({ to: ["ann@good.test"], subject: "Quokka draft" }, "Quokka draft words");
        pane.composer.sign = true;
        pane.composer.encrypt = true;
        pane.composer.touch();
        const before = prompts();
        pane.close();
        tryVerify(() => pane.composer.savedAt.length > 0, 20000);
        compare(prompts(), before);
        wait(3000);
        // Back out of Drafts, asked for once and as it was.
        MailEngine.openFolder(settings.accountId, "Drafts");
        tryVerify(() => MailEngine.messages.count === 1, 20000);
        view.key = MailEngine.messages.keyAt(0);
        tryVerify(() => view.ready && view.shownKey === view.key, 15000);
        compare(view.protection.failure, "");
        compare(view.subject, "Quokka draft");
        const data = view.draftData();
        verify(data.draftUid.length > 0);
        // One that didn't open is nothing to carry on from.
        answer("CANCEL");
        const again = view.key;
        view.key = "";
        view.key = again;
        tryVerify(() => view.ready && view.protection.failure === "stopped", 15000);
        compare(view.draftData().draftUid, undefined);
        verify(!view.editable());
        answer("open sesame");
        pane.start(data);
        compare(pane.composer.sign, true);
        compare(pane.composer.encrypt, true);
        compare(pane.composer.quotesEncrypted, false);
        verify(editor.getText(0, editor.length).indexOf("Quokka draft words") === 0);
        pane.composer.discard();
    }
    // The names typed after Encrypt was turned on are looked up too.
    function test_7laterNames() {
        begin({ subject: "Later" }, "Words");
        pane.composer.encrypt = true;
        wait(1000);
        compare(pane.composer.uncheckedKeys.length, 0);
        find(pane, i => i.label === "To" && i.setText !== undefined).setText("ann@good.test");
        tryVerify(() => pane.composer.uncheckedKeys.length === 1, 5000);
        find(pane, i => i.label === "To" && i.setText !== undefined).setText("dan@good.test");
        tryVerify(() => pane.composer.missingKeys.length === 1, 5000);
        hide("bob@good.test");
        tryVerify(() => pane.composer.uncheckedKeys.length === 1 && pane.composer.uncheckedKeys[0] === "bob@good.test", 5000);
        pane.composer.discard();
    }
    // A file for each person: taken back all together or not at all.
    function test_7takenBack() {
        const seal = () => {
            begin({ to: ["ann@good.test"], subject: "Quokka back" }, "Quokka back");
            hide("bob@good.test");
            pane.composer.encrypt = true;
            pane.sync();
            let ok = false;
            const after = () => ok = true;
            pane.composer.protectFinished.connect(after);
            pane.composer.protect(["ann@good.test", "bob@good.test"]);
            tryVerify(() => ok, 10000);
            pane.composer.protectFinished.disconnect(after);
        };
        seal();
        verify(pane.composer.sendWithUndo(600));
        tryVerify(() => MailEngine.outboxCount === 2, 10000);
        MailEngine.openFolder(settings.accountId, ".outbox");
        tryVerify(() => MailEngine.messages.count === 2, 10000);
        const names = [0, 1].map(i => MailEngine.messages.keyAt(i).split("\u001f").pop());
        // One has just gone to the server.
        const path = DesktopTest.find("/tmp/home", names[0]);
        verify(path.length > 0, names[0]);
        verify(DesktopTest.rename(path, path + ".sending"));
        verify(!pane.composer.undoSend());
        compare(MailEngine.outboxCount, 1);
        verify(!MailEngine.cancelOutbox(settings.accountId, names[1]));
        compare(MailEngine.outboxCount, 1);
        // Both still there: either name takes the two.
        verify(DesktopTest.rename(path + ".sending", path));
        verify(MailEngine.cancelOutbox(settings.accountId, names[1]));
        compare(MailEngine.outboxCount, 0);
        seal();
        verify(pane.composer.sendWithUndo(600));
        tryVerify(() => MailEngine.outboxCount === 2, 10000);
        verify(pane.composer.undoSend());
        compare(MailEngine.outboxCount, 0);
        pane.composer.discard();
        MailEngine.openFolder(settings.accountId, "INBOX");
    }
    // An account that encrypts turns it on for the message, and one that
    // doesn't never turns it off.
    function test_7otherAccount() {
        ring.setStartsWith("elsewhere", "encrypt", true);
        ring.setStartsWith("elsewhere", "sign", true);
        begin({ to: ["ann@good.test"], subject: "From" }, "Words");
        verify(!pane.composer.encrypt && !pane.composer.sign);
        pane.composer.sendFrom("elsewhere", "");
        verify(pane.composer.encrypt && pane.composer.sign);
        pane.composer.sendFrom(settings.accountId, "");
        verify(pane.composer.encrypt && pane.composer.sign);
        pane.composer.discard();
    }
    // gpg can't find the private key it listed a moment ago: nothing is
    // signed with another one instead.
    function test_7signerGone() {
        begin({ to: ["ann@good.test"], subject: "Quokka unsent" }, "Quokka unsent");
        pane.composer.sign = true;
        pane.composer.encrypt = true;
        ClipboardTest.writeFile("/tmp/gpg-mode", "signer");
        pane.said = "";
        pane.send(true);
        agree();
        tryVerify(() => pane.said.length > 0, 10000);
        ClipboardTest.writeFile("/tmp/gpg-mode", "");
        compare(pane.said, "Not sent. You need a key of your own first: Settings, Accounts, Encryption.");
        compare(MailEngine.outboxCount, 0);
        pane.composer.discard();
    }
    function test_7plainDraftKept() {
        begin({ to: ["ann@good.test"], subject: "Open draft" }, "Written in the open");
        pane.composer.touch();
        pane.close();
        MailEngine.openFolder(settings.accountId, "Drafts");
        tryVerify(() => MailEngine.messages.count === 1 && MailEngine.messageInfo(MailEngine.messages.keyAt(0)).subject === "Open draft", 20000);
        view.key = MailEngine.messages.keyAt(0);
        tryVerify(() => view.ready && view.shownKey === view.key, 15000);
        pane.start(view.draftData());
        ClipboardTest.writeFile("/tmp/gpg-mode", "nosecret");
        pane.said = "";
        pane.composer.encrypt = true;
        tryVerify(() => pane.said.length > 0, 10000);
        verify(pane.said.indexOf("The copy already in Drafts isn't encrypted.") > 0, pane.said);
        // With a key it is replaced by one that is.
        ClipboardTest.writeFile("/tmp/gpg-mode", "");
        pane.composer.touch();
        pane.composer.flushDraft();
        tryVerify(() => pane.composer.savedAt.length > 0, 20000);
        wait(3000);
        pane.composer.discard();
        MailEngine.openFolder(settings.accountId, "INBOX");
        wait(1000);
    }
    function test_8settings() {
        pane.visible = false;
        settings.visible = true;
        settings.expanded = true;
        let row = null;
        tryVerify(() => (row = anywhere(i => i.visible && i.text === "Save public key")) !== null, 10000);
        wait(500);
        picture("settings");
        const make = button("Make a new key");
        const before = prompts();
        mouseClick(make);
        tryVerify(() => !make.enabled, 5000);
        tryVerify(() => make.enabled, 30000);
        verify(prompts() > before);
        // The person's new key is there, and the older one still opens mail.
        tryVerify(() => keysShown() === 2, 10000);
        picture("two-keys");
        ring.setStartsWith(settings.accountId, "encrypt", true);
        pane.start({ to: ["ann@good.test"] });
        verify(pane.composer.encrypt && !pane.composer.sign);
        pane.composer.discard();
    }
    function keysShown() {
        let n = 0;
        const count = i => {
            if (i.visible && i.text === "Save public key" && i.clicked !== undefined) {
                ++n;
            }
            for (const c of i.children) {
                count(c);
            }
        };
        count(settings);
        return n;
    }
}
