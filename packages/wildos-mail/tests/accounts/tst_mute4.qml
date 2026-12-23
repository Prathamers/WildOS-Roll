import QtQuick
import QtTest
import WildOS.Mail

// Muting from the message menu in Mail's own window, and unmuting in
// Settings, Rules.
TestCase {
    name: "mute4"
    when: windowShown
    width: 100
    height: 100
    visible: true

    Main {
        id: mail
        width: 1200
        height: 800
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
    function whole() {
        let i = mail.contentItem;
        while (i.parent) {
            i = i.parent;
        }
        return i;
    }
    function shown(words) {
        return find(whole(), i => i.visible && i.text === words && (words === "Conversation muted" || words === "Muted conversations" || i.clicked !== undefined || i.triggered !== undefined));
    }
    function row(subject) {
        return find(whole(), i => i.visible && i.isSelected !== undefined && i.subject === subject);
    }
    function picture(name) {
        let done = false;
        verify(whole().grabToImage(r => { r.saveToFile("/out/" + name + ".png"); done = true; }));
        tryVerify(() => done);
    }

    // Looking up the senders' servers for their logos can keep Qt from
    // ending.
    function initTestCase() {
        SenderImages.logos = false;
    }
    function test_1menu() {
        MailEngine.openFolder("", "inbox");
        tryVerify(() => row("Letter 3") !== null, 20000);
        for (const id of MailEngine.mutedConversations.map(m => m.id)) {
            MailEngine.unmute(id);
        }
        tryVerify(() => MailEngine.accounts[0].connected === true, 15000);
        wait(1000);
        mouseClick(row("Letter 3"), 100, 20, Qt.RightButton);
        tryVerify(() => shown("Mute conversation") !== null);
        wait(400);
        picture("menu");
        mouseClick(shown("Mute conversation"));
        tryCompare(MailEngine.messages, "count", 8);
        tryVerify(() => shown("Mute conversation") === null, 5000, "the menu closes");
        compare(MailEngine.mutedConversations.length, 1);
        tryVerify(() => shown("Conversation muted") !== null);
        wait(500);
        picture("toast");
    }
    function test_2settings() {
        mail.showSettings = true;
        find(whole(), i => i.visible && i.section !== undefined && i.sections !== undefined).section = "rules";
        tryVerify(() => shown("Muted conversations") !== null);
        // The software renderer these run on draws nothing that is masked.
        find(whole(), i => i.visible && i.clipContent === true && find(i, l => l.text === "Muted conversations")).clipContent = false;
        wait(500);
        picture("settings");
        mouseClick(shown("Unmute"));
        tryCompare(MailEngine.mutedConversations, "length", 0);
    }
    // The search box keeps up with the saved searches.
    function test_3box() {
        MailEngine.addReadySearch("unread");
        MailEngine.openSavedSearch(MailEngine.savedSearches[0].id);
        wait(1500);
        verify(MailEngine.searching);
        const box = find(whole(), i => i.visible && i.suggestionsDismissed !== undefined);
        compare(box.text, "");
        MailEngine.clearSearch();
        MailEngine.search("Letter 2");
        MailEngine.saveSearch("Second");
        MailEngine.openSavedSearch(MailEngine.savedSearches[0].id);
        MailEngine.openSavedSearch(MailEngine.savedSearches[1].id);
        compare(box.text, "Letter 2");
        wait(1500);
        compare(MailEngine.messages.count, 1);
        MailEngine.openFolder("", "inbox");
        compare(box.text, "");
        wait(1000);
        verify(!MailEngine.searching);
    }
}
