import QtQuick
import QtTest
import WildOS.Mail

// Edits that fail or are cancelled. cases.sh checks that nothing on disk
// changed.
Item {
    width: 900
    height: 800
    EditAccount {
        id: edit
        parent: test.parent
    }
    SignalSpy { id: saved; target: edit; signalName: "saved" }
    TestCase {
        id: test
        name: "edit2"
        when: windowShown
        function field(text) {
            const walk = item => {
                if (item.text === text && item.cursorPosition !== undefined) {
                    return item;
                }
                for (const child of item.children || []) {
                    const found = walk(child);
                    if (found) {
                        return found;
                    }
                }
                return null;
            };
            return walk(edit.contentItem);
        }
        function test_failsAndCancel() {
            tryCompare(MailEngine.accounts, "length", 1);
            tryVerify(() => MailEngine.accounts[0].connected === true, 15000);
            edit.edit(MailEngine.accounts[0].id);
            tryVerify(() => edit.opened);
            verify(!field("right"), "the password is not shown");
            const host = field("imap.good.test");
            host.text = "pop3.good.test";
            field("993").text = "995";
            edit.check();
            tryVerify(() => !edit.testing, 20000);
            verify(edit.error.includes("POP3"), edit.error);
            compare(edit.imapFound.imapHost, "imap.good.test");
            edit.close();
            tryVerify(() => !edit.opened);

            // Closed while still checking: the answer comes to nothing.
            edit.edit(MailEngine.accounts[0].id);
            field("imap.good.test").text = "mail.good.test";
            edit.check();
            verify(edit.testing);
            edit.close();
            wait(3000);
            compare(saved.count, 0);
            compare(MailEngine.accounts[0].imapHost, "imap.good.test");
            compare(MailEngine.accounts[0].connected, true);
        }
    }
}
