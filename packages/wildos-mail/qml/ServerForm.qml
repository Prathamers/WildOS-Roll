import QtQuick
import QtQuick.Layouts
import WildOS.UI as UI

// The servers of a mail account: where mail comes in and goes out, and who
// signs in there. Filled in by hand when an account is added, and to see or
// change them later.
GridLayout {
    id: form

    // Shown, not changed: Google and Microsoft look after theirs.
    property bool readOnly: false
    // An account Mail already has: no password means the one it keeps.
    property bool editing: false
    property alias password: secret.text
    readonly property bool complete: imapHost.text.trim().length > 0 && smtpHost.text.trim().length > 0 && user.text.trim().length > 0
        && imapPort.acceptableInput && smtpPort.acceptableInput
    signal accepted()

    readonly property var securities: ["ssl", "starttls", "none"]
    readonly property var securityNames: [{ value: "ssl", text: "SSL/TLS" }, { value: "starttls", text: "STARTTLS" }, { value: "none", text: qsTr("None") }]

    function fill(settings) {
        useIncoming({ imapHost: settings.imapHost || "", imapPort: settings.imapPort || 993, imapSecurity: settings.imapSecurity || "ssl" });
        smtpHost.text = settings.smtpHost || "";
        smtpPort.text = settings.smtpPort || 465;
        smtpSecurity.currentIndex = securities.indexOf(settings.smtpSecurity || "ssl");
        user.text = settings.user || "";
        smtpUser.text = settings.smtpUser || settings.user || "";
        smtpSignIn.checked = settings.smtpSignIn !== false;
        password = "";
    }
    function useIncoming(server) {
        imapHost.text = server.imapHost;
        imapPort.text = server.imapPort;
        imapSecurity.currentIndex = securities.indexOf(server.imapSecurity);
    }
    function values() {
        const name = user.text.trim();
        const outgoing = smtpUser.text.trim();
        return {
            imapHost: imapHost.text.trim(), imapPort: parseInt(imapPort.text), imapSecurity: securities[imapSecurity.currentIndex],
            smtpHost: smtpHost.text.trim(), smtpPort: parseInt(smtpPort.text), smtpSecurity: securities[smtpSecurity.currentIndex],
            user: name,
            smtpUser: outgoing === name ? "" : outgoing,
            smtpSignIn: smtpSignIn.checked
        };
    }

    columns: 3
    columnSpacing: 10
    rowSpacing: 8

    component Heading: UI.Label {
        size: 13
        font.weight: UI.Style.weightSemiBold
    }

    Heading {
        Layout.columnSpan: 3
        text: qsTr("Incoming mail (IMAP)")
    }
    UI.TextField {
        id: imapHost
        Layout.fillWidth: true
        readOnly: form.readOnly
        placeholderText: qsTr("Server")
        inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase
        onAccepted: form.accepted()
    }
    UI.TextField {
        id: imapPort
        Layout.preferredWidth: 80
        readOnly: form.readOnly
        placeholderText: qsTr("Port")
        validator: IntValidator { bottom: 1; top: 65535 }
        onAccepted: form.accepted()
    }
    UI.ComboBox {
        id: imapSecurity
        Layout.preferredWidth: 130
        enabled: !form.readOnly
        model: form.securityNames
    }
    GridLayout {
        Layout.columnSpan: 3
        Layout.fillWidth: true
        columns: form.readOnly ? 1 : 2
        columnSpacing: 10
        rowSpacing: 4

        UI.Label {
            text: qsTr("Username")
            size: 12
            color: UI.Style.inkMuted
        }
        UI.Label {
            visible: !form.readOnly
            text: qsTr("Password")
            size: 12
            color: UI.Style.inkMuted
        }
        UI.TextField {
            id: user
            // The outgoing name follows while the two are the same.
            property string before
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            readOnly: form.readOnly
            onTextChanged: {
                if (smtpUser.text === before) {
                    smtpUser.text = text;
                }
                before = text;
            }
            onAccepted: form.accepted()
        }
        UI.TextField {
            id: secret
            visible: !form.readOnly
            Layout.fillWidth: true
            Layout.preferredWidth: 1
            revealable: true
            placeholderText: form.editing ? qsTr("Unchanged") : ""
            onAccepted: form.accepted()
        }
    }

    Heading {
        Layout.columnSpan: 3
        Layout.topMargin: 8
        text: qsTr("Outgoing mail (SMTP)")
    }
    UI.TextField {
        id: smtpHost
        Layout.fillWidth: true
        readOnly: form.readOnly
        placeholderText: qsTr("Server")
        inputMethodHints: Qt.ImhUrlCharactersOnly | Qt.ImhNoAutoUppercase
        onAccepted: form.accepted()
    }
    UI.TextField {
        id: smtpPort
        Layout.preferredWidth: 80
        readOnly: form.readOnly
        placeholderText: qsTr("Port")
        validator: IntValidator { bottom: 1; top: 65535 }
        onAccepted: form.accepted()
    }
    UI.ComboBox {
        id: smtpSecurity
        Layout.preferredWidth: 130
        enabled: !form.readOnly
        model: form.securityNames
    }
    UI.CheckBox {
        id: smtpSignIn
        visible: !form.readOnly
        Layout.columnSpan: 3
        Layout.fillWidth: true
        text: qsTr("This server needs a sign-in, with the same password")
        checked: true
    }
    UI.Label {
        visible: smtpUser.visible
        Layout.columnSpan: 3
        text: qsTr("Username for outgoing mail")
        size: 12
        color: UI.Style.inkMuted
    }
    UI.TextField {
        id: smtpUser
        visible: smtpSignIn.checked || form.readOnly
        Layout.columnSpan: 3
        Layout.fillWidth: true
        readOnly: form.readOnly
        onAccepted: form.accepted()
    }
    UI.Label {
        Layout.columnSpan: 3
        Layout.fillWidth: true
        visible: imapSecurity.currentIndex === 2 || smtpSecurity.currentIndex === 2
        text: qsTr("Without SSL/TLS or STARTTLS your password and mail cross the network unprotected.")
        size: 12
        color: UI.Style.warning
        wrapMode: Text.WordWrap
    }
}
