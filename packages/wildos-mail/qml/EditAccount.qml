import QtQuick
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// The servers of an account Mail already has, to see and to change. Nothing
// is changed until the new settings have signed in, or the person chooses to
// save them anyway; Cancel leaves everything as it was.
UI.Dialog {
    id: dialog

    property var account: ({})
    readonly property bool oauth: account.auth === "google" || account.auth === "microsoft"
    readonly property bool testing: testNumber !== 0
    property int testNumber: 0
    property string error
    // The IMAP server Mail found next to the POP3 one that was typed.
    property var imapFound: null

    signal signIn(string accountId)
    signal saved()

    function edit(id) {
        account = MailEngine.account(id);
        error = "";
        imapFound = null;
        servers.fill(account);
        open();
    }
    function settings() {
        return Object.assign({}, account, servers.values());
    }
    function check() {
        if (oauth || testing || !servers.complete) {
            return;
        }
        error = "";
        imapFound = null;
        testNumber = MailEngine.testAccount(settings(), servers.password);
    }
    function save(mechanism) {
        const s = settings();
        if (mechanism) {
            s.smtpMechanism = mechanism;
        }
        MailEngine.changeServers(s, servers.password);
        close();
        saved();
    }

    title: qsTr("Server settings")
    text: oauth ? qsTr("%1 signs in on its provider's own page, so these settings can't be changed here.").arg(account.email) : account.email || ""
    width: Math.min(Math.max(560, contentNeed + leftPadding + rightPadding), 600, parent ? parent.width - 48 : 600)

    onClosed: {
        MailEngine.cancelTest(testNumber);
        testNumber = 0;
        servers.password = "";
    }

    Connections {
        target: MailEngine
        function onAccountTested(ok, message, details) {
            if (!dialog.testing || details.test !== dialog.testNumber) {
                return;
            }
            dialog.testNumber = 0;
            if (ok) {
                dialog.save(details.smtpMechanism);
            } else {
                dialog.error = message;
                dialog.imapFound = details.imapHost ? details : null;
            }
        }
    }

    ServerForm {
        id: servers
        Layout.fillWidth: true
        editing: true
        readOnly: dialog.oauth
        enabled: !dialog.testing
        onAccepted: dialog.check()
    }
    UI.Label {
        Layout.fillWidth: true
        visible: dialog.error.length > 0
        text: dialog.error
        size: 13
        color: UI.Style.danger
        wrapMode: Text.WordWrap
    }
    UI.LinkButton {
        visible: dialog.error.length > 0 && dialog.imapFound !== null
        text: dialog.imapFound ? qsTr("Use %1").arg(dialog.imapFound.imapHost) : ""
        onClicked: {
            servers.useIncoming(dialog.imapFound);
            dialog.check();
        }
    }

    buttons: [
        UI.Button {
            visible: !dialog.oauth
            kind: "primary"
            busy: dialog.testing
            enabled: !dialog.testing && servers.complete
            text: dialog.testing ? qsTr("Checking") : qsTr("Save")
            onClicked: dialog.check()
        },
        UI.Button {
            visible: dialog.error.length > 0 && !dialog.testing
            enabled: servers.complete
            text: qsTr("Save anyway")
            onClicked: dialog.save()
        },
        UI.Button {
            visible: dialog.oauth
            text: qsTr("Sign in again")
            onClicked: {
                dialog.close();
                dialog.signIn(dialog.account.id);
            }
        },
        UI.Button {
            text: dialog.oauth ? qsTr("Close") : qsTr("Cancel")
            onClicked: dialog.close()
        }
    ]
}
