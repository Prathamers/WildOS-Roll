import QtQuick
import QtTest
import WildOS.Mail

// Links that aren't what they seem and senders who aren't who they say, and
// above all the ordinary mail that must get no warning. cases.sh delivers the
// messages (mails.py) and checks nothing was fetched from the web.
TestCase {
    name: "warnings"
    when: windowShown
    width: 900
    height: 700
    visible: true

    Rectangle {
        anchors.fill: parent
        color: MailStyle.paneSolid
    }
    ReadingPane {
        id: pane
        anchors.fill: parent
        onOpenLink: (url, text) => confirm.ask(url, text)
    }
    LinkConfirm {
        id: confirm
    }
    Component {
        id: ownWindow
        MessageWindow {}
    }
    SignalSpy {
        id: contacts
        target: PeopleEngine
        signalName: "contactsChanged"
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
    function picture(name) {
        let done = false;
        wait(400);
        // The whole window, for a dialog over it.
        let all = pane;
        while (all.parent) {
            all = all.parent;
        }
        verify(all.grabToImage(r => { r.saveToFile("/out/" + name + ".png"); done = true; }));
        tryVerify(() => done);
    }
    function keyOf(subject) {
        for (let i = 0; i < MailEngine.messages.count; ++i) {
            const key = MailEngine.messages.keyAt(i);
            if (MailEngine.messageInfo(key).subject === subject) {
                return key;
            }
        }
        return "";
    }
    function open(subject) {
        tryVerify(() => keyOf(subject).length > 0, 15000, subject);
        pane.messageKey = keyOf(subject);
        tryVerify(() => pane.view.ready && pane.view.subject === subject, 15000);
    }
    function linkIn(where, words) {
        const body = find(where, i => i.findRect !== undefined && i.visible);
        body.findText = words;
        tryVerify(() => body.findCount > 0, 5000);
        const r = body.findRect(0);
        body.findText = "";
        mouseClick(body, r.x + 8, r.y - body.contentY + r.height / 2);
    }

    function test_1links_data() {
        const rows = [
            // Ordinary mail: no warning.
            ["words", "https://click.tracker.com/x", "See the offers", ""],
            ["words with an address", "https://click.tracker.com/x", "Visit shop.co.uk today", ""],
            ["no words", "https://click.tracker.com/x", "", ""],
            ["same", "https://www.shop.com/a?b=1", "https://www.shop.com/a", ""],
            ["with www", "https://www.shop.com/", "shop.com", ""],
            ["without www", "https://shop.com/", "www.shop.com", ""],
            ["subdomain", "https://click.news.shop.com/x", "shop.com/offers", ""],
            ["other subdomain", "https://a.shop.com/", "https://b.shop.com", ""],
            ["co.uk", "https://links.shop.co.uk/x", "www.shop.co.uk", ""],
            ["capitals", "https://WWW.Shop.com/", "Shop.COM", ""],
            ["full stop", "https://shop.com/", "<https://shop.com/>.", ""],
            ["http", "http://shop.com/", "https://shop.com", ""],
            ["port", "https://shop.com:8443/", "shop.com:8443", ""],
            ["file", "https://github.com/a/b/README.md", "README.md", ""],
            ["not a site", "https://click.tracker.com/x", "report.pdf", ""],
            ["code", "https://click.tracker.com/x", "Node.js", ""],
            ["version", "https://click.tracker.com/x", "v2.10.1", ""],
            ["email address", "https://click.tracker.com/x", "help@shop.com", ""],
            ["mailto", "mailto:help@shop.com", "shop.com", ""],
            ["accents", "https://xn--mnchen-3ya.de/", "münchen.de", ""],
            ["all Cyrillic", "https://пример.рф/", "Сайт", ""],
            ["Japanese", "https://日本abc.jp/", "日本", ""],
            ["safe links", "https://eur01.safelinks.protection.outlook.com/?url=https%3A%2F%2Fwww.shop.com%2Fa&data=1", "www.shop.com", ""],
            ["urldefense", "https://urldefense.com/v3/__https://www.shop.com/a__;!!abc$", "www.shop.com", ""],
            // Not what they say.
            ["other", "https://login.evil.net/a", "https://www.bank.com/login", "other", "bank.com", "evil.net"],
            ["bare name", "https://evil.net/", "bank.com", "other", "bank.com", "evil.net"],
            ["other co.uk", "https://evil.co.uk/", "bank.co.uk", "other", "bank.co.uk", "evil.co.uk"],
            ["in front", "https://bank.com.evil.net/", "bank.com", "other", "bank.com", "evil.net"],
            ["shared host", "https://evil.github.io/", "good.github.io", "other", "good.github.io", "evil.github.io"],
            ["hidden letters", "https://evil.net/", "ba\u200bnk.com", "other", "bank.com", "evil.net"],
            ["missing slash", "https:/evil.net/", "bank.com", "other", "bank.com", "evil.net"],
            ["behind safe links", "https://eur01.safelinks.protection.outlook.com/?url=https%3A%2F%2Fevil.net%2Fa&data=1", "bank.com", "other", "bank.com", "evil.net"],
            ["behind Google", "https://www.google.com/url?q=https://evil.net/", "www.google.com", "other", "google.com", "evil.net"],
            ["number", "http://203.0.113.7/a", "Your parcel", "number", "", "203.0.113.7"],
            ["plain number", "http://3405803783/a", "Your parcel", "number", "", "203.0.113.7"],
            ["IPv6", "http://[2001:db8::1]/a", "Your parcel", "number", "", "2001:db8::1"],
            ["number and name", "http://203.0.113.7/a", "bank.com", "other", "bank.com", "203.0.113.7"],
            ["mixed letters", "https://pаypal.com/", "Pay", "letters", "", "xn--pypal-4ve.com"],
            ["all lookalikes", "https://xn--80ak6aa92e.com/", "Shop", "letters", "", "xn--80ak6aa92e.com"],
            ["dot below", "https://bạnk.com/", "Shop", "letters", "", undefined],
            ["before the @", "https://bank.com@evil.net/", "Log in", "user", "", "evil.net"]
        ];
        return rows.map(r => ({ tag: r[0], url: r[1], text: r[2], kind: r[3], shown: r[4], real: r[5] }));
    }
    function test_1links(d) {
        const found = LinkCheck.check(d.url, d.text);
        compare(found.kind, d.kind);
        if (d.kind) {
            compare(found.shown, d.shown);
            if (d.real) {
                compare(found.real, d.real);
            }
        }
    }
    function test_2account() {
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        tryVerify(() => MailEngine.messages.count >= 40, 20000);
        // Fetches Sent, as Mail does in the background.
        MailEngine.openFolder("", "sent");
        tryVerify(() => keyOf("To Zoe").length > 0, 15000);
        MailEngine.openFolder("", "inbox");
        tryVerify(() => MailEngine.messages.count >= 40, 20000);
        tryVerify(() => PeopleEngine.ready, 15000);
        tryVerify(() => PeopleEngine.defaultBook.length > 0, 15000);
        wait(1500);
        PeopleEngine.saveContact({ key: "", name: "Fay", given: "Fay", emails: [{ type: "home", value: "fay@contact.org" }] });
        tryVerify(() => PeopleEngine.list("all", "", "fay@contact.org").length === 1, 15000);
    }
    function test_3senders_data() {
        return [
            { tag: "Newsletter", warns: [] },
            { tag: "Your account", warns: ["couldn't confirm", "bank.com"], not: ["Replies"] },
            { tag: "Lower down", warns: [] },
            { tag: "In a comment", warns: [] },
            { tag: "Split", warns: ["couldn't confirm", "split.com"] },
            { tag: "Open list", warns: [] },
            { tag: "Named", warns: ["shows support@paypal.com", "came from x91@gmail.com", "Replies would go to collect@evil.net"] },
            { tag: "Same firm", warns: [] },
            { tag: "Group", warns: [] },
            { tag: "Stranger", warns: [] }
        ];
    }
    function test_3senders(d) {
        open(d.tag);
        const said = pane.view.senderWarning;
        if (d.warns.length === 0) {
            compare(said, "");
        }
        for (const w of d.warns) {
            verify(said.indexOf(w) >= 0, said);
        }
        for (const w of d.not || []) {
            verify(said.indexOf(w) < 0, said);
        }
    }
    function test_4strangers_data() {
        return [
            { tag: "Stranger", note: "You don't often get email from nina@newplace.org." },
            { tag: "Stranger with a catch", note: "You don't often get email from prince@gmail.com. Replies would go to prince@lawyers.net." },
            { tag: "Second letter", note: "" }, { tag: "Answer", note: "" }, { tag: "Friend", note: "" }, { tag: "Colleague", note: "" },
            { tag: "Letter 1", note: "" }, { tag: "Newsletter", note: "" }, { tag: "Group", note: "" }
        ];
    }
    function test_4strangers(d) {
        open(d.tag);
        if (d.note) {
            tryCompare(pane.view, "senderNote", d.note, 10000);
        } else {
            wait(1500);
            compare(pane.view.senderNote, "");
        }
    }
    function test_5pictures() {
        open("Your account");
        picture("dmarc");
        open("Named");
        picture("name");
        open("Stranger");
        tryVerify(() => pane.view.senderNote.length > 0, 10000);
        picture("stranger");
    }
    function test_6asking() {
        open("Your account");
        wait(500);
        BrowserTest.opened = [];
        linkIn(pane, "https://www.bank.com/login");
        tryVerify(() => confirm.asking);
        compare(confirm.found.kind, "other");
        picture("link");
        // Enter is Cancel.
        keyClick(Qt.Key_Return);
        tryVerify(() => !confirm.asking);
        compare(BrowserTest.opened.length, 0);
        // An ordinary one is asked about as before, and Enter opens it.
        linkIn(pane, "Our site");
        tryVerify(() => confirm.asking);
        compare(confirm.found.kind, "");
        wait(400);
        keyClick(Qt.Key_Return);
        tryVerify(() => !confirm.asking);
        compare(BrowserTest.opened.length, 1);
    }
    function test_7ownWindow() {
        BrowserTest.opened = [];
        const w = ownWindow.createObject(null, { messageKey: keyOf("Your account") });
        const p = find(w.contentItem, i => i.findPlaces !== undefined);
        tryVerify(() => p.view.ready, 15000);
        verify(p.view.senderWarning.length > 0);
        wait(500);
        linkIn(p, "https://www.bank.com/login");
        const c = find(w.contentItem, i => i.asking !== undefined);
        tryVerify(() => c.asking);
        compare(c.found.real, "evil.net");
        compare(BrowserTest.opened.length, 0);
        w.destroy();
    }
}
