import QtQuick
import QtTest
import WildOS.Mail

// Edits that are kept, each in use at once. cases.sh delivers message 4
// before this runs, 5 while it runs, and looks at the files afterwards.
TestCase {
    name: "edit3"
    property var answer: null
    property string id
    Connections {
        target: MailEngine
        function onAccountTested(ok, message, details) {
            answer = { ok: ok, message: message, details: details };
        }
    }
    Composer { id: composer }

    function change(values) {
        return Object.assign({}, MailEngine.account(id), values);
    }
    function send(subject) {
        composer.start({ accountId: id });
        composer.accountId = id;
        composer.to = "ann@good.test";
        composer.subject = subject;
        composer.bodyHtml = "<p>Hello</p>";
        composer.bodyText = "Hello";
        verify(composer.send());
        // Written to the Outbox first, then sent.
        wait(2000);
    }
    function initTestCase() {
        tryCompare(MailEngine.accounts, "length", 1);
        id = MailEngine.accounts[0].id;
        tryVerify(() => MailEngine.accounts[0].connected === true, 15000);
        tryCompare(MailEngine.messages, "count", 4, 15000);
    }
    // The same mailbox under another name, checked with the kept password.
    function test_1rename() {
        const s = change({ imapHost: "mail.good.test", smtpPort: 466 });
        answer = null;
        MailEngine.testAccount(s, "");
        tryVerify(() => answer !== null, 20000);
        verify(answer.ok, answer.message);
        s.smtpMechanism = answer.details.smtpMechanism;
        MailEngine.changeServers(s, "");
        compare(MailEngine.messages.count, 4);
        tryVerify(() => MailEngine.accounts[0].connected === true, 15000);
        compare(MailEngine.accounts[0].imapHost, "mail.good.test");
        compare(MailEngine.accounts[0].aliases, ["other@good.test"]);
        wait(2000);
        compare(MailEngine.messages.count, 4);
        compare(MailEngine.problems.length, 0);
        send("After the change");
        tryCompare(MailEngine, "outboxCount", 0, 20000);
    }
    // Saved although it doesn't work, then put right, both while Mail runs.
    function test_2anyway() {
        MailEngine.changeServers(change({ imapPort: 9999, smtpPort: 9998 }), "");
        tryCompare(MailEngine, "problems", MailEngine.problems, 1);
        tryVerify(() => MailEngine.problems.length === 1, 20000);
        verify(MailEngine.problems[0].text.includes("mail.good.test"), MailEngine.problems[0].text);
        verify(MailEngine.problems[0].text.includes("9999"));
        compare(MailEngine.messages.count, 4);
        MailEngine.changeServers(change({ imapPort: 993, smtpPort: 587, smtpSecurity: "starttls", smtpMechanism: "PLAIN" }), "");
        compare(MailEngine.problems.length, 0);
        tryVerify(() => MailEngine.accounts[0].connected === true, 15000);
        send("After putting it right");
        tryCompare(MailEngine, "outboxCount", 0, 20000);
    }
    // A server that never answers is still being tried when the settings
    // change again: its answer must not hold up or overwrite the new one's.
    function test_3whileTrying() {
        MailEngine.changeServers(change({ imapHost: "void.good.test" }), "");
        wait(1500);
        const start = Date.now();
        MailEngine.changeServers(change({ imapHost: "half.good.test" }), "");
        tryVerify(() => MailEngine.accounts[0].connected === true, 20000);
        console.info("connected after", (Date.now() - start) / 1000);
        wait(2000);
        compare(MailEngine.problems.length, 0);
        compare(MailEngine.messages.count, 4);
    }
    function test_4password() {
        MailEngine.changeServers(change({}), "wrong");
        tryVerify(() => MailEngine.problems.length === 1, 20000);
        compare(MailEngine.problems[0].kind, "password");
        MailEngine.changeServers(change({ imapHost: "mail.good.test" }), "right");
        tryVerify(() => MailEngine.accounts[0].connected === true, 15000);
        compare(MailEngine.problems.length, 0);
    }
    function test_5newMail() {
        console.info("READY FOR MAIL");
        tryCompare(MailEngine.messages, "count", 5, 40000);
        wait(4000);
    }
}
