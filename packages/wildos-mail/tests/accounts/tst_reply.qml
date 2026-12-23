import QtQuick
import QtTest
import WildOS.Mail

// The message answered goes under the reply with its formatting, and what
// typing does in the message. cases.sh delivers the messages, listens for
// pictures being fetched from the web and looks at what was sent.
TestCase {
    name: "reply"
    when: windowShown
    width: 900
    height: 700
    visible: true

    MessageView { id: view }
    ComposePane {
        id: pane
        anchors.fill: parent
        inlineMode: true
        property string said
        onProblem: text => said = text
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
    readonly property Item editor: find(pane, i => i.placeholderText !== undefined && i.textDocument !== undefined)

    function open(subject) {
        for (let i = 0; i < MailEngine.messages.count; ++i) {
            view.key = MailEngine.messages.keyAt(i);
            tryVerify(() => view.ready && view.shownKey === view.key, 15000);
            if (view.subject === subject) {
                return;
            }
        }
        fail("no message called " + subject);
    }
    function type(words) {
        for (const c of words) {
            c === "\n" ? keyClick(Qt.Key_Return) : c === " " ? keyClick(Qt.Key_Space) : keyClick(c);
        }
    }
    function fresh() {
        pane.start({});
        editor.forceActiveFocus();
    }
    function test_1account() {
        MailEngine.saveAccount({
            email: "me@good.test", user: "me@good.test", provider: "other", fullName: "Me", name: "Post",
            imapHost: "imap.good.test", imapPort: 993, imapSecurity: "ssl",
            smtpHost: "smtp.good.test", smtpPort: 465, smtpSecurity: "ssl"
        }, "right");
        tryVerify(() => MailEngine.messages.count >= 6, 15000);
    }
    function test_2simple() {
        open("Numbers");
        pane.start(view.replyData("reply"));
        compare(pane.composer.originalHtml, "");
        verify(!pane.written);
        const text = editor.getText(0, editor.length);
        verify(text.indexOf("Second quarter") > 0, text);
        verify(text.indexOf("Cc: ") > 0 && text.indexOf("Subject: Numbers") > 0, text);
        compare(editor.cursorPosition, 0);
        editor.forceActiveFocus();
        type("Looks good");
        verify(pane.written);
        pane.sync();
        const html = pane.composer.bodyHtml;
        verify(html.indexOf("<table") > 0);
        verify(html.indexOf("data:image/png;base64,") > 0, "the picture came along");
        verify(html.indexOf("wildos-remote") < 0);
        pane.composer.to = "bob@good.test";
        verify(pane.composer.send());
        tryCompare(MailEngine, "outboxCount", 0, 20000);
    }
    // Pictures written in ways only the editor's own reading would find.
    function test_2sly() {
        open("Sly pictures");
        pane.start(view.replyData("reply"));
        verify(editor.getText(0, editor.length).indexOf("Sly words") > 0);
        wait(1000);
    }
    function test_3designed() {
        open("Offer");
        pane.start(view.replyData("reply"));
        const original = pane.composer.originalHtml;
        verify(original.indexOf("bgcolor=\"#ff8800\"") > 0, original);
        verify(original.indexOf("/logo.png") > 0);
        verify(original.indexOf("/open.gif") < 0, "the tracker is gone");
        wait(300);
        const shown = find(pane, i => i.allowRemote !== undefined && i.contentHeight !== undefined);
        verify(shown.contentHeight > 40 && shown.height > 40, shown.contentHeight + " " + shown.height);
        type("No thanks");
        // Undo send and Drafts carry it.
        pane.park("k");
        verify(pane.resume("k"));
        compare(pane.composer.originalHtml, original);
        pane.sync();
        pane.composer.to = "bob@good.test";
        verify(pane.composer.send());
        tryCompare(MailEngine, "outboxCount", 0, 20000);
        // Edited, it becomes part of the words and keeps its picture's address.
        pane.start(view.replyData("reply"));
        pane.mergeOriginal();
        pane.sync();
        compare(pane.composer.originalHtml, "");
        verify(pane.composer.bodyHtml.indexOf("/logo.png") > 0);
        wait(500);
        pane.composer.discard();
    }
    function test_4lists() {
        fresh();
        type("* one\ntwo\n\nafter");
        compare(editor.getText(0, editor.length), "one\u2029two\u2029after");
        pane.sync();
        compare((pane.composer.bodyHtml.match(/<li/g) || []).length, 2);
        fresh();
        type("1. one");
        verify(pane.formatter.numbered);
        fresh();
        type("a * b");
        compare(editor.getText(0, editor.length), "a * b");
    }
    function test_5format() {
        fresh();
        type("middle");
        keyClick(Qt.Key_E, Qt.ControlModifier);
        compare(pane.formatter.alignment, "center");
        keyClick(Qt.Key_L, Qt.ControlModifier);
        compare(pane.formatter.alignment, "left");
        editor.selectAll();
        pane.formatter.toggleStrikeOut();
        pane.sync();
        verify(pane.composer.bodyHtml.indexOf("line-through") > 0);
    }
    function test_6picture() {
        fresh();
        ClipboardTest.putPicture(1400, 700);
        editor.forceActiveFocus();
        keyClick(Qt.Key_V, Qt.ControlModifier);
        pane.sync();
        const m = pane.composer.bodyHtml.match(/<img[^>]*src="data:image\/png;base64,[^>]*>/);
        verify(m !== null, pane.composer.bodyHtml.slice(0, 600));
        verify(/width="600"/.test(m[0]), m[0].replace(/base64,[^"]*/, ""));
        ClipboardTest.putWords("just words");
        verify(!pane.formatter.canPastePicture());
    }
    function test_7files_data() {
        return [
            { tag: "en", words: "The plan is attached.", asks: true }, { tag: "en2", words: "See attachment", asks: true },
            { tag: "de", words: "Anbei der Plan", asks: true }, { tag: "fr", words: "Voir la pièce jointe", asks: true },
            { tag: "ru", words: "Файл во вложении", asks: true }, { tag: "zh", words: "请看附件", asks: true },
            { tag: "ar", words: "الملف مرفق", asks: true }, { tag: "vi", words: "Xem tệp đính kèm", asks: true },
            { tag: "emotional", words: "I am attached to this plan", asks: false }, { tag: "none", words: "See you at three", asks: false },
            { tag: "inside", words: "unattached", asks: false }
        ];
    }
    function test_7files(d) {
        fresh();
        editor.insert(0, d.words);
        compare(pane.forgotFiles(), d.asks);
    }
    function test_8onlyOwnWords() {
        open("Numbers");
        pane.start(view.replyData("reply"));
        verify(editor.getText(0, editor.length).indexOf("attached") > 0);
        verify(!pane.forgotFiles());
    }
    ComposePane {
        id: other
        width: 600
        height: 500
    }
    function test_9carriedOver() {
        open("Offer");
        pane.start(view.replyData("reply"));
        const original = pane.composer.originalHtml;
        type("Mine");
        other.adopt(pane);
        compare(other.composer.originalHtml, original);
        verify(other.replying);
        other.dropOriginal();
        other.sync();
        verify(other.composer.quote.length === 0 && other.composer.bodyText.indexOf("Mine") === 0);
        other.composer.discard();
        // A draft that kept the original apart opens the same way.
        open("Kept draft");
        pane.start(view.draftData());
        compare(editor.getText(0, editor.length).trim(), "My words");
        verify(pane.composer.originalHtml.indexOf("#ff8800") > 0);
        verify(pane.composer.quote.indexOf("Half price") >= 0);
        pane.composer.discard();
    }
}
