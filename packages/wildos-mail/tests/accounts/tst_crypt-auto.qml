import QtQuick
import QtTest
import WildOS.Mail
import WildOS.UI as UI

// Mail sent without a window to say anything in: a reply typed in a
// notification and another program's message, for an account that encrypts or
// signs by default. cases.sh reads what arrived.
TestCase {
    name: "crypt-auto"
    when: windowShown
    width: 900
    height: 760
    visible: true

    Rectangle {
        id: place
        anchors.fill: parent
        color: MailStyle.paneSolid
    }
    KeyRing {
        id: ring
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
    property string id
    // From: one notification for each new message, which cases.sh delivers.
    function replyTo(sender, words) {
        const n = DesktopTest.shown.findIndex(s => s.startsWith(sender + "|")) + 1;
        verify(n > 0, sender + " in " + DesktopTest.shown.join(" / "));
        DesktopTest.reply(n, words);
    }
    function arrived(count) {
        tryVerify(() => file("/tmp/work/kept/count-465") === String(count), 30000);
    }
    function send(what) {
        DesktopTest.call("mail.send", JSON.stringify(what));
        tryVerify(() => DesktopTest.answer.length > 0, 30000);
        return DesktopTest.answer;
    }
    function test_1ready() {
        DesktopTest.start();
        Notifier.enabled = true;
        account(3);
        id = MailEngine.accounts[0].id;
        wait(2000);
        console.log("READY FOR MAIL");
        tryVerify(() => DesktopTest.shown.length >= 3, 60000);
        ring.setStartsWith(id, "encrypt", true);
        ring.refresh();
        tryVerify(() => ring.others.length > 0, 10000);
    }
    // Nobody is there to agree to a key that isn't checked.
    function test_2replyUnchecked() {
        const before = DesktopTest.shown.length;
        replyTo("Ann", "Quokka zero");
        tryVerify(() => DesktopTest.shown.length > before, 20000);
        verify(DesktopTest.shown[before].indexOf("You haven't checked the key for ann@good.test") > 0, DesktopTest.shown[before]);
        const no = send({ to: ["ann@good.test"], subject: "Quokka none", text: "Quokka none" });
        verify(no.startsWith("error: ") && no.indexOf("haven't checked") > 0, no);
        compare(MailEngine.outboxCount, 0);
        for (const name of ["ann", "bob"]) {
            ring.setChecked(ring.others.find(k => k.address === name + "@good.test").id, name + "@good.test", true);
        }
    }
    function test_3replyEncrypts() {
        replyTo("Ann", "Quokka one");
        arrived(1);
        compare(prompts(), 0);
    }
    // No key for Don: nothing goes, and the words come back.
    function test_4replyCant() {
        const before = DesktopTest.shown.length;
        replyTo("Don", "Quokka two");
        tryVerify(() => DesktopTest.shown.length > before, 20000);
        const said = DesktopTest.shown[DesktopTest.shown.length - 1];
        verify(said.startsWith("Your reply wasn't sent|") && said.indexOf("dan@good.test") > 0 && said.indexOf("Quokka two") > 0, said);
        compare(MailEngine.outboxCount, 0);
    }
    // A reply to an encrypted message is encrypted whatever the default is,
    // without opening it.
    function test_5replyToEncrypted() {
        ring.setStartsWith(id, "encrypt", false);
        replyTo("Bob", "Quokka three");
        arrived(2);
        compare(prompts(), 0);
        ring.setStartsWith(id, "encrypt", true);
    }
    function test_6program() {
        verify(send({ to: ["ann@good.test"], subject: "Quokka four", text: "Quokka four" }).startsWith("{"), DesktopTest.answer);
        arrived(3);
        const no = send({ to: ["dan@good.test"], cc: ["ann@good.test"], subject: "Quokka five", text: "Quokka five" });
        verify(no.startsWith("error: ") && no.indexOf("dan@good.test") > 0, no);
        // Reading an encrypted message gives the program nothing.
        DesktopTest.call("mail.read", JSON.stringify({ key: keyOf("From Bob") }));
        tryVerify(() => DesktopTest.answer.length > 0, 30000);
        verify(DesktopTest.answer.indexOf("\"encrypted\":true") > 0 && DesktopTest.answer.indexOf("Zebrafinch") < 0, DesktopTest.answer);
        compare(prompts(), 0);
    }
    function test_7programSigns() {
        ring.setStartsWith(id, "encrypt", false);
        ring.setStartsWith(id, "sign", true);
        const no = send({ to: ["ann@good.test"], subject: "Unsigned", text: "Unsigned" });
        verify(no.startsWith("error: ") && no.indexOf("Signing it needs the passphrase") > 0, no);
        compare(prompts(), 0);
        // The person's own reply may ask them.
        replyTo("Ann", "Wombat six");
        arrived(4);
        compare(prompts(), 1);
        // GnuPG remembers it now, so a program's message can be signed.
        verify(send({ to: ["ann@good.test"], subject: "Wombat seven", text: "Wombat seven" }).startsWith("{"), DesktopTest.answer);
        arrived(5);
        compare(prompts(), 1);
        wait(12000);
        compare(file("/tmp/work/kept/count-465"), "5");
    }
}
