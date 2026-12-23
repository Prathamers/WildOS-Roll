import QtQuick
import WildOS.Mail

// People offered while "@ann" is typed in a message, as in Outlook. The
// keyboard stays in the message: Up and Down move, Enter or Tab picks,
// Escape leaves the words as they are.
ComposePopup {
    id: popup

    property Item editor
    property Formatter formatter
    // Where the message being answered starts, whose words are left alone.
    property int originalAt: -1

    property var suggestions: []
    property int current: 0
    property int start: -1
    // An "@" that Escape was pressed on isn't offered for again.
    property int dismissed: -1

    signal picked(var person, int start, int end)

    // typed is whether the words changed; moving the caret only closes it.
    function look(typed) {
        const at = editor.cursorPosition;
        const found = editor.activeFocus && editor.selectedText.length === 0 && (originalAt < 0 || at < originalAt) ? formatter.mentionAt(at) : {};
        if (found.start === undefined) {
            dismissed = -1;
            close();
            return;
        }
        if (found.start === dismissed || found.text.endsWith(" ") || (!typed && !visible)) {
            close();
            return;
        }
        const people = MailEngine.suggestRecipients(found.text, 20).filter(s => s.kind === "person").slice(0, 6);
        if (people.length === 0) {
            close();
            return;
        }
        suggestions = people;
        current = 0;
        start = found.start;
        place();
        open();
    }
    // Under the "@", or over it where there is no room below.
    function place() {
        const at = editor.positionToRectangle(start);
        const below = at.y + at.height + 4;
        const room = editor.Window.window ? editor.Window.window.height - editor.mapToItem(null, 0, below).y : height;
        x = Math.max(0, Math.min(at.x - 6, editor.width - width));
        y = room < implicitHeight + 6 ? at.y - implicitHeight - 4 : below;
    }
    function choose(index) {
        const person = suggestions[index];
        close();
        if (person) {
            picked(person, start, editor.cursorPosition);
        }
    }
    // True when the key was for the list.
    function key(event) {
        if (!visible || (event.modifiers & ~Qt.KeypadModifier)) {
            return false;
        }
        if (event.key === Qt.Key_Down || event.key === Qt.Key_Up) {
            current = (current + suggestions.length + (event.key === Qt.Key_Down ? 1 : -1)) % suggestions.length;
        } else if (event.key === Qt.Key_Return || event.key === Qt.Key_Enter || event.key === Qt.Key_Tab) {
            choose(current);
        } else if (event.key === Qt.Key_Escape) {
            dismissed = start;
            close();
        } else {
            return false;
        }
        return true;
    }

    parent: editor
    width: 330
    closePolicy: ComposePopup.CloseOnPressOutside

    contentItem: SuggestionList {
        suggestions: popup.suggestions
        current: popup.current
        onCurrentChanged: popup.current = current
        onPicked: index => popup.choose(index)
    }

    Connections {
        target: popup.editor
        function onCursorPositionChanged() {
            if (popup.visible) {
                Qt.callLater(popup.look, false);
            }
        }
        function onActiveFocusChanged() {
            if (!popup.editor.activeFocus) {
                popup.close();
            }
        }
    }
}
