import QtQuick
import QtTest
import WildOS.Mail
import WildOS.UI as UI

// Reading signed and encrypted mail, made with plain gpg by crypt.py: what
// Mail says about each message, and that hostile ones show nothing they
// shouldn't. cases.sh counts prompts, watches the disk and listens for
// anything fetched from the web.
TestCase {
    name: "crypt-read"
    when: windowShown
    width: 900
    height: 700
    visible: true

    Rectangle {
        anchors.fill: parent
        color: MailStyle.paneSolid
    }
    ReadingPane {
        id: pane
        anchors.fill: parent
    }
    MessageView {
        id: other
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
    function note() {
        return find(pane, i => i.visible && i.encryption !== undefined && i.signing !== undefined);
    }
    function picture(name) {
        wait(300);
        let done = false;
        verify(topOf(pane).grabToImage(r => { r.saveToFile("/out/" + name + ".png"); done = true; }));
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
    function keyOf(subject) {
        for (let i = 0; i < MailEngine.messages.count; ++i) {
            const k = MailEngine.messages.keyAt(i);
            if (MailEngine.messageInfo(k).subject === subject) {
                return k;
            }
        }
        return "";
    }
    function open(subject) {
        const k = keyOf(subject);
        verify(k.length > 0, subject);
        pane.messageKey = k;
        tryVerify(() => pane.view.ready && pane.view.shownKey === k, 15000);
        compare(pane.view.error, "");
        wait(50);
        return pane.view;
    }

    function test_1account() {
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        tryVerify(() => MailEngine.messages.count >= 31, 20000);
        // Listing them, and time for the copy kept on this PC.
        wait(3000);
        compare(prompts(), 0);
    }
    function test_2encrypted() {
        const v = open("Outer");
        compare(prompts(), 1);
        compare(v.subject, "Holiday plans");
        compare(v.protection.encrypted, true);
        compare(v.protection.failure, "");
        compare(v.protection.signature, "unchecked");
        compare(v.protection.signerAddress, "ann@good.test");
        verify(v.html.indexOf("Zebrafinch at noon") >= 0);
        verify(v.html.indexOf("8088") < 0, v.html);
        compare(v.remoteImages, 0);
        v.showPictures = true;
        verify(!v.showPictures);
        compare(v.attachments.length, 1);
        const at = v.previewFile(0).toString();
        verify(at.indexOf("/tmp/runtime/wildos-mail-") > 0, at);
        const n = note();
        verify(n && n.encryption === "Encrypted" && n.signing.indexOf("isn't trusted yet") > 0);
        picture("encrypted");
        // A reply starts encrypted; what the server lists stays as it was.
        const data = v.replyData("reply");
        verify(data.encrypted && data.decrypted);
        compare(MailEngine.messageInfo(v.shownKey).subject, "Outer");
        compare(MailEngine.messageInfo(v.shownKey).preview.indexOf("Zebra"), -1);
    }
    function test_3states_data() {
        return [
            { tag: "Signed", signature: "unchecked", words: "Signed words" },
            { tag: "Changed after", signature: "changed", words: "Signed lies" },
            { tag: "Eve as Ann", signature: "otherAddress", words: "Signed words" },
            { tag: "Stranger", signature: "unknownKey", words: "Signed words", key: true },
            { tag: "Bent signature", signature: "unreadable", words: "Signed words" },
            { tag: "Not for me", failure: "noKey" },
            { tag: "No MDC", failure: "changed" },
            { tag: "Flipped new", failure: "changed" },
            { tag: "Flipped old", failure: "changed" },
            { tag: "Smime", failure: "smime" },
            { tag: "Efail", encrypted: true, partial: true, words: "Zebrafinch to steal" },
            { tag: "Inline secret", encrypted: true, words: "Zebrafinch inline <b>not bold</b>" },
            { tag: "Inline signed", signature: "unchecked", partial: true, words: "Clearly signed" },
            { tag: "Partly signed", signature: "unchecked", partial: true, words: "Signed words" },
            { tag: "Page", encrypted: true }
        ];
    }
    function test_3states(d) {
        const before = prompts();
        const v = open(d.tag);
        const p = v.protection;
        compare(p.failure, d.failure || "");
        compare(p.signature, d.signature || "");
        compare(p.partial, d.partial === true);
        compare(p.encrypted, d.encrypted === true || d.failure !== undefined);
        compare(v.offersKey, d.key === true);
        if (d.failure) {
            compare(v.html, "");
            compare(v.plainText, "");
            compare(v.attachments.length, 0);
        } else if (d.words) {
            compare(v.plainText.trim(), d.words);
        }
        if (d.encrypted) {
            verify(v.html.indexOf("8088") < 0, v.html);
        }
        verify(v.html.indexOf("Evil") < 0 && v.html.indexOf("Outside") < 0 && v.html.indexOf("Pay this") < 0);
        verify(prompts() - before <= 1);
        verify(note() !== null);
        if (p.signature !== "verified") {
            verify(!note().good);
        }
        picture(d.tag.replace(/ /g, "-").toLowerCase());
    }
    // Encrypted words tucked into a layout aren't opened at all.
    function test_4notOpened() {
        const before = prompts();
        const v = open("Hidden inside");
        verify(v.html.indexOf("Zebrafinch") < 0 && v.plainText.indexOf("Zebrafinch") < 0);
        compare(prompts(), before);
    }
    function test_4ordinary() {
        for (const s of ["Plain letter", "Pretender", "Letter 1"]) {
            const v = open(s);
            compare(Object.keys(v.protection).length, 0);
            compare(note(), null);
            verify(!v.replyData("reply").encrypted);
        }
    }
    function test_5unsignedParts() {
        const v = open("Partly signed");
        v.showUnprotected = true;
        tryVerify(() => v.ready && v.showUnprotected && v.plainText.indexOf("Pay this") >= 0, 10000);
        compare(v.protection.signature, "");
        verify(!note().good);
        // With an encrypted part among them, that part stays shut.
        const e = open("Efail");
        verify(!e.showUnprotected);
        const before = prompts();
        e.showUnprotected = true;
        tryVerify(() => e.ready && e.html.indexOf("Outside") >= 0, 10000);
        verify(e.html.indexOf("Zebrafinch") < 0 && e.plainText.indexOf("Zebrafinch") < 0);
        compare(prompts(), before);
    }
    function test_6refused() {
        answer("CANCEL");
        let before = prompts();
        let v = open("Inline secret");
        compare(v.protection.failure, "stopped");
        compare(v.plainText, "");
        compare(prompts(), before + 1);
        picture("refused");
        // Not opened, but answered as what it is.
        verify(v.replyData("reply").encrypted);
        verify(!v.editable());
        // Given now, from the link in the note.
        answer("open sesame");
        const link = find(pane, i => i.visible && i.text === "Open it");
        mouseClick(link);
        tryVerify(() => v.ready && v.plainText.indexOf("Zebrafinch") >= 0, 10000);
        compare(prompts(), before + 2);
        // Another program or a notification never brings up a prompt.
        other.setUnattended();
        before = prompts();
        other.key = keyOf("Outer");
        tryVerify(() => other.ready && other.shownKey === other.key, 10000);
        compare(other.protection.failure, "closed");
        compare(other.plainText, "");
        compare(prompts(), before);
    }
    function test_7trusting() {
        let v = open("Signed");
        const k = find(pane, i => i.visible && i.text === "Key");
        mouseClick(k);
        let button = null;
        tryVerify(() => (button = find(topOf(pane), i => i.visible && i.text === "It's the same")) !== null, 5000);
        picture("fingerprint");
        mouseClick(button);
        tryVerify(() => v.ready && v.protection.signature === "verified", 10000);
        verify(note().good);
        compare(note().signing, "Signed by Ann (ann@good.test) (verified)");
        wait(400);
        picture("verified");
        // Trusted for Ann's address and no other.
        v = open("Eve as Ann");
        compare(v.protection.signature, "otherAddress");
    }
    // Signed by Ann for certain, but perhaps not sent as it is shown.
    function test_7verified_data() {
        return [
            { tag: "Kept headers" },
            { tag: "Trimmed by a list" },
            { tag: "Sent on", to: "eve@good.test" },
            { tag: "Added reader", to: "me@good.test" },
            { tag: "Hidden reader", to: "me@good.test, eve@good.test" },
            { tag: "Again", date: true },
            { tag: "Other sender", from: "eve@good.test" },
            { tag: "Sent on sealed", to: "eve@good.test" },
            { tag: "Sent on inside", to: "eve@good.test" }
        ];
    }
    function test_7verified(d) {
        const v = open(d.tag);
        const p = v.protection;
        const same = !d.to && !d.from && !d.date;
        compare(p.signature, same ? "verified" : "otherHeaders");
        compare(note().good, same);
        compare(p.signedTo, d.to || "");
        compare(p.signedFrom, d.from || "");
        compare(p.signedDate.length > 0, d.date === true);
        verify(same === (note().differs.length === 0));
        picture(d.tag.replace(/ /g, "-").toLowerCase());
    }
    // Known to be encrypted while the prompt is still up.
    function test_7while() {
        answer("WAIT");
        const k = keyOf("Page");
        const before = prompts();
        pane.messageKey = "";
        pane.messageKey = k;
        tryVerify(() => prompts() === before + 1, 10000);
        tryVerify(() => pane.view.protection.failure === "opening", 5000);
        verify(!pane.view.ready && pane.view.loading);
        verify(pane.view.replyData("reply").encrypted);
        verify(!pane.view.answerable() && !pane.view.editable());
        compare(note().encryption, "This message is encrypted, and is still opening.");
        verify(!note().good);
        picture("opening");
        answer("open sesame");
        tryVerify(() => pane.view.ready, 10000);
        verify(pane.view.answerable());
        compare(pane.view.protection.failure, "");
        compare(prompts(), before + 1);
    }
    function topOf(item) {
        while (item.parent) {
            item = item.parent;
        }
        return item;
    }
    function test_8senderKey() {
        const v = open("Stranger");
        mouseClick(find(pane, i => i.visible && i.text === "Add the sender's key"));
        let add = null;
        tryVerify(() => (add = find(topOf(pane), i => i.visible && i.text === "Add" && i.kind === "primary")) !== null, 10000);
        compare(v.protection.signature, "unknownKey");
        picture("adding");
        mouseClick(add);
        tryVerify(() => v.ready && v.protection.signature === "unchecked", 10000);
    }
    function test_9search() {
        const before = prompts();
        MailEngine.search("Zebrafinch");
        wait(3000);
        compare(MailEngine.messages.count, 0);
        compare(prompts(), before);
        MailEngine.search("");
    }
}
