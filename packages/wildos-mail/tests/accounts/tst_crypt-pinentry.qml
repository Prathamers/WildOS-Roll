import QtQuick
import QtTest
import WildOS.Mail
import WildOS.UI as UI

// An encrypted message opened with the system's own passphrase window, which
// cases.sh finds on a screen inside the container and types into.
TestCase {
    name: "crypt-pinentry"
    when: windowShown
    width: 900
    height: 760
    visible: true

    Rectangle {
        id: place
        anchors.fill: parent
        color: MailStyle.paneSolid
    }
    MessageView {
        id: view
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
    function test_open() {
        account(4);
        view.key = keyOf("Outer");
        tryVerify(() => view.ready, 60000);
        compare(view.protection.failure, "");
        verify(view.html.indexOf("Zebrafinch") >= 0);
    }
}
