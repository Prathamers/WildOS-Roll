import QtQuick
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// Under a message being signed or encrypted: what that covers, and whose key
// is missing, while there is still time to do something about it.
RowLayout {
    id: line

    required property Composer composer
    readonly property bool stuck: composer.needsKey || (composer.encrypt && composer.missingKeys.length > 0)
    readonly property bool exposed: composer.quotesEncrypted && !composer.encrypt

    signal needsKey()

    visible: composer.sign || composer.encrypt || exposed
    spacing: 8

    MailIcon {
        name: line.exposed || line.stuck ? "shield" : "lock"
        size: 14
        color: line.exposed || line.stuck ? UI.Style.warning : UI.Style.success
    }
    UI.Label {
        Layout.fillWidth: true
        size: 12
        color: line.exposed || line.stuck ? UI.Style.warning : UI.Style.inkMuted
        wrapMode: Text.WordWrap
        text: {
            const c = line.composer;
            if (c.needsKey && (c.sign || c.encrypt)) {
                return qsTr("You need a key of your own for this address first.");
            }
            if (c.encrypt && c.missingKeys.length > 0) {
                return qsTr("You don't have a key for %1, so this can't be encrypted for them.").arg(c.missingKeys.join(", "));
            }
            if (line.exposed) {
                return qsTr("This answers an encrypted message, but won't be encrypted itself.");
            }
            const words = [c.encrypt && c.sign ? qsTr("This will be signed and encrypted.") : c.encrypt ? qsTr("This will be encrypted, but not signed.") : qsTr("This will be signed, not encrypted.")];
            if (c.encrypt) {
                words.push(qsTr("The subject is encrypted too, but who it's to and when it's sent aren't."));
                if (c.uncheckedKeys.length > 0) {
                    words.push(qsTr("You haven't checked the key for %1.").arg(c.uncheckedKeys.join(", ")));
                }
            }
            return words.join(" ");
        }
    }
    UI.LinkButton {
        visible: line.stuck
        text: qsTr("Encryption settings")
        size: 12
        onClicked: line.needsKey()
    }
}
