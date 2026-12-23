import QtQuick
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// Saved searches, Outlook's search folders: the dialog that names one, and
// the folder pane's menu for renaming, moving and removing them.
Item {
    id: saved

    readonly property var ready: [
        { kind: "unread", name: qsTr("Unread mail") },
        { kind: "flagged", name: qsTr("Flagged") },
        { kind: "attachments", name: qsTr("With attachments") }
    ]
    readonly property var readyLeft: ready.filter(r => !MailEngine.savedSearches.some(s => s.ready === r.kind))

    function indexOf(id) {
        return MailEngine.savedSearches.findIndex(s => s.id === id);
    }
    function nameOf(id) {
        const s = MailEngine.savedSearches[indexOf(id)];
        return s ? s.name : "";
    }
    function askSave() {
        nameDialog.ask("", MailEngine.searchText);
    }
    // `from` is the row when the keyboard asked, as in the folder pane. The
    // menu's rows are made as it opens, not when a search changes, which
    // is while one of them is being clicked.
    function openMenu(id, from) {
        const at = indexOf(id);
        searchMenu.entries = [
            { text: qsTr("Rename"), run: () => nameDialog.ask(id, nameOf(id)) },
            { text: qsTr("Move up"), icon: "chevron-up", enabled: at > 0, run: () => MailEngine.moveSavedSearch(id, at - 1) },
            { text: qsTr("Move down"), icon: "chevron-down", enabled: at < MailEngine.savedSearches.length - 1, run: () => MailEngine.moveSavedSearch(id, at + 1) },
            { separator: true },
            { text: qsTr("Remove"), icon: "delete", danger: true, run: () => removeDialog.ask(id) }
        ];
        show(from);
    }
    function openReadyMenu(from) {
        if (readyLeft.length > 0) {
            searchMenu.entries = [{ header: qsTr("Add") }].concat(readyLeft.map(r => ({ text: r.name, run: () => MailEngine.addReadySearch(r.kind) })));
            show(from);
        }
    }
    function show(from) {
        if (from) {
            searchMenu.popup(from, 16, from.height);
        } else {
            searchMenu.popup();
        }
    }

    UI.Menu {
        id: searchMenu
    }

    UI.Dialog {
        id: nameDialog
        // The one being renamed, or empty for the search on show.
        property string searchId
        property bool first: false
        property var chosen: []
        readonly property string typed: nameField.text.trim().toLowerCase()
        readonly property bool taken: MailEngine.savedSearches.some(s => s.id !== searchId && s.name.toLowerCase() === typed)
        function ask(id, name) {
            searchId = id;
            first = id.length === 0 && MailEngine.savedSearches.length === 0;
            chosen = [];
            nameField.text = name;
            open();
            nameField.forceActiveFocus();
            nameField.selectAll();
        }
        title: searchId.length > 0 ? qsTr("Rename search") : qsTr("Save this search")
        text: searchId.length > 0 ? "" : qsTr("It stays in the folder pane and always shows what fits it now.")
        UI.TextField {
            id: nameField
            Layout.fillWidth: true
            placeholderText: qsTr("Name")
            Accessible.name: qsTr("Name")
            onAccepted: if (saveButton.enabled) saveButton.clicked()
        }
        UI.Label {
            visible: nameDialog.taken
            text: qsTr("There's already a search with this name.")
            size: 12
            color: UI.Style.danger
        }
        UI.Label {
            visible: nameDialog.first
            Layout.topMargin: 6
            text: qsTr("Add these too, for all accounts")
            size: 13
        }
        Repeater {
            model: nameDialog.first ? saved.ready : []
            delegate: UI.CheckBox {
                required property var modelData
                text: modelData.name
                onToggled: nameDialog.chosen = checked ? nameDialog.chosen.concat(modelData.kind) : nameDialog.chosen.filter(k => k !== modelData.kind)
            }
        }
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: nameDialog.close()
            },
            UI.Button {
                id: saveButton
                kind: "primary"
                text: nameDialog.searchId.length > 0 ? qsTr("Rename") : qsTr("Save")
                enabled: nameDialog.typed.length > 0 && !nameDialog.taken
                onClicked: {
                    if (nameDialog.searchId.length > 0) {
                        MailEngine.renameSavedSearch(nameDialog.searchId, nameField.text);
                    } else {
                        MailEngine.saveSearch(nameField.text);
                        for (const r of saved.ready) {
                            if (nameDialog.chosen.indexOf(r.kind) >= 0) {
                                MailEngine.addReadySearch(r.kind);
                            }
                        }
                    }
                    nameDialog.close();
                }
            }
        ]
    }

    UI.Dialog {
        id: removeDialog
        property string searchId
        property string name
        function ask(id) {
            searchId = id;
            name = saved.nameOf(id);
            open();
        }
        title: qsTr("Remove %1?").arg(name)
        text: qsTr("Only the search is removed. The messages it finds stay where they are.")
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: removeDialog.close()
            },
            UI.Button {
                kind: "primary"
                text: qsTr("Remove")
                onClicked: {
                    MailEngine.removeSavedSearch(removeDialog.searchId);
                    removeDialog.close();
                }
            }
        ]
    }
}
