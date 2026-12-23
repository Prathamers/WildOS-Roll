import QtQuick
import QtTest
import WildOS.Mail
import WildOS.UI as UI

// Adding keys from files in Settings, the good and the bad, saving the public
// one, and the sender's key from the message menu in Mail's own window.
// cases.sh reads the saved file with plain gpg.
TestCase {
    name: "crypt-keys"
    when: windowShown
    width: 900
    height: 760
    visible: true

    Rectangle {
        id: place
        anchors.fill: parent
        color: MailStyle.paneSolid
    }
    SettingsEncryption {
        id: settings
        width: 700
        x: 20
        y: 20
        accountId: ""
        email: "me@good.test"
        fullName: "Me"
    }
    KeyRing {
        id: ring
    }
    Component {
        id: apart
        MessageWindow {}
    }
    Component {
        id: whole
        Main {}
    }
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
        let top = place;
        while (top.parent) {
            top = top.parent;
        }
        return find(top, test);
    }
    function press(words) {
        let b = null;
        tryVerify(() => (b = anywhere(i => i.visible && i.text === words && i.clicked !== undefined)) !== null, 10000, words);
        // Once a dialog has stopped moving into place.
        wait(400);
        mouseClick(b);
    }
    function picture(name) {
        wait(300);
        let top = place;
        while (top.parent) {
            top = top.parent;
        }
        let done = false;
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
    function account(count) {
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        tryVerify(() => MailEngine.messages.count >= count, 20000);
    }
    function keyOf(subject) {
        for (let i = 0; i < MailEngine.messages.count; ++i) {
            const k = MailEngine.messages.keyAt(i);
            if (MailEngine.messageInfo(k).subject === subject) {
                return k;
            }
        }
        return "";
    }
    // The file pickers belong to the desktop; this picks for them.
    function pick(title, path) {
        const look = item => {
            for (const c of item.data || []) {
                if (c.nameFilters !== undefined && c.title === title) {
                    return c;
                }
                const f = look(c);
                if (f) {
                    return f;
                }
            }
            return null;
        };
        const d = look(settings);
        verify(d !== null, title);
        d.selectedFile = "file://" + path;
        d.close();
        d.accepted();
    }
    function count(words) {
        let n = 0;
        const walk = i => {
            if (i.visible && typeof i.text === "string" && i.text.indexOf(words) >= 0 && (words.indexOf("@") > 0 || i.clicked !== undefined)) {
                ++n;
            }
            for (const c of i.children) {
                walk(c);
            }
        };
        walk(settings);
        return n;
    }

    function test_1open() {
        account(4);
        settings.accountId = MailEngine.accounts[0].id;
        settings.expanded = true;
        tryVerify(() => count("Save public key") === 1, 10000);
        compare(count("dan@good.test"), 0);
    }
    function test_2bad_data() {
        return [{ tag: "words.asc" }, { tag: "empty.asc" }, { tag: "cut.asc" }, { tag: "bent.asc" }, { tag: "bent-private.asc" }, { tag: "renamed.asc" }, { tag: "grafted.asc" }];
    }
    // Said so, whether it shows at once or on adding, and nothing is kept.
    function test_2bad(d) {
        pick("Add a key", "/tmp/keyfiles/" + d.tag);
        tryVerify(() => settings.said.length > 0 || anywhere(i => i.visible && i.text === "Add" && i.clicked !== undefined) !== null, 10000);
        if (settings.said.length === 0) {
            press("Add");
            tryVerify(() => settings.said.length > 0, 10000);
        }
        console.log("said:", settings.said);
        verify(settings.said !== "Added.");
        wait(500);
        compare(count("Save public key"), 1);
        compare(count("dan@good.test"), 0);
        verify(settings.said.indexOf(["words.asc", "empty.asc"].indexOf(d.tag) >= 0 ? "no OpenPGP key" : "damaged") > 0, settings.said);
        settings.said = "";
    }
    // A key for two people: each is trusted by itself, and both are seen.
    function test_3two() {
        pick("Add a key", "/tmp/keyfiles/two.asc");
        press("Add");
        tryVerify(() => count("mallory@good.test") > 0, 10000);
        ring.refresh();
        tryVerify(() => ring.others.some(k => k.address === "mallory@good.test"), 10000);
        const trusted = () => ring.others.find(k => k.address === "mallory@good.test").checked;
        compare(trusted().length, 0);
        wait(300);
        picture("two");
        const box = anywhere(i => i.visible && i.text === "Checked for mallory@good.test" && i.toggled !== undefined);
        verify(box !== null && anywhere(i => i.visible && i.text === "Checked for bob@good.test" && i.toggled !== undefined) !== null);
        mouseClick(box, 10, box.height / 2);
        wait(500);
        ring.refresh();
        tryVerify(() => trusted().length === 1, 5000);
        compare(trusted()[0], "mallory@good.test");
        picture("two-ticked");
        verify(!anywhere(i => i.visible && i.text === "Checked for bob@good.test" && i.toggled !== undefined).checked);
    }
    function test_3public() {
        pick("Add a key", "/tmp/keyfiles/dan.asc");
        tryVerify(() => anywhere(i => i.visible && i.text === "Add this key?") !== null, 10000);
        picture("public");
        // Not before a yes.
        compare(count("dan@good.test"), 0);
        press("Cancel");
        wait(500);
        compare(count("dan@good.test"), 0);
        pick("Add a key", "/tmp/keyfiles/dan.asc");
        press("Add");
        tryVerify(() => count("dan@good.test") === 1, 10000);
        compare(settings.said, "Added.");
    }
    function test_4private() {
        const before = prompts();
        pick("Add a key", "/tmp/keyfiles/mine.asc");
        tryVerify(() => anywhere(i => i.visible && i.text === "Add your key?") !== null, 10000);
        picture("private");
        press("Add");
        tryVerify(() => count("Save public key") === 2, 10000);
        verify(prompts() - before <= 1);
    }
    function test_5save() {
        press("Save public key");
        wait(300);
        pick("Save your public key", "/tmp/saved.asc");
        tryVerify(() => settings.said.indexOf("Saved.") === 0, 10000);
    }
    function test_6menu() {
        const window = whole.createObject(null, { width: 1200, height: 1000, visible: true });
        verify(window !== null);
        tryVerify(() => window.active, 5000);
        const k = keyOf("Stranger");
        MailEngine.selected = k;
        const within = test => find(window.contentItem.parent || window.contentItem, test);
        let note = null;
        tryVerify(() => (note = within(i => i.visible && i.signing !== undefined && i.encryption !== undefined && i.signature === "unknownKey")) !== null, 15000);
        const more = within(i => i.visible && i.tip === "More actions" && i.iconName === "more");
        mouseClick(more);
        let row = null;
        tryVerify(() => (row = within(i => i.visible && i.text === "Add the sender's key" && i.triggered !== undefined)) !== null, 5000);
        wait(400);
        // All of the menu is in sight, down to its last row.
        const last = within(i => i.visible && i.text === "Delete" && i.triggered !== undefined);
        verify(last.mapToItem(null, 0, last.height).y < window.height && last.ListView.view.contentHeight <= last.ListView.view.height);
        mouseClick(row);
        let add = null;
        tryVerify(() => (add = within(i => i.visible && i.text === "Add" && i.kind === "primary")) !== null, 10000);
        compare(note.signature, "unknownKey");
        mouseClick(add);
        tryVerify(() => within(i => i.visible && i.signing !== undefined && i.signature === "unchecked") !== null, 15000);
        // Nothing can be answered while it is still opening, here or in a
        // window of its own.
        const shown = words => within(i => i.visible && i.text === words) !== null;
        ClipboardTest.writeFile("/tmp/pinentry-answer", "WAIT");
        const before = prompts();
        const outer = keyOf("Outer");
        MailEngine.selected = outer;
        tryVerify(() => prompts() === before + 1, 10000);
        window.reply("reply");
        verify(!window.composing);
        tryVerify(() => shown("This message is still opening."), 3000);
        const message = apart.createObject(null, { messageKey: outer, main: window });
        wait(1000);
        message.reply("forward");
        wait(300);
        verify(!window.composing);
        message.close();
        message.destroy();
        ClipboardTest.writeFile("/tmp/pinentry-answer", "CANCEL");
        tryVerify(() => within(i => i.visible && i.failure === "stopped" && i.encryption !== undefined) !== null, 10000);
        window.reply("reply");
        tryVerify(() => window.composing, 5000);
        const composer = within(i => i.composer !== undefined && i.protectedThen !== undefined).composer;
        verify(composer.encrypt && composer.quotesEncrypted);
        composer.discard();
        // A draft that didn't open isn't replaced with nothing.
        MailEngine.openFolder(settings.accountId, "Drafts");
        tryVerify(() => MailEngine.messages.count === 1 && MailEngine.messageInfo(MailEngine.messages.keyAt(0)).address === "me@good.test", 20000);
        window.composing = false;
        MailEngine.selected = MailEngine.messages.keyAt(0);
        tryVerify(() => within(i => i.visible && i.failure === "stopped" && i.encryption !== undefined) !== null, 10000);
        window.editDraft();
        verify(!window.composing);
        tryVerify(() => shown("This draft can't be edited until it opens."), 3000);
        wait(6000);
        MailEngine.openFolder(settings.accountId, "Drafts");
        wait(1000);
        compare(MailEngine.messages.count, 1);
        window.destroy();
    }
}
