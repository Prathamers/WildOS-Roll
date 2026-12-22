import QtQuick
import QtTest
import WildOS.Mail

// An account is added the way AddAccount does, and gets its mail.
TestCase {
    name: "edit1"
    function test_add() {
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        tryCompare(MailEngine.accounts, "length", 1);
        tryVerify(() => MailEngine.accounts[0].connected === true, 15000);
        tryCompare(MailEngine.messages, "count", 3, 15000);
        const id = MailEngine.accounts[0].id;
        const signature = MailEngine.addSignature("Work");
        MailEngine.saveSignature(signature, "Work", "<p>Me</p>");
        const a = MailEngine.account(id);
        a.signatureNew = signature;
        a.aliases = ["other@good.test"];
        MailEngine.updateAccount(a);
        MailEngine.setRules([{ id: "r1", name: "Rule", enabled: true, accountId: id, match: "any", conditions: [{ field: "from", text: "nobody" }], actions: [{ type: "read" }] }]);
        // The words of each message arrive after the list.
        tryCompare(MailEngine, "syncStatus", "", 20000);
        wait(6000);
    }
}
