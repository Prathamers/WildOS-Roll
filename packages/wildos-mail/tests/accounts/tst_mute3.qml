import QtQuick
import QtTest
import WildOS.Mail

// The mail kept on this PC is gone and all of it is fetched again.
TestCase {
    name: "mute3"
    function test_fetched() {
        compare(MailEngine.mutedConversations.length, 1);
        MailEngine.openFolder("", "inbox");
        tryVerify(() => MailEngine.accounts[0].connected === true, 15000);
        tryCompare(MailEngine.messages, "count", 9, 30000);
        wait(6000);
        compare(MailEngine.messages.count, 9);
    }
}
