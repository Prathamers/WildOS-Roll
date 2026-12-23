import QtQuick
import QtQuick.Templates as T
import QtTest
import WildOS.Mail

// Contact groups: made, changed, renamed and deleted in People, kept as
// contact lists in the address book, and expanded in To. cases.sh adds an
// address book that can't keep them and looks at who the message went to.
TestCase {
    id: test
    name: "groups"
    when: windowShown
    width: 1200
    height: 760
    visible: true

    Rectangle {
        anchors.fill: parent
        color: MailStyle.paneSolid
    }
    PeoplePage {
        id: page
        anchors.fill: parent
        property var emailed: []
        onEmailGroup: addresses => emailed = addresses
    }
    ComposePane {
        id: writing
        anchors.fill: parent
        visible: false
    }
    SignalSpy {
        id: savedList
        target: PeopleEngine
        signalName: "listSaved"
    }
    SignalSpy {
        id: notices
        target: PeopleEngine
        signalName: "notice"
    }
    function find(item, check) {
        if (check(item)) {
            return item;
        }
        for (const c of item.children) {
            const f = find(c, check);
            if (f) {
                return f;
            }
        }
        return null;
    }
    readonly property Item overlay: T.Overlay.overlay
    function button(where, words) {
        return find(where, i => i.visible && i.text === words && i.clicked !== undefined);
    }
    function row(name) {
        return find(page, i => i.showCount !== undefined && i.text === name);
    }
    function label(where, words) {
        return find(where, i => i.visible && typeof i.text === "string" && i.text.indexOf(words) >= 0);
    }
    function field() {
        return find(overlay, i => i.people !== undefined && i.choose !== undefined);
    }
    function picture(name) {
        let done = false;
        wait(300);
        verify(test.parent.grabToImage(r => { r.saveToFile("/out/" + name + ".png"); done = true; }));
        tryVerify(() => done);
    }
    function type(words) {
        for (const c of words) {
            c === " " ? keyClick(Qt.Key_Space) : keyClick(c);
        }
    }
    function group(name) {
        return PeopleEngine.groups.find(g => g.name === name);
    }
    function addresses(name) {
        return PeopleEngine.recipients(group(name).kind, group(name).value).join(", ");
    }
    function test_1people() {
        tryVerify(() => PeopleEngine.ready && PeopleEngine.books.length === 2, 20000);
        tryVerify(() => PeopleEngine.books.some(b => b.lists) && PeopleEngine.books.some(b => b.name === "Shared book"), 20000);
        for (const n of ["Ann Ash", "Cat Cole", "Dee Dunn"]) {
            PeopleEngine.saveContact({ name: n, emails: [{ type: "HOME", value: n.slice(0, 3).toLowerCase() + "@good.test" }], phones: [], bookUid: "system-address-book" });
        }
        tryVerify(() => PeopleEngine.total === 3, 10000);
    }
    // By keyboard, with one person picked from People and one typed.
    function test_2make() {
        const make = find(page, i => i.Accessible.name === "New group" && i.activeFocusOnTab);
        make.forceActiveFocus();
        keyClick(Qt.Key_Return);
        tryVerify(() => label(overlay, "New group"));
        type("Team");
        field().forceActiveFocus();
        type("ann");
        tryVerify(() => field().suggestions.length === 1);
        picture("suggest");
        keyClick(Qt.Key_Return);
        compare(field().people, ["Ann Ash <ann@good.test>"]);
        type("bob");
        keyClick(Qt.Key_Return);
        mouseClick(button(overlay, "Save"));
        verify(label(overlay, "\"bob\" doesn't look like an email address."));
        keyClick(Qt.Key_Backspace);
        type("bob@typed.test,");
        picture("editor");
        mouseClick(button(overlay, "Save"));
        tryCompare(savedList, "count", 1, 10000);
        tryVerify(() => group("Team") && group("Team").count === 2, 10000);
        compare(group("Team").kind, "list");
        compare(addresses("Team"), "Ann Ash <ann@good.test>, bob@typed.test");
        compare(PeopleEngine.total, 3);
        tryCompare(page, "listTitle", "Team");
        picture("group");
    }
    function test_3change() {
        PeopleEngine.setInList(group("Team").value, "Cat Cole <cat@good.test>", true);
        tryVerify(() => group("Team").count === 3, 10000);
        page.open(PeopleEngine.list("all", "", "Cat")[0].key);
        compare(page.current.lists, ["Team"]);
        mouseClick(row("Team"), 40, 10, Qt.RightButton);
        tryVerify(() => button(overlay, "Edit group"));
        picture("menu");
        mouseClick(button(overlay, "Edit group"));
        tryVerify(() => field() && field().people.length === 3);
        find(overlay, i => i.placeholderText === "Group name").text = "Site team";
        mouseClick(button(overlay, "Save"));
        tryVerify(() => group("Site team") && !group("Team"), 10000);
        compare(addresses("Site team"), "Ann Ash <ann@good.test>, bob@typed.test, Cat Cole <cat@good.test>");
        // Someone's new address is used from then on.
        const cat = PeopleEngine.contact(PeopleEngine.list("all", "", "Cat")[0].key);
        cat.emails = [{ type: "HOME", value: "cat@new.test" }];
        PeopleEngine.saveContact(cat);
        tryVerify(() => addresses("Site team").indexOf("cat@new.test") > 0, 10000);
        cat.emails = [{ type: "HOME", value: "cat@good.test" }];
        PeopleEngine.saveContact(cat);
        tryVerify(() => addresses("Site team").indexOf("cat@good.test") > 0, 10000);
    }
    // A book that can't keep lists: this PC's, and it says so.
    function test_4turnedDown() {
        notices.clear();
        page.pick("book", PeopleEngine.books.find(b => b.name === "Shared book").uid);
        mouseClick(find(page, i => i.Accessible.name === "New group" && i.activeFocusOnTab), 60, 10);
        tryVerify(() => label(overlay, "Shared book can't keep groups"));
        picture("turneddown");
        type("Other");
        field().forceActiveFocus();
        type("dee@good.test,");
        mouseClick(button(overlay, "Save"));
        tryVerify(() => group("Other"), 10000);
        verify(group("Other").value.indexOf("system-address-book") === 0);
        verify(notices.signalArguments.some(a => a[0].indexOf("Shared book") === 0), JSON.stringify(notices.signalArguments));
    }
    // Lists other programs made: Evolution's, Apple's and vCard 4's.
    function test_5others() {
        const uid = PeopleEngine.list("all", "", "Dee")[0].key.split("\u001f")[1];
        FileTest.write("/tmp/lists.vcf", ["BEGIN:VCARD\nVERSION:3.0\nX-EVOLUTION-LIST:TRUE\nFN:Evolution's\nN:;;;;\nEMAIL;X-EVOLUTION-DEST-NAME=Zed;X-EVOLUTION-DEST-EMAIL=zed@else.test;X-EVOLUTION-DEST-HTML-MAIL=TRUE:Zed <zed@else.test>\nEND:VCARD",
            "BEGIN:VCARD\nVERSION:3.0\nX-ADDRESSBOOKSERVER-KIND:group\nFN:Apple's\nN:Apple's;;;;\nX-ADDRESSBOOKSERVER-MEMBER:urn:uuid:" + uid + "\nEND:VCARD",
            "BEGIN:VCARD\nVERSION:3.0\nKIND:group\nFN:Four's\nN:;;;;\nMEMBER:mailto:four@else.test\nEND:VCARD"].join("\n"));
        PeopleEngine.importFrom("file:///tmp/lists.vcf", "system-address-book");
        tryVerify(() => group("Evolution's") && group("Apple's") && group("Four's"), 10000);
        compare(addresses("Evolution's"), "Zed <zed@else.test>");
        compare(addresses("Apple's"), "Dee Dunn <dee@good.test>");
        compare(addresses("Four's"), "four@else.test");
        compare(PeopleEngine.total, 3);
        PeopleEngine.setInList(group("Apple's").value, "Ann Ash <ann@good.test>", true);
        tryVerify(() => group("Apple's").count === 2, 10000);
        const card = PeopleEngine.vcard(group("Apple's").value);
        compare((card.match(/X-ADDRESSBOOKSERVER-MEMBER/g) || []).length, 2, card);
        PeopleEngine.setInList(group("Apple's").value, "dee@good.test", false);
        tryVerify(() => addresses("Apple's") === "Ann Ash <ann@good.test>", 10000);
        PeopleEngine.setInList(group("Four's").value, "four@else.test", false);
        tryVerify(() => group("Four's").count === 0, 10000);
    }
    // A category keeps working, and can be renamed and deleted too.
    function test_6category() {
        const dee = PeopleEngine.list("all", "", "Dee")[0].key;
        PeopleEngine.addToGroup(dee, "Friends");
        tryVerify(() => group("Friends") && group("Friends").count === 1, 10000);
        compare(group("Friends").kind, "group");
        PeopleEngine.renameGroup("Friends", "Mates");
        tryVerify(() => group("Mates") && !group("Friends"), 10000);
        PeopleEngine.removeGroup("Mates");
        tryVerify(() => !group("Mates"), 10000);
        compare(PeopleEngine.total, 3);
    }
    function test_7delete() {
        page.pick("list", group("Other").value);
        mouseClick(row("Other"), 40, 10, Qt.RightButton);
        tryVerify(() => button(overlay, "Delete"));
        wait(300);
        mouseClick(button(overlay, "Delete"));
        tryVerify(() => label(overlay, "Delete Other?"));
        wait(300);
        mouseClick(find(overlay, i => i.visible && i.text === "Delete" && i.danger === true && i.primary));
        tryVerify(() => !group("Other"), 10000);
        tryCompare(page, "kind", "all", 5000);
        wait(500);
        verify(!group("Other"));
        compare(PeopleEngine.total, 3);
    }
    // Typing the group's name in To offers it, and picking it fills it in.
    function test_8write() {
        page.visible = false;
        writing.visible = true;
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        tryVerify(() => MailEngine.messages.count >= 3, 15000);
        writing.start({ to: ["ann@good.test"], subject: "Hello team" });
        const to = find(writing, i => i.people !== undefined && i.choose !== undefined);
        to.forceActiveFocus();
        type("site");
        tryVerify(() => to.suggestions.length === 1 && to.suggestions[0].kind === "group");
        compare(to.suggestions[0].detail, "3 people");
        picture("to");
        keyClick(Qt.Key_Return);
        compare(to.people.length, 3);
        picture("expanded");
        writing.sync();
        verify(writing.composer.send());
        // It is built on another thread before it reaches the Outbox.
        wait(1500);
        tryCompare(MailEngine, "outboxCount", 0, 20000);
    }
}
