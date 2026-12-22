import QtQuick
import QtTest
import WildOS.Mail

// What Mail says about each way a server can be wrong, and how soon.
TestCase {
    name: "servers"
    property var answer: null

    Connections {
        target: MailEngine
        function onAccountTested(ok, message, details) {
            answer = { ok: ok, message: message, details: details };
        }
    }
    readonly property var good: ({
        email: "me@good.test", user: "me@good.test", provider: "other",
        imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
        smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
    })

    function test_answers_data() {
        const imap = "imap.good.test";
        return [
            { tag: "works", change: {}, ok: true },
            { tag: "dead IPv6, working IPv4", change: { imapHost: "half.good.test", smtpHost: "half.good.test" }, ok: true },
            { tag: "STARTTLS out", change: { smtpPort: 587, smtpSecurity: "starttls" }, ok: true },
            { tag: "only LOGIN", change: { smtpPort: 466 }, ok: true, mechanism: "LOGIN" },
            { tag: "own outgoing name", change: { smtpPort: 467, smtpUser: "sender" }, ok: true },
            { tag: "outgoing name missing", change: { smtpPort: 467 }, says: ["smtp.good.test", "password"] },
            { tag: "no sign-in", change: { smtpPort: 468, smtpSignIn: false }, ok: true },
            { tag: "POP3", change: { imapHost: "pop3.good.test", imapPort: 995 }, says: ["pop3.good.test", "POP3"], found: imap },
            { tag: "POP3, no SSL", change: { imapHost: "pop3.good.test", imapPort: 110, imapSecurity: "none" }, says: ["POP3"], found: imap },
            { tag: "no such name", change: { imapHost: "nowhere.invalid" }, says: ["no server called nowhere.invalid"] },
            { tag: "no answer from DNS", change: { imapHost: "nowhere.example" }, says: ["look up nowhere.example"], within: 40 },
            { tag: "refused", change: { imapPort: 9999 }, says: [imap, "refused", "9999"] },
            { tag: "outgoing refused", change: { smtpPort: 9998 }, says: ["smtp.good.test", "refused", "9998"] },
            { tag: "nothing answers", change: { imapHost: "void.good.test" }, says: ["void.good.test", "didn't answer", "993"], within: 25 },
            { tag: "silent", change: { imapPort: 9940, imapSecurity: "none" }, says: [imap, "said nothing", "9940"], within: 25 },
            { tag: "wrong name", change: { imapHost: "wrong.name.test" }, says: ["wrong.name.test", "different server name"] },
            { tag: "expired", change: { imapPort: 9931 }, says: [imap, "out of date"] },
            { tag: "unknown issuer", change: { imapPort: 9932 }, says: [imap, "trust"] },
            { tag: "SSL on a plain port", change: { imapPort: 143 }, says: [imap, "secure connection", "143"] },
            { tag: "outgoing SSL on 587", change: { smtpPort: 587 }, says: ["smtp.good.test", "secure connection", "587"] },
            { tag: "STARTTLS in", change: { imapPort: 143, imapSecurity: "starttls" }, ok: true },
            { tag: "incoming is SMTP", change: { imapPort: 465 }, says: ["isn't an incoming"] },
            { tag: "outgoing is IMAP", change: { smtpPort: 993 }, says: ["isn't an outgoing"] },
            { tag: "wrong password", change: {}, password: "wrong", says: [imap, "password"] }
        ];
    }
    function test_answers(row) {
        answer = null;
        const start = Date.now();
        const test = MailEngine.testAccount(Object.assign({}, good, row.change), row.password || "right");
        tryVerify(() => answer !== null, 60000);
        const seconds = (Date.now() - start) / 1000;
        console.info(seconds.toFixed(1) + " s", answer.message);
        compare(answer.details.test, test);
        compare(answer.ok, row.ok === true, answer.message);
        for (const words of row.says || []) {
            verify(answer.message.includes(words), words + " in: " + answer.message);
        }
        compare(answer.details.imapHost || "", row.found || "");
        if (row.ok && row.change.smtpSignIn !== false) {
            compare(answer.details.smtpMechanism, row.mechanism || "PLAIN");
        }
        verify(seconds < (row.within || 12), "took " + seconds);
    }
    function test_cancelled() {
        answer = null;
        const test = MailEngine.testAccount(Object.assign({}, good, { imapHost: "void.good.test" }), "right");
        wait(500);
        MailEngine.cancelTest(test);
        wait(3000);
        compare(answer, null);
    }
}
