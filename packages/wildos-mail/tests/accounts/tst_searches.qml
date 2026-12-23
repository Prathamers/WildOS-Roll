import QtQuick
import QtTest
import WildOS.Mail

// Saved searches in the folder pane. cases.sh delivers a message each time
// this says POST.
TestCase {
    name: "searches"
    when: windowShown
    width: 1000
    height: 760
    visible: true
    property string id

    Rectangle {
        anchors.fill: parent
        color: MailStyle.paneSolid
    }
    FolderPane {
        id: pane
        width: 236
        height: parent.height
    }
    MessageList {
        id: messages
        x: 250
        width: 392
        height: parent.height
    }
    SignalSpy { id: words; target: MailEngine; signalName: "searchWordsChanged" }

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
        let i = pane;
        while (i.parent) {
            i = i.parent;
        }
        return i;
    }
    function shown(words, where) {
        return find(where || whole(), i => i.visible && i.text === words && i.clicked !== undefined);
    }
    function press(words) {
        tryVerify(() => shown(words) !== null, 5000, words);
        wait(250);
        mouseClick(shown(words));
    }
    function row(name) {
        return find(pane, i => i.kind === "search" && i.name === name);
    }
    function picture(name) {
        let done = false;
        verify(whole().grabToImage(r => { r.saveToFile("/out/" + name + ".png"); done = true; }));
        tryVerify(() => done);
    }
    function subjects() {
        const out = [];
        for (let i = 0; i < MailEngine.messages.count; ++i) {
            out.push(MailEngine.messageInfo(MailEngine.messages.keyAt(i)).subject);
        }
        return out.sort().join(",");
    }
    function shows(list, time) {
        tryVerify(() => subjects() === list, time || 15000, list);
    }
    function keyOf(subject) {
        for (let i = 0; i < MailEngine.messages.count; ++i) {
            const k = MailEngine.messages.keyAt(i);
            if (MailEngine.messageInfo(k).subject === subject) {
                return k;
            }
        }
        return "";
    }

    function test_1account() {
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        shows("Drawing,Letter 1,Letter 2,Letter 3");
        id = MailEngine.accounts[0].id;
        MailEngine.setRead(keyOf("Letter 1"), true);
        MailEngine.setFlaggedKeys([keyOf("Letter 2")], true);
        tryCompare(MailEngine, "syncStatus", "", 20000);
        wait(6000);
        compare(MailEngine.savedSearches.length, 0);
    }
    function test_2save() {
        MailEngine.setSearchOption("scope", "current");
        MailEngine.search("harbour");
        shows("Drawing");
        verify(!MailEngine.searchIsSaved);
        press("Save this search");
        wait(400);
        picture("save");
        const field = find(whole(), i => i.visible && i.placeholderText === "Name");
        compare(field.text, "harbour");
        field.text = "The harbour";
        for (const name of ["Unread mail", "Flagged", "With attachments"]) {
            mouseClick(find(whole(), i => i.visible && i.text === name && i.toggled !== undefined && i.checkState !== undefined));
        }
        press("Save");
        compare(MailEngine.savedSearches.map(s => s.name).join(), "The harbour,Unread mail,Flagged,With attachments");
        verify(MailEngine.searchIsSaved);
        verify(!shown("Save this search", messages));
        // The current folder, here every Inbox, is what it stays with.
        compare(MailEngine.searchOptions.scope, "inbox");
        shows("Drawing");
        wait(400);
        picture("saved");
    }
    function test_3open() {
        mouseClick(row("Unread mail"));
        compare(MailEngine.folderTitle, "Unread mail");
        verify(row("Unread mail").current);
        compare(words.signalArguments[words.count - 1][0], "");
        shows("Drawing,Letter 2,Letter 3");
        mouseClick(row("Flagged"));
        shows("Letter 2");
        mouseClick(row("With attachments"));
        shows("Drawing");
        // Leaving goes back to the folder, looking where it did before.
        MailEngine.clearSearch();
        verify(!MailEngine.searching);
        shows("Drawing,Letter 1,Letter 2,Letter 3");
        compare(MailEngine.searchOptions.scope, "current");
        compare(MailEngine.searchOptions.attachments, undefined);
        MailEngine.setSearchOption("scope", "all");
        mouseClick(row("The harbour"));
        compare(words.signalArguments[words.count - 1][0], "harbour");
        shows("Drawing");
    }
    function test_4live() {
        mouseClick(row("Unread mail"));
        shows("Drawing,Letter 2,Letter 3");
        tryVerify(() => row("Unread mail").count === 3, 15000);
        tryVerify(() => row("The harbour").count === 1, 15000);
        compare(row("Flagged").count, 1);
        console.info("POST boat");
        shows("Boat,Drawing,Letter 2,Letter 3", 20000);
        tryVerify(() => row("Unread mail").count === 4, 10000);
        // The one being read stays until another is chosen.
        const k = keyOf("Letter 3");
        MailEngine.selected = k;
        tryVerify(() => row("Unread mail").count === 3, 15000);
        wait(1500);
        shows("Boat,Drawing,Letter 2,Letter 3");
        picture("unread");
        MailEngine.selected = keyOf("Boat");
        shows("Boat,Drawing,Letter 2");
        // Read somewhere else, or marked read here without being chosen.
        MailEngine.setRead(keyOf("Letter 2"), true);
        shows("Boat,Drawing");
        mouseClick(row("The harbour"));
        shows("Drawing");
        console.info("POST late");
        shows("Drawing,Harbour", 20000);
        MailEngine.removeKeys([keyOf("Harbour")]);
        shows("Drawing");
        wait(3000);
        shows("Drawing");
    }
    // Narrowed further, it is another search until it is saved.
    function test_5narrow() {
        MailEngine.selected = "";
        MailEngine.setRead(keyOf("Drawing"), false);
        mouseClick(row("Unread mail"));
        shows("Boat,Drawing");
        MailEngine.setSearchOptions({ from: "ann@good.test", fromName: "Ann" });
        shows("Drawing");
        verify(!MailEngine.searchIsSaved);
        verify(shown("Save this search", messages) !== null);
        MailEngine.search("nothing like it");
        shows("");
        mouseClick(row("Unread mail"));
        verify(MailEngine.searchIsSaved);
        shows("Boat,Drawing");
    }
    function test_6arrange() {
        const list = find(pane, i => i.model === MailEngine.folders);
        list.forceActiveFocus();
        list.currentIndex = row("The harbour").index;
        keyClick(Qt.Key_Down, Qt.AltModifier);
        compare(MailEngine.savedSearches.map(s => s.name).join(), "Unread mail,The harbour,Flagged,With attachments");
        compare(list.currentIndex, row("The harbour").index);
        mouseClick(row("The harbour"), 60, 10, Qt.RightButton);
        wait(300);
        picture("menu");
        press("Rename");
        const field = find(whole(), i => i.visible && i.placeholderText === "Name");
        field.text = "flagged";
        tryVerify(() => find(whole(), i => i.visible && i.text === "There's already a search with this name.") !== null);
        field.text = "Ships";
        wait(300);
        mouseClick(find(whole(), i => i.visible && i.text === "Rename" && i.kind === "primary"));
        verify(row("Ships") !== null);
        wait(400);
        mouseClick(row("Ships"));
        compare(MailEngine.folderTitle, "Ships");
        mouseClick(row("Ships"), 60, 10, Qt.RightButton);
        press("Remove");
        wait(400);
        picture("remove");
        mouseClick(find(whole(), i => i.visible && i.text === "Remove" && i.kind === "primary"));
        tryVerify(() => row("Ships") === null);
        verify(!MailEngine.searching);
        shows("Boat,Drawing,Letter 1,Letter 2,Letter 3");
        MailEngine.removeSavedSearch(MailEngine.savedSearches[0].id);
        const heading = find(pane, i => i.kind === "header" && i.accountId === ":searches");
        wait(400);
        mouseClick(heading, 60, 10, Qt.RightButton);
        press("Unread mail");
        compare(MailEngine.savedSearches.length, 3);
        // Closed and opened like an account.
        wait(400);
        mouseClick(find(pane, i => i.kind === "header" && i.accountId === ":searches"));
        tryVerify(() => row("Flagged") === null);
    }
}
