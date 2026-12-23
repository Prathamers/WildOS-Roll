import QtCore
import QtQuick
import QtQuick.Controls as QQC
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI
import "Formats.js" as Formats

// Mail's settings (MailMsSetAccounts.dc, MailMsSetMail.dc,
// MailMsSetPrivacy.dc), in the window in place of the mail. Only what Mail
// does today is here; nothing is shown that doesn't work yet.
Rectangle {
    id: page

    property string section: "accounts"
    property string readingPane: "right"

    signal closeRequested()
    signal addAccount()
    signal signIn(string accountId)
    signal editServers(string accountId)


    radius: UI.Style.radiusPanel
    color: MailStyle.pane
    border.width: 1
    border.color: UI.Style.borderSubtle
    clip: true

    // The sidebar (MailMsSetAccounts.dc and the boards after it), with the
    // words "Find a setting" matches besides each name.
    readonly property var sections: [
        { id: "accounts", name: qsTr("Accounts"), icon: "people", words: qsTr("account add remove sign in default order sync calendar contacts") + " " + qsTr("server port password imap smtp") + " " + qsTr("encryption encrypt sign signed key pgp gpg openpgp fingerprint") },
        { id: "writing", name: qsTr("Writing and signatures"), icon: "signature", words: qsTr("signature spelling plain rich text") + " " + qsTr("autocorrect typos capitals") },
        { id: "replies", name: qsTr("Automatic replies"), icon: "airplane", words: qsTr("away holiday out of office vacation") },
        { id: "rules", name: qsTr("Rules"), icon: "sort", words: qsTr("filter sort move folder") + " " + qsTr("mute unmute muted conversation ignore") },
        { id: "junk", name: qsTr("Junk email"), icon: "junk", words: qsTr("spam block blocked safe senders domain") },
        { id: "privacy", name: qsTr("Privacy and security"), icon: "shield", words: qsTr("pictures trackers read receipts location") },
        { id: "notifications", name: qsTr("Notifications"), icon: "bell", words: qsTr("sound alert new mail closed") },
        { id: "transfer", name: qsTr("Import and export"), icon: "send", words: qsTr("pst thunderbird evolution mbox backup restore export import contacts calendars vcard ics") },
        { id: "mail", name: qsTr("Layout"), icon: "layout", words: qsTr("reading pane layout focused other conversations density preview text size quick actions bottom undo send theme dark light appearance") }
    ]
    property string findText: ""
    readonly property var shownSections: findText.trim().length === 0 ? sections
        : sections.filter(x => (x.name + " " + x.words).toLowerCase().indexOf(findText.trim().toLowerCase()) >= 0)

    RowLayout {
        anchors.fill: parent
        spacing: 0

        ColumnLayout {
            Layout.preferredWidth: 236
            Layout.fillHeight: true
            Layout.margins: 10
            spacing: 2

            RowLayout {
                Layout.fillWidth: true
                Layout.bottomMargin: 8
                UI.IconButton {
                    iconName: "back"
                    tip: qsTr("Back to mail")
                    onClicked: page.closeRequested()
                }
                UI.Label {
                    text: qsTr("Settings")
                    size: 16
                    font.weight: UI.Style.weightSemiBold
                }
            }

            UI.SearchField {
                id: findField
                Layout.fillWidth: true
                Layout.bottomMargin: 6
                placeholderText: qsTr("Find a setting")
                onTextChanged: page.findText = text
                onAccepted: if (page.shownSections.length > 0) page.section = page.shownSections[0].id
            }

            Repeater {
                model: page.shownSections
                delegate: Rectangle {
                    id: nav
                    required property var modelData
                    Layout.fillWidth: true
                    implicitHeight: 34
                    radius: UI.Style.radiusXs
                    color: page.section === modelData.id ? UI.Style.surfaceSelected : navMouse.containsMouse ? MailStyle.paneHover : "transparent"

                    MouseArea {
                        id: navMouse
                        anchors.fill: parent
                        hoverEnabled: true
                        cursorShape: Qt.PointingHandCursor
                        onClicked: page.section = nav.modelData.id
                    }
                    RowLayout {
                        anchors.fill: parent
                        anchors.leftMargin: 12
                        spacing: 10
                        MailIcon {
                            name: nav.modelData.icon
                            size: 16
                            color: page.section === nav.modelData.id ? UI.Style.iconInk : UI.Style.iconMuted
                        }
                        UI.Label {
                            Layout.fillWidth: true
                            text: nav.modelData.name
                            size: 13
                            font.weight: page.section === nav.modelData.id ? UI.Style.weightSemiBold : UI.Style.weightRegular
                            elide: Text.ElideRight
                        }
                    }
                }
            }
            Item {
                Layout.fillHeight: true
            }
        }

        Rectangle {
            Layout.fillHeight: true
            implicitWidth: 1
            color: UI.Style.borderSubtle
        }

        QQC.ScrollView {
            Layout.fillWidth: true
            Layout.fillHeight: true
            clip: true
            contentWidth: availableWidth

            ColumnLayout {
                width: Math.min(720, parent.width - 56)
                x: 28
                spacing: 14

                Item {
                    implicitHeight: 14
                }
                UI.Label {
                    text: page.sections.find(s => s.id === page.section).name
                    size: 22
                    font.weight: UI.Style.weightSemiBold
                }
                UI.Label {
                    Layout.fillWidth: true
                    wrapMode: Text.WordWrap
                    size: 13
                    color: UI.Style.inkMuted
                    text: page.section === "accounts" ? qsTr("Mail, calendar and contacts accounts on this PC")
                        : page.section === "mail" ? qsTr("Layout, reading and how messages are sorted")
                        : page.section === "writing" ? qsTr("Signatures for each account, and how new messages start")
                        : page.section === "transfer" ? qsTr("Move mail, contacts and calendars in and out of Wild OS")
                        : page.section === "replies" ? qsTr("A reply that sends itself while you are away")
                        : page.section === "rules" ? qsTr("Sort, tag and tidy mail as it arrives")
                        : page.section === "junk" ? qsTr("Senders whose mail always or never goes to Junk email")
                        : page.section === "privacy" ? qsTr("What senders can learn about you, and what leaves this PC")
                        : qsTr("When Mail lets you know")
                }

                SettingsAccounts {
                    visible: page.section === "accounts"
                    Layout.fillWidth: true
                    onAddAccount: page.addAccount()
                    onImportMail: page.section = "transfer"
                    onSignIn: function (accountId) {
                        page.signIn(accountId);
                    }
                    onEditServers: function (accountId) {
                        page.editServers(accountId);
                    }
                    onRemoveAccount: function (account) {
                        removeConfirm.ask(account);
                    }
                }

                SettingsTransfer {
                    visible: page.section === "transfer"
                    Layout.fillWidth: true
                }

                SettingsReplies {
                    visible: page.section === "replies"
                    Layout.fillWidth: true
                    onSignIn: function (accountId) {
                        page.signIn(accountId);
                    }
                }

                SettingsRules {
                    visible: page.section === "rules"
                    Layout.fillWidth: true
                }

                SettingsJunk {
                    visible: page.section === "junk"
                    Layout.fillWidth: true
                }

                // Mail
                UI.Card {
                    visible: page.section === "mail"
                    Layout.fillWidth: true
                    ColumnLayout {
                        width: parent.width
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Reading pane")
                            description: qsTr("Hide opens messages in the whole window")
                            Row {
                                spacing: 4
                                Repeater {
                                    model: [
                                        { value: "right", text: qsTr("Show on the right") },
                                        { value: "bottom", text: qsTr("Show on the bottom") },
                                        { value: "off", text: qsTr("Hide") }
                                    ]
                                    delegate: UI.SegmentButton {
                                        required property var modelData
                                        text: modelData.text
                                        checked: page.readingPane === modelData.value
                                        onClicked: page.readingPane = modelData.value
                                    }
                                }
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Density")
                            Row {
                                spacing: 4
                                Repeater {
                                    model: [
                                        { value: "roomy", text: qsTr("Roomy") },
                                        { value: "cosy", text: qsTr("Cosy") },
                                        { value: "compact", text: qsTr("Compact") }
                                    ]
                                    delegate: UI.SegmentButton {
                                        required property var modelData
                                        text: modelData.text
                                        checked: MailPrefs.density === modelData.value
                                        onClicked: MailPrefs.density = modelData.value
                                    }
                                }
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Text size")
                            description: qsTr("For the list and for messages you read.")
                            RowLayout {
                                spacing: 12
                                UI.Slider {
                                    Layout.preferredWidth: 180
                                    accessibleName: qsTr("Text size")
                                    from: 0.85
                                    to: 1.3
                                    stepSize: 0.05
                                    value: MailPrefs.textScale
                                    onMoved: MailPrefs.textScale = Math.round(value * 20) / 20
                                }
                                UI.Label {
                                    Layout.minimumWidth: 40
                                    horizontalAlignment: Text.AlignRight
                                    text: qsTr("%1%").arg(Math.round(MailPrefs.textScale * 100))
                                    color: UI.Style.inkMuted
                                }
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Undo send")
                            description: qsTr("How long you can cancel a message after pressing Send.")
                            Settings {
                                id: sendPrefs
                                category: "Mail"
                                property int undoSend: 10
                            }
                            Row {
                                spacing: 4
                                Repeater {
                                    model: [{ value: 0, text: qsTr("Off") }, { value: 5, text: qsTr("5 seconds") }, { value: 10, text: qsTr("10 seconds") }]
                                    delegate: UI.SegmentButton {
                                        required property var modelData
                                        text: modelData.text
                                        checked: sendPrefs.undoSend === modelData.value
                                        onClicked: sendPrefs.undoSend = modelData.value
                                    }
                                }
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Quick actions")
                            description: qsTr("Shown when you point at a message. Up to four.")
                            UI.Button {
                                id: quickButton
                                readonly property var names: ({ archive: qsTr("Archive"), delete: qsTr("Delete"), flag: qsTr("Flag"), read: qsTr("Read"), pin: qsTr("Pin") })
                                text: (MailPrefs.quickActions || []).length > 0 ? MailPrefs.quickActions.map(k => names[k]).join(", ") : qsTr("None")
                                dropDown: true
                                onClicked: quickMenu.popup(quickButton, 0, quickButton.height + 4)
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Theme")
                            description: qsTr("Mail can stay light or dark whatever Wild OS uses.")
                            Row {
                                spacing: 4
                                Repeater {
                                    model: [
                                        { value: "", text: qsTr("Follow Wild OS") },
                                        { value: "light", text: qsTr("Light") },
                                        { value: "dark", text: qsTr("Dark") }
                                    ]
                                    delegate: UI.SegmentButton {
                                        required property var modelData
                                        text: modelData.text
                                        checked: MailPrefs.theme === modelData.value
                                        onClicked: MailPrefs.theme = modelData.value
                                    }
                                }
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Show Focused and Other in the Inbox")
                            UI.Toggle {
                                checked: Focused.enabled
                                onToggled: Focused.enabled = checked
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Group messages into conversations")
                            description: qsTr("One row per topic, showing the newest message")
                            UI.Toggle {
                                checked: MailEngine.messages.conversations
                                onToggled: MailEngine.messages.conversations = checked
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Mark as read")
                            description: qsTr("When a message you open counts as read.")
                            // The same keys Mail's engine reads (QSettings mail/...).
                            Settings {
                                id: readPrefs
                                category: "mail"
                                property int markRead: 2
                                property string afterRemove: "next"
                            }
                            UI.ComboBox {
                                readonly property var choices: [
                                    { value: 0, text: qsTr("As soon as I open it") },
                                    { value: 2, text: qsTr("After 2 seconds") },
                                    { value: 5, text: qsTr("After 5 seconds") },
                                    { value: -1, text: qsTr("When I move to another message") },
                                    { value: -2, text: qsTr("Never, I'll mark them myself") }
                                ]
                                model: choices
                                textRole: "text"
                                currentIndex: Math.max(0, choices.findIndex(c => c.value === readPrefs.markRead))
                                onActivated: i => readPrefs.markRead = choices[i].value
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("After deleting or archiving")
                            description: qsTr("What opens once a message leaves the list.")
                            UI.ComboBox {
                                readonly property var choices: [
                                    { value: "next", text: qsTr("The next message") },
                                    { value: "previous", text: qsTr("The previous message") },
                                    { value: "list", text: qsTr("Back to the list") }
                                ]
                                model: choices
                                textRole: "text"
                                currentIndex: Math.max(0, choices.findIndex(c => c.value === readPrefs.afterRemove))
                                onActivated: i => readPrefs.afterRemove = choices[i].value
                            }
                        }
                    }
                }

                SettingsSignatures {
                    visible: page.section === "writing"
                    Layout.fillWidth: true
                }

                // Privacy and security
                RowLayout {
                    visible: page.section === "privacy"
                    Layout.fillWidth: true
                    spacing: 10
                    Repeater {
                        model: [
                            { n: MailEngine.trackersThisWeek, t: qsTr("trackers blocked this week") },
                            { n: 0, t: qsTr("read receipts sent") },
                            { n: MailEngine.photosCleaned, t: qsTr("photos sent without location") }
                        ]
                        delegate: UI.Card {
                            required property var modelData
                            Layout.fillWidth: true
                            padding: 16
                            ColumnLayout {
                                width: parent.width
                                spacing: 2
                                UI.Label {
                                    text: modelData.n
                                    size: 26
                                    font.weight: UI.Style.weightSemiBold
                                }
                                UI.Label {
                                    Layout.fillWidth: true
                                    text: modelData.t
                                    size: 12
                                    color: UI.Style.inkMuted
                                    wrapMode: Text.WordWrap
                                }
                            }
                        }
                    }
                }
                UI.Card {
                    visible: page.section === "privacy"
                    Layout.fillWidth: true
                    ColumnLayout {
                        width: parent.width
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Pictures from the web")
                            description: qsTr("Loading pictures tells the sender you opened the message, and roughly where you are. Mail asks each time.")
                            UI.Label {
                                text: qsTr("Always ask")
                                size: 13
                                color: UI.Style.inkMuted
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Show company logos")
                            description: qsTr("Logos come from each company's own website and are kept on this PC. No other service is asked.")
                            UI.Toggle {
                                checked: SenderImages.logos
                                onToggled: SenderImages.logos = checked
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Trackers")
                            description: qsTr("Tiny or hidden pictures that report when you read a message stay blocked, even after Show pictures")
                            UI.Label {
                                text: qsTr("Always blocked")
                                size: 13
                                color: UI.Style.inkMuted
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Read receipts")
                            description: qsTr("When someone asks to know you read their message")
                            UI.Label {
                                text: qsTr("Never sent")
                                size: 13
                                color: UI.Style.inkMuted
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Remove location from photos")
                            description: qsTr("Location, camera and date details are taken out of photos before they're attached")
                            UI.Label {
                                text: qsTr("Always")
                                size: 13
                                color: UI.Style.inkMuted
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("Scripts in messages")
                            description: qsTr("Mail shows messages without running anything in them")
                            UI.Label {
                                text: qsTr("Never run")
                                size: 13
                                color: UI.Style.inkMuted
                            }
                        }
                    }
                }

                // Notifications
                UI.Card {
                    visible: page.section === "notifications"
                    Layout.fillWidth: true
                    // A card sizes itself to one child: the rows go in a column.
                    ColumnLayout {
                        width: parent.width
                        spacing: 0
                        UI.SettingRow {
                            Layout.fillWidth: true
                            title: qsTr("New mail")
                            description: qsTr("A notification for new mail in your Inbox, with Reply, Mark as read and Archive")
                            UI.Toggle {
                                checked: Notifier.enabled
                                onToggled: Notifier.enabled = checked
                            }
                        }
                        UI.SettingRow {
                            Layout.fillWidth: true
                            enabled: Notifier.enabled
                            title: qsTr("While Mail is closed")
                            description: qsTr("Mail keeps checking your Inbox after you close it, so new mail still shows up")
                            UI.Toggle {
                                checked: Notifier.background
                                onToggled: Notifier.background = checked
                            }
                        }
                    }
                }

                Item {
                    implicitHeight: 24
                }
            }
        }
    }

    // Ticks the chosen quick actions; a fifth can't be added until one is
    // taken off, as Outlook allows four.
    UI.Menu {
        id: quickMenu
        entries: ["archive", "delete", "flag", "read", "pin"].map(kind => {
            const chosen = MailPrefs.quickActions || [];
            const on = chosen.indexOf(kind) >= 0;
            return {
                text: quickButton.names[kind],
                checked: on,
                enabled: on || chosen.length < 4,
                run: () => MailPrefs.quickActions = on ? chosen.filter(k => k !== kind) : ["archive", "delete", "flag", "read", "pin"].filter(k => k === kind || chosen.indexOf(k) >= 0)
            };
        })
    }

    UI.Dialog {
        id: removeConfirm
        property var target: ({})
        function ask(account) {
            target = account;
            open();
        }
        title: qsTr("Remove %1?").arg(target.email || "")
        text: qsTr("Mail and settings kept on this PC for this account are deleted. Nothing is deleted from your email provider.")
        iconName: "warning"
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: removeConfirm.close()
            },
            UI.Button {
                kind: "primary"
                danger: true
                text: qsTr("Remove")
                onClicked: {
                    MailEngine.removeAccount(removeConfirm.target.id);
                    removeConfirm.close();
                }
            }
        ]
    }
}
