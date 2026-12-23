import QtQuick
import QtTest
import WildOS.Mail

// Attached files looked at inside Mail, while reading and while writing.
// cases.sh delivers the message, and checks nothing was fetched from the web
// and no copies stay behind. A picture of each goes in the output folder.
TestCase {
    name: "preview"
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
        property string savedTo
        onSaved: path => savedTo = path
    }
    ComposePane {
        id: writing
        anchors.fill: parent
        visible: false
    }
    SignalSpy {
        id: asked
        target: pane
        signalName: "openLink"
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
    function tile(where, name) {
        return find(where, i => i.ending !== undefined && i.name === name);
    }
    function viewer(where) {
        return find(where, i => i.canSave !== undefined && i.place !== undefined);
    }
    function picture(name) {
        let done = false;
        verify(pane.parent.grabToImage(r => { r.saveToFile("/out/" + name + ".png"); done = true; }));
        tryVerify(() => done);
    }
    // The preview's own words, wherever they are.
    function says(where, words) {
        return find(where, i => i.visible && typeof i.text === "string" && i.text.indexOf(words) >= 0) !== null;
    }

    function test_1tiles() {
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        tryVerify(() => MailEngine.messages.count >= 4, 15000);
        pane.messageKey = MailEngine.messages.keyAt(0);
        tryVerify(() => pane.view.ready && pane.view.attachments.length === 9, 15000);
        // Photos get their picture; one that isn't really a photo doesn't.
        tryVerify(() => Object.keys(pane.view.thumbnails).length === 1, 5000);
        verify(tile(pane, "photo.png").thumbnail.startsWith("data:image/png"));
        compare(tile(pane, "broken.png").thumbnail, "");
        compare(tile(pane, "plan.pdf").ending, "PDF");
        wait(300);
        picture("tiles");
    }
    function test_2kinds_data() {
        return [
            { tag: "photo.png", words: "" },
            { tag: "plan.pdf", words: "", pages: 2 },
            { tag: "broken.pdf", words: "No preview available." },
            { tag: "broken.png", words: "No preview available." },
            { tag: "notes.txt", words: "just some words" },
            { tag: "page.html", words: "" },
            { tag: "letter.eml", words: "An older letter" },
            { tag: "An older letter.eml", words: "bob@b.test" },
            { tag: "data.bin", words: "No preview available." }
        ];
    }
    function test_2kinds(d) {
        const v = viewer(pane);
        mouseClick(tile(pane, d.tag));
        verify(pane.previewing);
        compare(v.file.name, d.tag);
        if (d.words) {
            tryVerify(() => says(v, d.words), 5000);
        } else {
            wait(500);
            verify(!says(v, "No preview available."));
        }
        if (d.pages) {
            tryVerify(() => find(v, i => i.pageCount === d.pages && i.shown) !== null, 5000);
            // In the middle of the room beside the scroll bar.
            const pages = find(v, i => i.pageCount === d.pages);
            const sheet = find(pages, i => i.pagePointSize !== undefined && i.pageScale !== undefined);
            tryVerify(() => {
                const left = sheet.mapToItem(pages, 0, 0).x;
                const right = pages.width - pages.bar - left - sheet.width;
                return left > 0 && Math.abs(left - right) < 2;
            }, 5000);
        }
        // Longer than a double-click, then the picture.
        wait(500);
        picture(d.tag.replace(".", "-"));
        keyClick(Qt.Key_Escape);
        verify(!pane.previewing);
    }
    function test_3stepping() {
        const v = viewer(pane);
        mouseClick(tile(pane, "photo.png"));
        const first = v.place;
        keyClick(Qt.Key_Right);
        compare(v.place, first + 1);
        keyClick(Qt.Key_Left);
        keyClick(Qt.Key_Left);
        compare(v.place, Math.max(0, first - 1));
        v.mail.saveAttachment(v.index);
        verify(pane.savedTo.length > 0);
        // Another message puts it away.
        pane.messageKey = MailEngine.messages.keyAt(1);
        verify(!pane.previewing);
        tryVerify(() => pane.view.ready && pane.view.attachments.length === 0, 15000);
        compare(Object.keys(pane.view.thumbnails).length, 0);
        pane.messageKey = MailEngine.messages.keyAt(0);
        tryVerify(() => pane.view.ready && Object.keys(pane.view.thumbnails).length === 1, 15000);
        // By keyboard, and a reply opening here puts it away too.
        tile(pane, "notes.txt").forceActiveFocus();
        keyClick(Qt.Key_Return);
        verify(pane.previewing);
        pane.replyGrow = 0.5;
        verify(!pane.previewing);
        pane.replyGrow = 0;
    }
    // A link in a PDF is asked about, not opened, and the rest of the page
    // still takes the mouse.
    function test_4links() {
        const v = viewer(pane);
        asked.clear();
        mouseClick(tile(pane, "plan.pdf"));
        tryVerify(() => find(v, i => i.pageCount === 2 && i.shown) !== null, 5000);
        wait(600);
        const pages = find(v, i => i.pageCount === 2);
        tryVerify(() => find(pages, i => i.link !== undefined && i.rectangle !== undefined && i.visible) !== null, 5000);
        const link = find(pages, i => i.link !== undefined && i.rectangle !== undefined && i.visible);
        const at = link.mapToItem(pages, link.width / 2, link.height / 2);
        mouseClick(pages, at.x, at.y);
        compare(asked.count, 1);
        compare(asked.signalArguments[0][0], "http://127.0.0.1:8088/from-pdf");
        mouseClick(pages, at.x, at.y + 200);
        compare(asked.count, 1);
        v.follow("file:///usr/bin/true");
        compare(asked.count, 1);
        keyClick(Qt.Key_Escape);
        verify(!pane.previewing);
    }
    function test_4within() {
        const v = viewer(pane);
        mouseClick(tile(pane, "letter.eml"));
        tryVerify(() => tile(v, "within.txt") !== null, 5000);
        const enclosed = find(v, i => i.html !== undefined && i.html.indexOf("Older words") >= 0).message;
        compare(enclosed.receiptWanted === undefined ? false : enclosed.receiptWanted, false);
        verify(!enclosed.showPictures);
        wait(600);
        mouseClick(tile(v, "within.txt"));
        tryVerify(() => says(v, "words within"), 5000);
        // One layer at a time.
        v.back();
        verify(pane.previewing);
        tryVerify(() => !says(v, "words within"));
        v.back();
        verify(!pane.previewing);
        const data = tile(pane, "notes.txt").dragData();
        verify(data["text/uri-list"].startsWith("file://") && data["text/uri-list"].indexOf("notes.txt") > 0);
    }
    function test_5writing() {
        const data = pane.view.replyData("forward");
        pane.visible = false;
        writing.visible = true;
        writing.start(data);
        const files = writing.composer.attachments;
        compare(files.length, 9);
        tryVerify(() => writing.composer.attachments.some(a => a.thumbnail.length > 0), 5000);
        const v = viewer(writing);
        wait(300);
        picture("writing");
        mouseClick(tile(writing, "notes.txt"));
        verify(writing.previewing);
        tryVerify(() => says(v, "just some words"), 5000);
        // Taken off the message while it is being looked at.
        writing.composer.removeAttachment(v.index);
        tryVerify(() => !writing.previewing || v.file.name !== "notes.txt");
        writing.previewBack();
        compare(writing.composer.attachments.length, 8);
        // A new message starts without the last one's preview.
        mouseClick(tile(writing, "plan.pdf"));
        verify(writing.previewing);
        writing.start({});
        verify(!writing.previewing);
    }
}
