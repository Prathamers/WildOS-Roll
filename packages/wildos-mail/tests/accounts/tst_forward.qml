import QtQuick
import QtTest
import WildOS.Mail

// Forwarding takes a message's files along; replying leaves them. cases.sh
// delivers the message with files and looks at what was sent.
TestCase {
    name: "forward"
    MessageView { id: view }
    Composer { id: composer }
    // Mail's writing pages, made with nothing in them, to see they load.
    Component { id: pane; ComposePane {} }
    Component { id: signatures; SettingsSignatures {} }
    Component { id: replies; SettingsReplies {} }
    Component { id: event; EventEditor {} }
    Component { id: contact; ContactEditor {} }
    Component { id: tasks; TasksPage {} }

    function test_1pages_data() {
        return [{ tag: "compose", c: pane }, { tag: "signatures", c: signatures }, { tag: "replies", c: replies },
            { tag: "event", c: event }, { tag: "contact", c: contact }, { tag: "tasks", c: tasks }];
    }
    function test_1pages(d) {
        const o = createTemporaryObject(d.c, parent);
        verify(o !== null, d.c.errorString());
    }
    function test_2forward() {
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        tryCompare(MailEngine.messages, "count", 4, 15000);
        // The newest is first.
        view.key = MailEngine.messages.keyAt(0);
        tryVerify(() => view.ready && view.attachments.length === 2, 15000);
        composer.start(view.replyData("reply"));
        compare(composer.attachments.length, 0);
        composer.start(view.replyData("forward"));
        compare(composer.attachments.map(a => a.name), ["plan.txt", "small.png"]);
        composer.to = "bob@good.test";
        verify(composer.send());
        tryCompare(MailEngine, "outboxCount", 0, 20000);
        wait(2000);
    }
}
