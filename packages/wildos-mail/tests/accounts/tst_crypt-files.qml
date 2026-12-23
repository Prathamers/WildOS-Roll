import QtQuick
import QtTest
import WildOS.Mail
import WildOS.UI as UI

// Files out of an encrypted message looked at and opened. cases.sh watches
// the disk and lists every file that was written.
TestCase {
    name: "crypt-files"
    when: windowShown
    width: 900
    height: 760
    visible: true

    Rectangle {
        id: place
        anchors.fill: parent
        color: MailStyle.paneSolid
    }
    ReadingPane {
        id: pane
        anchors.fill: parent
    }
    ComposePane {
        id: writing
        anchors.fill: parent
        visible: false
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
    function viewer(where) {
        return find(where, i => i.canSave !== undefined && i.place !== undefined);
    }
    function look(where, name) {
        mouseClick(find(where, i => i.ending !== undefined && i.name === name));
        const v = viewer(where);
        tryVerify(() => v.opened && v.file.name === name, 5000);
        return v;
    }
    function test_1open() {
        account(4);
        pane.messageKey = keyOf("Sealed files");
        tryVerify(() => pane.view.ready && pane.view.attachments.length === 5, 15000);
        compare(pane.view.protection.failure, "");
        console.log("OPENED");
    }
    function test_2look_data() {
        return [{ tag: "Zebra-notes.txt" }, { tag: "Zebra-page.html" }, { tag: "Zebra-plan.docx" }, { tag: "Zebra-broken.pdf" }];
    }
    function test_2look(d) {
        const v = look(pane, d.tag);
        if (d.tag.endsWith("docx")) {
            tryVerify(() => find(v, i => i.pageCount === 1 && i.shown) !== null, 15000);
        }
        wait(1000);
        picture(d.tag);
        keyClick(Qt.Key_Escape);
        verify(!pane.previewing);
    }
    // A file in an ordinary letter that came inside it.
    function test_2lookDeeper() {
        const v = look(pane, "Zebra-letter.eml");
        let inner = null;
        tryVerify(() => (inner = find(v, i => i.ending !== undefined && i.name === "Zebra-deep.txt")) !== null, 5000);
        mouseClick(inner);
        wait(1000);
        picture("deeper");
        const letter = Qt.createQmlObject("import WildOS.Mail; MessageView {}", pane);
        letter.key = pane.view.previewFile(4).toString();
        tryVerify(() => letter.ready && letter.attachments.length === 1, 5000);
        verify(!letter.protection.encrypted);
        verify(letter.previewFile(0).toString().startsWith("file:///tmp/run"));
        letter.openAttachment(0);
        wait(500);
        letter.destroy();
        keyClick(Qt.Key_Escape);
        keyClick(Qt.Key_Escape);
        tryVerify(() => !pane.previewing);
    }
    function test_3openElsewhere() {
        for (let i = 0; i < 5; ++i) {
            pane.view.openAttachment(i);
        }
        wait(1000);
    }
    // The same files on their way in a forward.
    function test_4forward() {
        const data = pane.view.replyData("forward");
        pane.visible = false;
        writing.visible = true;
        writing.start(data);
        tryVerify(() => writing.composer.attachments.length === 5, 10000);
        writing.composer.encrypt = false;
        wait(500);
        look(writing, "Zebra-plan.docx");
        wait(1500);
        keyClick(Qt.Key_Escape);
        writing.close();
        wait(2000);
    }
}
