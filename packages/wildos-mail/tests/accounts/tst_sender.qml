import QtQuick
import QtTest
import WildOS.Mail

// The menu on a message's sender, a click in the empty space under the words
// of a new message, and folders closing in the folder pane.
TestCase {
    id: test
    name: "sender"
    when: windowShown
    width: 900
    height: 700
    visible: true

    property var asked: []
    ReadingPane {
        id: reading
        anchors.fill: parent
        visible: false
        onAddContact: (name, address) => test.asked.push(["contact", name, address])
        onOpenLink: (url, text) => test.asked.push(["link", url])
    }
    ComposePane {
        id: pane
        anchors.fill: parent
        visible: false
    }
    FolderPane {
        id: folders
        width: 236
        height: parent.height
        visible: false
    }
    function find(item, wanted) {
        if (wanted(item)) {
            return item;
        }
        for (const c of item.children) {
            const f = find(c, wanted);
            if (f) {
                return f;
            }
        }
        return null;
    }
    function root(item) {
        while (item.parent) {
            item = item.parent;
        }
        return item;
    }
    function shown(words) {
        return find(root(test), i => i.visible && i.text === words && i.width > 0);
    }
    function choose(words) {
        const name = shown("Ann");
        verify(name);
        mouseClick(name, 5, name.height / 2, Qt.RightButton);
        tryVerify(() => shown(words) !== null);
        wait(300);
        mouseClick(shown(words));
        wait(300);
    }

    function test_1account() {
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        tryVerify(() => MailEngine.messages.count >= 3, 20000);
    }
    function test_2sender() {
        reading.visible = true;
        reading.messageKey = MailEngine.messages.keyAt(0);
        tryVerify(() => shown("Ann") !== null, 15000);
        choose("Add to contacts");
        compare(asked, [["contact", "Ann", "ann@good.test"]]);
        choose("New message");
        compare(asked[1], ["link", "mailto:ann@good.test"]);
        // Far along the row is not the sender.
        const name = shown("Ann");
        mouseClick(name, name.width - 5, name.height / 2, Qt.RightButton);
        wait(300);
        compare(shown("Add to contacts"), null);
        reading.visible = false;
    }
    function test_3emptySpace() {
        pane.visible = true;
        pane.start({});
        const editor = find(pane, i => i.placeholderText !== undefined && i.textDocument !== undefined);
        verify(editor);
        wait(300);
        const at = editor.mapToItem(pane, 200, editor.height + 120);
        verify(at.y < pane.height - 60);
        editor.focus = false;
        mouseClick(pane, at.x, at.y);
        verify(editor.activeFocus);
        keyClick("a");
        keyClick("b");
        editor.cursorPosition = 0;
        mouseClick(pane, at.x, at.y);
        compare(editor.cursorPosition, 2);
        keyClick("c");
        compare(editor.getText(0, editor.length), "abc");
    }
    function test_4folders() {
        folders.visible = true;
        tryVerify(() => shown("2026") !== null, 15000);
        const before = MailEngine.folderName;
        // The arrow sits left of the name and its icon.
        function arrow() {
            const name = shown("Bills");
            mouseClick(name, -48 + 10, name.height / 2);
        }
        arrow();
        tryVerify(() => shown("2026") === null);
        verify(shown("Clients") !== null);
        compare(MailEngine.folderName, before);
        arrow();
        tryVerify(() => shown("2026") !== null);
        mouseClick(shown("Bills"));
        tryCompare(MailEngine, "folderName", "Bills");
        find(folders, i => i.model === MailEngine.folders).forceActiveFocus();
        keyClick(Qt.Key_Left);
        tryVerify(() => shown("2026") === null);
        keyClick(Qt.Key_Right);
        tryVerify(() => shown("2026") !== null);
    }
}
