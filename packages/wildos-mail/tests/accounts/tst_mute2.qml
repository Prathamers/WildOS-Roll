import QtQuick
import QtTest
import WildOS.Mail

// Mail opened again on another folder, with mail that came while it was
// closed.
TestCase {
    name: "mute2"
    SignalSpy { id: news; target: MailEngine; signalName: "newMail" }

    function test_again() {
        const id = MailEngine.accounts[0].id;
        compare(MailEngine.mutedConversations.length, 1);
        MailEngine.openFolder(id, "Archive");
        tryVerify(() => MailEngine.accounts[0].connected === true, 15000);
        // plan4 was put back in the Inbox; plan7 joins the rest here.
        tryCompare(MailEngine.messages, "count", 6, 30000);
        wait(3000);
        console.info("POST plan8");
        tryCompare(MailEngine.messages, "count", 7, 30000);
        MailEngine.openFolder("", "inbox");
        tryCompare(MailEngine.messages, "count", 9, 20000);
        wait(4000);
        compare(MailEngine.messages.count, 9);
        compare(news.count, 0);
    }
}
