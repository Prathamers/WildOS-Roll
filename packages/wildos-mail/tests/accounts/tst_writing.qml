import QtQuick
import QtQuick.Templates as T
import QtTest
import WildOS.Mail

// What helps while the words of a message go in: people named with "@",
// typing mistakes put right, and pictures made bigger and smaller. cases.sh
// puts the word lists in place and looks at what was sent.
TestCase {
    id: test
    name: "writing"
    when: windowShown
    width: 900
    height: 700
    visible: true

    Rectangle {
        anchors.fill: parent
        color: MailStyle.paneSolid
    }
    ComposePane {
        id: pane
        anchors.fill: parent
    }
    SettingsSignatures {
        id: settings
        x: 20
        y: 20
        width: 720
        visible: false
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
    readonly property Item editor: find(pane, i => i.placeholderText !== undefined && i.textDocument !== undefined)
    readonly property Item to: find(pane, i => i.people !== undefined && i.choose !== undefined)
    readonly property Item frame: find(pane, i => i.grip !== undefined && i.chosen !== undefined)
    readonly property string words: editor.getText(0, editor.length)
    function offered() {
        return find(overlay, i => i.visible && i.suggestions !== undefined);
    }
    function type(words) {
        for (const c of words) {
            c === "\n" ? keyClick(Qt.Key_Return) : c === " " ? keyClick(Qt.Key_Space) : keyClick(c);
        }
        wait(0);
    }
    function fresh() {
        pane.start({});
        editor.forceActiveFocus();
    }
    function typed(words) {
        fresh();
        type(words);
        return test.now();
    }
    function now() {
        return editor.getText(0, editor.length).replace(/\u2029/g, "\n");
    }
    function picture(name) {
        let done = false;
        wait(300);
        verify(test.parent.grabToImage(r => { r.saveToFile("/out/" + name + ".png"); done = true; }));
        tryVerify(() => done);
    }
    function language(code) {
        FileTest.write("/tmp/home/.config/KDE/Sonnet.conf", "[General]\ndefaultLanguage=" + code + "\n");
    }
    function initTestCase() {
        language("en_GB");
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        tryVerify(() => MailEngine.messages.count >= 3, 15000);
        tryVerify(() => PeopleEngine.ready && PeopleEngine.books.some(b => b.lists), 20000);
        PeopleEngine.saveContact({ name: "Bob Bell", emails: [{ type: "HOME", value: "bob@else.test" }], phones: [], bookUid: "system-address-book" });
        PeopleEngine.saveContact({ name: "Bobby Tables", emails: [{ type: "HOME", value: "o'bobby+x@else.test" }], phones: [], bookUid: "system-address-book" });
        tryVerify(() => PeopleEngine.total === 2, 10000);
    }

    function test_autocorrect_data() {
        return [
            { t: "teh cat ", is: "The cat " }, { t: "See teh cat ", is: "See the cat " }, { t: "see wiht, me", is: "See with, me" },
            { t: "I saw teh\nteh", is: "I saw the\nteh" }, { t: "Is it teh?", is: "Is it the?" }, { t: "Look at teh.", is: "Look at the." },
            { t: "Look at teh.com now", is: "Look at teh.com now" }, { t: "Look at hello.com ", is: "Look at hello.com " }, { t: "hello.com is", is: "hello.com is" },
            { t: "I dont know", is: "I don't know" }, { t: "Teh end ", is: "The end " }, { t: "TEH ADN ", is: "TEH ADN " },
            { t: "THe end ", is: "The end " }, { t: "NOte the CDs and TVs and PCs ", is: "Note the CDs and TVs and PCs " }, { t: "TEh cat ", is: "The cat " },
            { t: "So i think i'm in ", is: "So I think I'm in " }, { t: "Am i, now", is: "Am I, now" }, { t: "See i.e. this ", is: "See i.e. this " }, { t: "Pick (i) or i) ", is: "Pick (i) or i) " },
            { t: "One. two three ", is: "One. Two three " }, { t: "Good! yes ", is: "Good! Yes " }, { t: "Tea, e.g. green ", is: "Tea, e.g. green " },
            { t: "Mr. green and J. white ", is: "Mr. green and J. white " }, { t: "At 5 p.m. we go ", is: "At 5 p.m. we go " }, { t: "Tea etc. and more ", is: "Tea etc. and more " },
            { t: "Well... maybe ", is: "Well... maybe " }, { t: "See 3. then go ", is: "See 3. then go " }, { t: "See notes.txt. then ", is: "See notes.txt. then " },
            { t: "npm install ", is: "npm install " }, { t: "iPhone here ", is: "iPhone here " }, { t: "Mail teh@good.test ", is: "Mail teh@good.test " },
            { t: "Run teh_file and /teh and teh2 ", is: "Run teh_file and /teh and teh2 " }, { t: "Hi Ann,\n\nthanks for ", is: "Hi Ann,\n\nThanks for " },
            { t: "* teh one ", is: "the one " }, { t: "smiel ", is: "Smile " }
        ].map(d => Object.assign(d, { tag: d.t }));
    }
    function test_autocorrect(d) {
        compare(typed(d.t), d.is);
    }
    function test_autocorrectUndo() {
        compare(typed("See teh "), "See the ");
        keyClick(Qt.Key_Z, Qt.ControlModifier);
        compare(now(), "See teh ");
        compare(editor.cursorPosition, 8);
        type("cat ");
        compare(now(), "See teh cat ");
        // Finished a second time, it is still left alone.
        editor.cursorPosition = 8;
        keyClick(Qt.Key_Backspace);
        type(" ");
        compare(now(), "See teh cat ");
        // Another one is still put right.
        editor.cursorPosition = editor.length;
        type("adn ");
        compare(now(), "See teh cat and ");
        keyClick(Qt.Key_Z, Qt.ControlModifier);
        keyClick(Qt.Key_Z, Qt.ControlModifier);
        verify(now().indexOf("adn") < 0, now());
        // From the menu as well.
        compare(typed("hello "), "Hello ");
        pane.writingEntries({}).find(e => e.shortcut === "Ctrl+Z").run();
        compare(now(), "hello ");
        // And it keeps the bold it was typed in.
        fresh();
        type("See ");
        pane.formatter.toggleBold();
        type("x");
        keyClick(Qt.Key_Backspace);
        editor.insert(editor.length, "<b>te</b>");
        type("h ");
        compare(now(), "See the ");
        verify(pane.formatter.html().indexOf("font-weight") > 0);
    }
    function test_autocorrectElsewhere() {
        // In a link and in Courier.
        fresh();
        editor.insert(0, "<a href=\"https://x.test\">see te</a>");
        editor.cursorPosition = editor.length;
        type("h ");
        compare(now(), "see teh ");
        fresh();
        pane.formatter.setFontFamily("Courier New");
        editor.insert(0, "<span style=\"font-family:'Courier New'\">say te</span>");
        editor.cursorPosition = editor.length;
        type("h ");
        compare(now(), "say teh ");
        // The next message starts afresh, not in the last one's Courier.
        compare(typed("see teh "), "See the ");
    }
    function test_autocorrectOriginal() {
        pane.start({ to: ["bob@else.test"], inReplyTo: "<x@y>", original: "<p>On Monday te</p>", originalEditable: true });
        verify(pane.originalAt() > 0);
        editor.forceActiveFocus();
        editor.cursorPosition = editor.length;
        type("h ");
        verify(now().indexOf("On Monday teh ") > 0, now());
    }
    function test_autocorrectOff() {
        settings.visible = true;
        pane.visible = false;
        wait(300);
        const toggle = find(settings, i => i.title === "Correct mistakes as you type");
        verify(toggle);
        const button = find(toggle, i => i !== toggle && i.checked !== undefined && i.previewHover !== undefined);
        verify(button.checked);
        // Its rounded corners are cut by the graphics card, which isn't here.
        find(settings, i => { if (i.clipContent) i.clipContent = false; return false; });
        picture("settings");
        mouseClick(button);
        wait(800);
        settings.visible = false;
        pane.visible = true;
        compare(typed("see teh "), "see teh ");
        settings.visible = true;
        pane.visible = false;
        wait(200);
        mouseClick(button);
        verify(button.checked);
        wait(800);
        settings.visible = false;
        pane.visible = true;
        compare(typed("see teh "), "See the ");
    }
    // German: its own list, no capital after "Hallo Ann,", and English
    // mistakes and "i" left alone.
    function test_languages() {
        language("de_DE");
        compare(typed("ich denke adneres "), "Ich denke anderes ");
        compare(typed("teh i "), "teh i ");
        compare(typed("Hallo Anna,\nich denke "), "Hallo Anna,\nich denke ");
        compare(typed("Ich denke z.B. ich "), "Ich denke z.B. ich ");
        compare(typed("Ich denke. ich "), "Ich denke. Ich ");
        // No dictionary, no corrections.
        language("fr_FR");
        compare(typed("see teh "), "see teh ");
        language("en_GB");
        fresh();
    }

    function test_mention() {
        fresh();
        type("Ask @bo");
        tryVerify(() => offered());
        compare(offered().suggestions.length, 2);
        picture("mention");
        keyClick(Qt.Key_Down);
        keyClick(Qt.Key_Up);
        keyClick(Qt.Key_Return);
        compare(now(), "Ask @Bob Bell ");
        compare(to.people, ["Bob Bell <bob@else.test>"]);
        type("soon");
        compare(now(), "Ask @Bob Bell soon");
        const html = pane.formatter.html();
        verify(/<a href="mailto:bob@else\.test">.*@Bob Bell<\/span><\/a>/.test(html), html);
        verify(html.indexOf("soon</span></a>") < 0, html);
        // By mouse, and not twice in To.
        type("\n@bob b");
        tryVerify(() => offered() && offered().suggestions.length === 1);
        type("\n");
        compare(to.people.length, 1);
        type("@tab");
        tryVerify(() => offered() && offered().suggestions.length === 1);
        wait(200);
        mouseClick(offered(), 60, 20);
        compare(to.people.length, 2);
        verify(now().endsWith("@Bobby Tables "), now());
        verify(pane.formatter.html().indexOf("mailto:o%27bobby%2Bx@else.test") > 0, pane.formatter.html());
        keyClick(Qt.Key_Z, Qt.ControlModifier);
        verify(now().endsWith("@tab"), now());
    }
    function test_mentionNot() {
        fresh();
        type("Write to a@bo");
        wait(100);
        verify(!offered());
        type(" @");
        wait(50);
        verify(!offered());
        type("bob");
        tryVerify(() => offered());
        keyClick(Qt.Key_Escape);
        verify(!offered());
        type("b");
        wait(50);
        verify(!offered());
        type("\nx");
        compare(now(), "Write to a@bo @bobb\nx");
        type(" @bob");
        tryVerify(() => offered());
        type(" is ");
        wait(50);
        verify(!offered());
        verify(now().endsWith("@bob is "));
        compare(to.people.length, 0);
    }

    function putPicture() {
        fresh();
        type("Look");
        ClipboardTest.putPicture(1200, 600);
        keyClick(Qt.Key_V, Qt.ControlModifier);
        type("after");
        wait(50);
    }
    function middle() {
        const p = pane.formatter.pictureAt(4);
        const r = frame.frameOf(p);
        return Qt.point(r.x + r.width / 2, r.y + r.height / 2);
    }
    function size() {
        const p = pane.formatter.pictureAt(4);
        return p.width + "x" + p.height;
    }
    function drag(corner, dx, dy) {
        const c = find(frame, i => i.startWidth !== undefined && i.modelData.x === corner[0] && i.modelData.y === corner[1]);
        const p = c.mapToItem(test, 6, 6);
        mousePress(test, p.x, p.y);
        for (let i = 1; i <= 5; ++i) {
            mouseMove(test, p.x + dx * i / 5, p.y + dy * i / 5);
        }
        return p;
    }
    function test_picture1() {
        putPicture();
        compare(size(), "600x300");
        verify(!frame.chosen);
        mouseClick(editor, middle().x, middle().y);
        tryVerify(() => frame.chosen);
        compare(frame.width, 600);
        picture("chosen");
        // Live, in proportion, one step to undo.
        const p = drag([1, 1], -200, -100);
        compare(size(), "400x200");
        mouseRelease(test, p.x - 200, p.y - 100);
        verify(frame.chosen);
        picture("smaller");
        const html = pane.formatter.html();
        verify(/<img [^>]*width="400" height="200"/.test(html.replace(/base64,[^"]*/, "")), html.replace(/base64,[^"]*/, ""));
        keyClick(Qt.Key_Z, Qt.ControlModifier);
        compare(size(), "600x300");
        keyClick(Qt.Key_Y, Qt.ControlModifier);
        compare(size(), "400x200");
        // From the top left, outwards, to no wider than the message.
        mouseClick(editor, middle().x, middle().y);
        tryVerify(() => frame.chosen);
        const q = drag([0, 0], -40, -20);
        compare(size(), "440x220");
        keyClick(Qt.Key_Escape);
        compare(size(), "400x200");
        mouseRelease(test, q.x - 40, q.y - 20);
        compare(size(), "400x200");
        verify(frame.chosen);
        keyClick(Qt.Key_Escape);
        verify(!frame.chosen);
        mouseClick(editor, middle().x, middle().y);
        tryVerify(() => frame.chosen);
        mouseClick(editor, 400, editor.height - 4);
        tryVerify(() => !frame.chosen);
        mouseClick(editor, middle().x, middle().y);
        tryVerify(() => frame.chosen);
        keyClick(Qt.Key_Delete);
        compare(now(), "Lookafter");
        keyClick(Qt.Key_Z, Qt.ControlModifier);
        compare(size(), "400x200");
    }
    function menus() {
        let n = 0;
        const count = i => {
            if (i.visible && i.text === "Remove" && i.clicked !== undefined) {
                ++n;
            }
            for (const c of i.children) {
                count(c);
            }
        };
        count(overlay);
        return n;
    }
    function press(words) {
        mouseClick(editor, middle().x, middle().y, Qt.RightButton);
        tryVerify(() => menus() === 1);
        wait(300);
        verify(!find(overlay, i => i.visible && i.text === "Paste"), "only the picture's menu");
        if (words === "Small") {
            picture("menu");
        }
        mouseClick(find(overlay, i => i.visible && i.text === words && i.clicked !== undefined));
        tryVerify(() => menus() === 0);
    }
    function test_picture2menu() {
        putPicture();
        press("Small");
        compare(size(), "240x120");
        press("Original size");
        compare(size(), "1200x600");
        press("Best fit");
        compare(size(), "848x424");
        press("Remove");
        compare(now(), "Lookafter");
        // By keyboard.
        keyClick(Qt.Key_Z, Qt.ControlModifier);
        editor.select(4, 5);
        verify(frame.chosen);
        keyClick(Qt.Key_Menu);
        tryVerify(() => menus() === 1);
        keyClick(Qt.Key_Escape);
        tryVerify(() => menus() === 0);
    }
    function test_z_send() {
        pane.start({ subject: "Put together" });
        editor.forceActiveFocus();
        type("teh plan for @bob");
        tryVerify(() => offered());
        type("\n");
        type("\n");
        ClipboardTest.putPicture(1200, 600);
        keyClick(Qt.Key_V, Qt.ControlModifier);
        wait(50);
        const at = editor.length - 1;
        pane.formatter.sizePicture(at, 300, 150);
        pane.sync();
        verify(pane.composer.send());
        wait(1500);
        tryCompare(MailEngine, "outboxCount", 0, 20000);
    }
}
