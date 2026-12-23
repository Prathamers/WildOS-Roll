import QtQuick
import QtTest
import WildOS.Mail

// F4 in the reading pane: what counts as found, stepping, scrolling to it, a
// conversation's cards, a message in its own window and Escape.
TestCase {
    name: "find"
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
        property var asked: []
        onOpenLink: (url, text) => asked = [url, text]
    }
    Component {
        id: ownWindow
        MessageWindow {}
    }
    Component {
        id: whole
        Main {}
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
    function barOf(where) {
        return find(where, i => i.settle !== undefined && i.words !== undefined);
    }
    readonly property Item bar: barOf(pane)
    readonly property Item flick: find(pane, i => i.contentY !== undefined && i.flicking !== undefined)
    function picture(name) {
        let done = false;
        wait(400);
        verify(pane.parent.grabToImage(r => { r.saveToFile("/out/" + name + ".png"); done = true; }));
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
        wait(300);
    }
    function type(words) {
        for (const c of words) {
            c === " " ? keyClick(Qt.Key_Space) : keyClick(c);
        }
    }
    function look(words) {
        if (bar.opened) {
            keyClick(Qt.Key_Escape);
        }
        keyClick(Qt.Key_F4);
        verify(bar.opened);
        keyClick(Qt.Key_A, Qt.ControlModifier);
        keyClick(Qt.Key_Delete);
        type(words);
        wait(50);
    }
    // The picked out place is on screen, clear of the bar.
    function inView() {
        const place = bar.where();
        return place && place.y >= flick.contentY && place.y + place.height <= flick.contentY + flick.height;
    }

    function test_1account() {
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        tryVerify(() => MailEngine.messages.count >= 7, 15000);
    }
    function test_2plain() {
        open("Plain");
        look("zebra");
        // Bold in the middle, capitals and an accent count; two paragraphs
        // and what is hidden don't.
        tryCompare(bar, "total", 3);
        compare(bar.at, 0);
        compare(flick.contentY, 0);
        picture("plain");
        keyClick(Qt.Key_Return);
        compare(bar.at, 1);
        keyClick(Qt.Key_F4);
        compare(bar.at, 2);
        tryVerify(() => flick.contentY > 200 && inView());
        picture("plain-last");
        keyClick(Qt.Key_Return);
        compare(bar.at, 0);
        tryVerify(() => inView());
        keyClick(Qt.Key_Return, Qt.ShiftModifier);
        compare(bar.at, 2);
        keyClick(Qt.Key_F4, Qt.ShiftModifier);
        compare(bar.at, 1);
        // Across a line that wraps.
        look("striped horse that is not a horse at all but a striped");
        tryCompare(bar, "total", 1);
        look("ZÉBRA,");
        tryCompare(bar, "total", 1);
        look("nowhere");
        tryCompare(bar, "total", 0);
        compare(bar.at, -1);
        keyClick(Qt.Key_Return);
        keyClick(Qt.Key_Escape);
        verify(!bar.opened);
        const body = pane.findPlaces()[0].view;
        compare(body.findCount, 0);
    }
    function test_3designed() {
        open("Designed");
        look("zebra");
        picture("designed");
        tryCompare(bar, "total", 3);
        keyClick(Qt.Key_F4);
        picture("designed-link");
        keyClick(Qt.Key_F4);
        tryVerify(() => inView());
        picture("designed-last");
        // Narrower: the words move and are found where they are now.
        const y = bar.where().y;
        pane.anchors.rightMargin = 350;
        wait(100);
        compare(bar.total, 3);
        compare(bar.at, 2);
        verify(bar.where().y !== y);
        pane.anchors.rightMargin = 0;
        // Another message puts the bar away.
        open("Plain");
        verify(!bar.opened);
    }
    function test_4conversation() {
        MailEngine.messages.conversations = true;
        tryVerify(() => keyOf("Re: Trip").length > 0 && MailEngine.messages.conversationOf(keyOf("Re: Trip")).length === 2, 15000);
        open("Re: Trip");
        const card = find(pane, i => i.unfolded !== undefined);
        card.unfolded = false;
        look("zebra");
        tryCompare(bar, "total", 2);
        card.unfolded = true;
        tryCompare(bar, "total", 3, 15000);
        compare(bar.at, 0);
        keyClick(Qt.Key_F4);
        keyClick(Qt.Key_F4);
        compare(bar.at, 2);
        compare(card.body.findCurrent, 0);
        compare(pane.findPlaces()[0].view.findCurrent, -1);
        tryVerify(() => inView());
        picture("conversation");
        // A link in a card says what it shows, for the warning about it.
        look("bank.com");
        tryCompare(bar, "total", 1);
        const r = card.body.findRect(0);
        mouseClick(card.body, r.x + 8, r.y - card.body.contentY + r.height / 2);
        compare(pane.asked, ["https://evil.net/", "www.bank.com"]);
        bar.forceActiveFocus();
        pane.closeFind();
        MailEngine.messages.conversations = false;
    }
    function test_5ownWindow() {
        const w = ownWindow.createObject(null, { messageKey: keyOf("Plain") });
        const p = find(w.contentItem, i => i.findPlaces !== undefined);
        tryVerify(() => p.view.ready, 15000);
        w.requestActivate();
        tryVerify(() => w.active);
        const b = barOf(p);
        keyClick(Qt.Key_F4);
        tryVerify(() => b.opened);
        type("zebra");
        tryCompare(b, "total", 3);
        // Escape closes the bar first, wherever the keyboard is, then the
        // window.
        p.findPlaces()[0].view.forceActiveFocus();
        keyClick(Qt.Key_Escape);
        verify(!b.opened && w.visible);
        keyClick(Qt.Key_Escape);
        tryVerify(() => !w || !w.visible);
    }
    function test_6mail() {
        // No name server here ever answers, and Mail would wait for one.
        SenderImages.logos = false;
        const w = whole.createObject(null);
        const p = find(w.contentItem, i => i.findPlaces !== undefined);
        MailEngine.selected = keyOf("Plain");
        tryVerify(() => p.view.ready && p.view.subject === "Plain", 15000);
        w.requestActivate();
        tryVerify(() => w.active);
        wait(500);
        const b = barOf(p);
        verify(p.canFind && p.visible);
        keyClick(Qt.Key_F4);
        tryVerify(() => b.opened);
        type("zebra");
        tryCompare(b, "total", 3);
        p.findPlaces()[0].view.forceActiveFocus();
        keyClick(Qt.Key_Escape);
        verify(!b.opened);
        w.destroy();
    }
}
