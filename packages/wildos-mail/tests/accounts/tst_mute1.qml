import QtQuick
import QtTest
import WildOS.Mail

// Muting a conversation. cases.sh delivers a message each time this says
// POST, and looks afterwards at where the server has each of them.
TestCase {
    name: "mute1"
    when: windowShown
    width: 1000
    height: 700
    visible: true
    property string id

    Rectangle {
        anchors.fill: parent
        color: MailStyle.paneSolid
    }
    MessageList {
        id: messages
        width: 392
        height: parent.height
    }
    MutedList {
        id: muted
        x: 410
        y: 20
        width: 560
    }
    MessageView { id: view }
    Composer { id: composer }
    SignalSpy { id: news; target: MailEngine; signalName: "newMail" }
    SignalSpy { id: undoable; target: MailEngine; signalName: "undoable" }

    function key(from, subject) {
        for (let i = 0; i < MailEngine.messages.count; ++i) {
            const k = MailEngine.messages.keyAt(i);
            const m = MailEngine.messageInfo(k);
            if (m.subject === subject && String(m.from).indexOf(from) >= 0) {
                return k;
            }
        }
        return "";
    }
    function picture(name) {
        let done = false;
        verify(messages.parent.grabToImage(r => { r.saveToFile("/out/" + name + ".png"); done = true; }));
        tryVerify(() => done);
    }
    function count(n) {
        tryCompare(MailEngine.messages, "count", n, 30000);
    }

    function test_1account() {
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        count(8);
        id = MailEngine.accounts[0].id;
        wait(3000);
    }
    // No Archive on the server yet: nothing moves, and none is made.
    function test_2withoutArchive() {
        const k = key("Ann", "Plan");
        verify(MailEngine.canMute(k));
        verify(!MailEngine.isMuted(k));
        MailEngine.muteConversation(k);
        verify(MailEngine.isMuted(k));
        verify(MailEngine.isMuted(key("Bob", "Re: Plan")));
        verify(!MailEngine.isMuted(key("Cat", "Plan")), "the same subject is not enough");
        compare(MailEngine.mutedConversations.length, 1);
        compare(MailEngine.mutedConversations[0].subject, "Plan");
        compare(undoable.count, 1);
        wait(300);
        picture("muted");
        news.clear();
        console.info("POST plan3");
        count(9);
        wait(2500);
        compare(MailEngine.messages.count, 9);
        compare(news.count, 0);
        verify(!MailEngine.messages.unreadAt(MailEngine.messages.indexOf(key("Ann", "Re: Plan"))));
        verify(!MailEngine.moveTargets(id).some(f => f.name === "Archive"));
        console.info("POST note3");
        wait(1000);
    }
    function test_3archive() {
        MailEngine.unmuteConversation(key("Ann", "Plan"));
        compare(MailEngine.mutedConversations.length, 0);
        MailEngine.createFolder(id, "Archive");
        tryVerify(() => MailEngine.moveTargets(id).some(f => f.name === "Archive"), 15000);
        wait(1000);
        MailEngine.muteConversation(key("Ann", "Plan"));
        count(6);
        wait(3000);
        count(6);
        verify(key("Me", "Re: Plan") !== "", "the person's own message stays");
        // Undo brings them back and unmutes.
        MailEngine.undo();
        count(9);
        compare(MailEngine.mutedConversations.length, 0);
        wait(3000);
        count(9);
        // The reply that was read in the Inbox is put back there by hand.
        MailEngine.muteConversation(key("Bob", "Re: Plan"));
        count(6);
        wait(3000);
        MailEngine.openFolder(id, "Archive");
        count(3);
        MailEngine.moveKeys([key("Ann", "Re: Plan")], "INBOX");
        count(2);
        MailEngine.openFolder("", "inbox");
        count(7);
        wait(3000);
        count(7);
    }
    function test_4replies() {
        news.clear();
        console.info("POST plan4");
        wait(5000);
        compare(MailEngine.messages.count, 7);
        compare(news.count, 0);
        console.info("POST apart2");
        count(8);
        tryCompare(news, "count", 1);
        wait(500);
        picture("quiet");
    }
    function test_5replyFromMail() {
        view.key = key("Ann", "Re: Plan");
        tryVerify(() => view.ready && view.shownKey === view.key, 15000);
        composer.start(view.replyData("reply"));
        composer.bodyText = "Yes";
        composer.bodyHtml = "<p>Yes</p>";
        verify(composer.send());
        tryCompare(MailEngine, "outboxCount", 0, 20000);
        tryVerify(() => MailEngine.mutedConversations.length === 0, 10000);
        news.clear();
        console.info("POST plan5");
        count(9);
        tryCompare(news, "count", 1);
    }
    // Answered somewhere else: only the server's Sent knows.
    function test_6replyFromPhone() {
        MailEngine.muteConversation(key("Ann", "Trip"));
        count(8);
        wait(1500);
        console.info("POST phone");
        wait(1500);
        news.clear();
        console.info("POST trip2");
        count(9);
        tryCompare(news, "count", 1);
        compare(MailEngine.mutedConversations.length, 0);
    }
    // Left muted for the next run.
    function test_7again() {
        console.info("POST note5");
        wait(1500);
        MailEngine.selected = "";
        MailEngine.setRead(key("Ann", "Re: Trip"), false);
        MailEngine.muteConversation(key("Ann", "Re: Plan"));
        count(7);
        wait(3000);
        compare(MailEngine.selected, "", "what is being read stays as it was");
        compare(MailEngine.mutedConversations.length, 1);
    }
}
