import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// Making or changing a contact group: its name and who is in it, picked from
// People or typed as addresses, and for a new one which account keeps it. A
// category from an account is only a name on each contact, so only its name
// can change here.
UI.Dialog {
    id: editor

    // Address books that can take something new, and the one to offer first.
    property var books: []
    property string defaultBook: ""

    property string kind: "list"
    property string value: ""
    readonly property string chosenBook: books.length > 0 ? books[Math.max(0, bookBox.currentIndex)].uid : ""
    readonly property var turnedDown: value.length === 0 ? books.find(b => b.uid === chosenBook && !b.lists) : undefined

    signal renamed(string was, string name)

    function start(group, people) {
        kind = group.kind || "list";
        value = group.value || "";
        nameField.text = group.name || "";
        members.setText((people || []).join(", "));
        bookBox.currentIndex = Math.max(0, books.findIndex(b => b.uid === defaultBook));
        open();
        nameField.forceActiveFocus();
    }
    function save() {
        members.commit();
        const wrong = kind === "list" ? members.people.find(p => !/^[^\s@]+@[^\s@]+$/.test(members.addressOf(p))) : undefined;
        if (wrong) {
            problem.text = qsTr("\"%1\" doesn't look like an email address.").arg(wrong);
            members.forceActiveFocus();
            return;
        }
        const name = nameField.text.trim();
        if (kind === "group") {
            PeopleEngine.renameGroup(value, name);
            renamed(value, name);
        } else {
            PeopleEngine.saveList({ key: value, name: name, members: members.people, bookUid: chosenBook });
        }
        close();
    }

    title: value ? qsTr("Edit group") : qsTr("New group")
    onOpened: problem.text = ""

    UI.Label {
        text: qsTr("Name")
        size: 12
        color: UI.Style.inkMuted
    }
    UI.TextField {
        id: nameField
        Layout.fillWidth: true
        placeholderText: qsTr("Group name")
    }
    UI.Label {
        visible: editor.kind === "list"
        Layout.topMargin: 6
        text: qsTr("People")
        size: 12
        color: UI.Style.inkMuted
    }
    QQC.ScrollView {
        id: scroller
        visible: editor.kind === "list"
        Layout.fillWidth: true
        Layout.preferredHeight: Math.min(members.implicitHeight, 220)
        contentWidth: availableWidth
        clip: true
        QQC.ScrollBar.vertical: UI.ScrollBar {}

        RecipientField {
            id: members
            width: scroller.availableWidth
            placeholder: qsTr("Type a name or an email address")
            onEdited: problem.text = ""
            // The end of a long group is where the typing is.
            onImplicitHeightChanged: Qt.callLater(() => scroller.contentItem.contentY = Math.max(0, implicitHeight - scroller.height))
        }
    }
    UI.Label {
        id: problem
        visible: text.length > 0
        Layout.fillWidth: true
        size: 12
        color: UI.Style.danger
        wrapMode: Text.Wrap
    }
    UI.Label {
        visible: bookBox.visible
        Layout.topMargin: 6
        text: qsTr("Save in")
        size: 12
        color: UI.Style.inkMuted
    }
    UI.ComboBox {
        id: bookBox
        visible: editor.value.length === 0 && editor.books.length > 1
        Layout.fillWidth: true
        accessibleName: qsTr("Save in")
        model: editor.books.map(b => ({ value: b.uid, text: b.name }))
    }
    UI.Label {
        visible: editor.turnedDown !== undefined
        Layout.fillWidth: true
        text: editor.turnedDown ? qsTr("%1 can't keep groups, so this one is saved on this PC.").arg(editor.turnedDown.name) : ""
        size: 12
        color: UI.Style.inkMuted
        wrapMode: Text.Wrap
    }

    buttons: [
        UI.Button {
            text: qsTr("Cancel")
            onClicked: editor.close()
        },
        UI.Button {
            kind: "primary"
            text: qsTr("Save")
            enabled: nameField.text.trim().length > 0
            onClicked: editor.save()
        }
    ]
}
