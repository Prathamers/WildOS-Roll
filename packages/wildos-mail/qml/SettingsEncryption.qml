import QtQuick
import QtQuick.Dialogs
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// Settings, Accounts, Encryption: an account's own OpenPGP keys, how its new
// messages start, and the keys of the people it writes to. Closed until
// asked for, and nothing looks for keys before that.
UI.Expander {
    id: section

    required property string accountId
    property string fullName
    property string email
    property string find: ""
    readonly property var shownOthers: {
        const words = find.trim().toLowerCase();
        return keys.others.filter(k => words.length === 0 || (k.name + " " + k.addresses.join(" ")).toLowerCase().indexOf(words) >= 0);
    }
    property string said: ""

    title: qsTr("Encryption")
    description: qsTr("Sign mail so people know it's from you, and encrypt it so only they can read it")
    iconName: "lock"
    radius: UI.Style.radiusSm
    onExpandedChanged: if (expanded) keys.refresh()

    KeyRing {
        id: keys
        addresses: MailEngine.accounts.length > 0 ? MailEngine.fromAddresses(section.accountId) : []
        onSaid: text => section.said = text
        onKept: section.said = qsTr("Added.")
        onBusyChanged: if (busy) section.said = ""
    }
    KeyOffer {
        id: offer
        keys: keys
    }
    FileDialog {
        id: openDialog
        title: qsTr("Add a key")
        nameFilters: [qsTr("OpenPGP keys (*.asc *.gpg *.pgp *.key)"), qsTr("All files (*)")]
        onAccepted: keys.offerFile(selectedFile)
    }
    FileDialog {
        id: saveDialog
        property string key
        title: qsTr("Save your public key")
        fileMode: FileDialog.SaveFile
        defaultSuffix: "asc"
        nameFilters: [qsTr("OpenPGP keys (*.asc *.gpg *.pgp *.key)")]
        onAccepted: keys.exportKey(key, selectedFile)
    }

    // What a key's end says about it.
    function state(key) {
        return key.ended === "revoked" ? qsTr("Withdrawn") : key.ended === "expired" ? qsTr("Expired") : key.ended.length > 0 ? qsTr("Can't be used") : "";
    }

    component KeyWords: ColumnLayout {
        id: words
        required property var key
        Layout.fillWidth: true
        spacing: 2
        UI.Label {
            Layout.fillWidth: true
            text: words.key.name && words.key.name !== words.key.address ? qsTr("%1 (%2)").arg(words.key.name).arg(words.key.address) : words.key.address
            size: 13
            elide: Text.ElideRight
        }
        UI.Label {
            Layout.fillWidth: true
            text: words.key.fingerprint
            font.family: "monospace"
            size: 12
            color: UI.Style.inkMuted
            wrapMode: Text.WordWrap
            Accessible.name: qsTr("Fingerprint: %1").arg(text)
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 12

        UI.Label {
            text: qsTr("Your keys")
            size: 13
            font.weight: UI.Style.weightSemiBold
        }
        UI.Label {
            visible: keys.ready && keys.own.length === 0
            Layout.fillWidth: true
            text: qsTr("You don't have a key for %1 yet. Make one, or add the one you use elsewhere.").arg(section.email)
            size: 13
            color: UI.Style.inkMuted
            wrapMode: Text.WordWrap
        }
        Repeater {
            model: keys.own
            delegate: RowLayout {
                id: mine
                required property var modelData
                Layout.fillWidth: true
                spacing: 10
                KeyWords {
                    key: mine.modelData
                }
                UI.Chip {
                    visible: text.length > 0
                    text: section.state(mine.modelData) || (mine.modelData.inUse ? qsTr("In use") : "")
                }
                UI.Button {
                    text: qsTr("Save public key")
                    size: "small"
                    enabled: !keys.busy
                    onClicked: {
                        saveDialog.key = mine.modelData.id;
                        saveDialog.open();
                    }
                }
            }
        }
        Flow {
            Layout.fillWidth: true
            spacing: 10
            UI.Button {
                text: qsTr("Make a new key")
                size: "small"
                iconName: "plus"
                enabled: keys.ready && !keys.busy
                onClicked: {
                    section.said = "";
                    keys.create(section.fullName, section.email);
                }
            }
            UI.Button {
                text: qsTr("Add a key from a file")
                size: "small"
                enabled: !keys.busy
                onClicked: openDialog.open()
            }
            UI.Spinner {
                visible: keys.busy
                width: 20
                height: 20
            }
        }
        UI.Label {
            visible: section.said.length > 0
            Layout.fillWidth: true
            text: section.said
            size: 12.5
            color: UI.Style.inkMuted
            wrapMode: Text.WordWrap
            Accessible.role: Accessible.AlertMessage
        }

        Repeater {
            model: [
                { what: "sign", text: qsTr("Sign new messages") },
                { what: "encrypt", text: qsTr("Encrypt new messages") }
            ]
            delegate: RowLayout {
                id: choice
                required property var modelData
                visible: keys.own.some(k => k.inUse)
                Layout.fillWidth: true
                spacing: 10
                UI.Toggle {
                    checked: keys.startsWith(section.accountId, choice.modelData.what)
                    accessibleName: choice.modelData.text
                    onToggled: keys.setStartsWith(section.accountId, choice.modelData.what, checked)
                }
                UI.Label {
                    Layout.fillWidth: true
                    text: choice.modelData.text
                    size: 13
                }
            }
        }

        UI.Label {
            visible: keys.others.length > 0
            Layout.topMargin: 6
            text: qsTr("Other people's keys")
            size: 13
            font.weight: UI.Style.weightSemiBold
        }
        UI.Label {
            visible: keys.others.length > 0
            Layout.fillWidth: true
            text: qsTr("Tick Checked once you've compared the fingerprint with its owner in person or by phone.")
            size: 12.5
            color: UI.Style.inkMuted
            wrapMode: Text.WordWrap
        }
        UI.SearchField {
            visible: keys.others.length > 8
            Layout.preferredWidth: 300
            placeholderText: qsTr("Find a key")
            onTextChanged: section.find = text
        }
        Repeater {
            model: section.shownOthers.slice(0, 50)
            delegate: ColumnLayout {
                id: theirs
                required property var modelData
                // A key can list other people's addresses next to its
                // owner's, so each one is seen and ticked by itself.
                readonly property bool several: modelData.addresses.length > 1
                Layout.fillWidth: true
                spacing: 4
                RowLayout {
                    Layout.fillWidth: true
                    spacing: 10
                    KeyWords {
                        key: theirs.modelData
                    }
                    UI.Chip {
                        visible: text.length > 0
                        text: section.state(theirs.modelData)
                    }
                    UI.CheckBox {
                        text: qsTr("Checked")
                        visible: !theirs.several && theirs.modelData.ended.length === 0
                        checked: theirs.modelData.checked.length > 0
                        onToggled: keys.setChecked(theirs.modelData.id, theirs.modelData.addresses[0], checked)
                    }
                }
                Repeater {
                    model: theirs.several && theirs.modelData.ended.length === 0 ? theirs.modelData.addresses : []
                    delegate: UI.CheckBox {
                        required property string modelData
                        Layout.fillWidth: true
                        text: qsTr("Checked for %1").arg(modelData)
                        checked: theirs.modelData.checked.indexOf(modelData) >= 0
                        onToggled: keys.setChecked(theirs.modelData.id, modelData, checked)
                    }
                }
            }
        }
    }
}
