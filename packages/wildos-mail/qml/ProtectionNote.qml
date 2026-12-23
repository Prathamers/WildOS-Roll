import QtQuick
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// What Mail knows about a signed or encrypted message (crypt.h), above its
// words and outside them, so nothing written in a message can pass for it.
// Hidden for ordinary mail.
Rectangle {
    id: note

    required property MessageView mail
    readonly property var about: mail.protection
    readonly property bool encrypted: about.encrypted === true
    readonly property string failure: about.failure || ""
    readonly property string signature: about.signature || ""
    readonly property string who: about.signer && about.signer !== about.signerAddress ? qsTr("%1 (%2)").arg(about.signer).arg(about.signerAddress) : about.signerAddress || ""
    // Something is wrong, rather than only unknown.
    readonly property bool alarming: ["changed", "damaged"].indexOf(failure) >= 0 || ["changed", "otherAddress", "otherHeaders", "revoked", "unreadable"].indexOf(signature) >= 0
    readonly property bool good: failure.length === 0 && signature === "verified" && about.partial !== true

    readonly property string encryption: {
        switch (failure) {
        case "":
            return !encrypted ? "" : signature.length > 0 ? qsTr("Encrypted") : qsTr("Encrypted, but not signed, so it could be from anyone.");
        case "opening":
            return qsTr("This message is encrypted, and is still opening.");
        case "noKey":
            return qsTr("Can't be decrypted: you don't have a key for this message.");
        case "stopped":
            return qsTr("This message is encrypted. It opens once you give the passphrase for your key.");
        case "passphrase":
            return qsTr("Can't be decrypted: that isn't the passphrase for your key.");
        case "changed":
            return qsTr("Can't be decrypted safely: the message was changed or damaged on its way, so none of it is shown.");
        case "smime":
            return qsTr("This message is encrypted with S/MIME, which Mail can't open. It opens in the app that has your certificate.");
        case "noPrompt":
        case "unavailable":
            return qsTr("Can't be decrypted: GnuPG, which opens encrypted mail, isn't working on this PC.");
        default:
            return qsTr("Can't be decrypted: the encrypted part is damaged.");
        }
    }
    readonly property string signing: {
        switch (failure.length > 0 ? "" : signature) {
        case "verified":
            return qsTr("Signed by %1 (verified)").arg(who);
        case "unchecked":
            return qsTr("Signed by %1, but this key isn't trusted yet. Compare its fingerprint with the sender's first.").arg(who);
        case "otherAddress":
            return qsTr("Signed by %1, not by %2, who the message says it's from.").arg(who || qsTr("someone else")).arg(mail.fromAddress);
        case "otherHeaders":
            return qsTr("Signed by %1, but it wasn't sent as shown here.").arg(who);
        case "unknownKey":
            return qsTr("Signed, but you don't have the sender's key, so Mail can't tell who signed it.");
        case "changed":
            return qsTr("The signature is broken: the message was changed after it was signed, or damaged on its way.");
        case "expired":
            return qsTr("Signed by %1 with a key or signature that has expired.").arg(who || mail.fromAddress);
        case "revoked":
            return qsTr("Signed by %1 with a key its owner has withdrawn. Don't rely on it.").arg(who || mail.fromAddress);
        case "unreadable":
            return qsTr("The signature can't be read, so Mail can't tell who signed it.");
        default:
            return "";
        }
    }
    readonly property string rest: about.partial !== true || (failure.length > 0 && failure !== "noKey") ? ""
        : mail.showUnprotected ? qsTr("These parts of the message weren't signed or encrypted. Anyone could have added them.")
        : encrypted ? qsTr("Parts of this message weren't encrypted, so they aren't shown.") : qsTr("Parts of this message weren't signed, so they aren't shown.")

    // What the signed part says of itself, where the message says otherwise.
    readonly property string differs: failure.length > 0 || signing.length === 0 ? "" : [
        about.signedFrom ? qsTr("The signed message is from %1.").arg(about.signedFrom) : "",
        about.signedTo ? qsTr("The signed message was sent to %1.").arg(about.signedTo) : "",
        about.signedDate ? qsTr("The signed message was sent on %1.").arg(about.signedDate) : ""].filter(t => t.length > 0).join(" ")

    // For whoever places it: visible itself is false inside a hidden parent.
    readonly property bool needed: encryption.length + signing.length + rest.length > 0
    implicitHeight: rows.implicitHeight + 16
    radius: UI.Style.radiusXs
    color: good ? UI.Style.successSoft : alarming || rest.length + differs.length > 0 ? UI.Style.warningSoft : UI.Style.accentSoft
    border.width: 1
    border.color: Qt.alpha(good ? UI.Style.success : alarming || rest.length + differs.length > 0 ? UI.Style.warning : UI.Style.accent, 0.3)
    Accessible.role: Accessible.Grouping
    Accessible.name: [encryption, signing, differs, rest].filter(t => t.length > 0).join(" ")

    KeyRing {
        id: keys
        onKept: note.mail.reload()
        onSaid: text => offer.failed(text)
    }
    KeyOffer {
        id: offer
        keys: keys
    }

    component Line: RowLayout {
        id: line
        property string icon
        property string words
        property color tint: UI.Style.accentText
        default property alias links: extra.data
        visible: words.length > 0
        Layout.fillWidth: true
        spacing: 10

        MailIcon {
            name: line.icon
            size: 15
            color: line.tint
        }
        UI.Label {
            Layout.fillWidth: true
            wrapMode: Text.WordWrap
            size: 12.5
            text: line.words
        }
        Row {
            id: extra
            spacing: 12
        }
    }

    ColumnLayout {
        id: rows
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.verticalCenter: parent.verticalCenter
        anchors.leftMargin: 12
        anchors.rightMargin: 12
        spacing: 6

        Line {
            icon: "lock"
            words: note.encryption
            tint: note.failure === "changed" || note.failure === "damaged" ? UI.Style.warning : note.failure.length === 0 && note.good ? UI.Style.success : UI.Style.accentText
            UI.LinkButton {
                visible: ["stopped", "passphrase"].indexOf(note.failure) >= 0
                text: qsTr("Open it")
                size: 13
                onClicked: note.mail.reload()
            }
        }
        Line {
            icon: note.signature === "verified" ? "shield-check" : "shield"
            words: note.signing
            tint: note.signature === "verified" ? UI.Style.success : note.signature === "unknownKey" ? UI.Style.accentText : UI.Style.warning
            UI.LinkButton {
                visible: note.signature === "unknownKey" && note.mail.offersKey
                text: qsTr("Add the sender's key")
                size: 13
                onClicked: keys.offer(note.mail.offeredKey())
            }
            UI.LinkButton {
                visible: note.signature === "verified" || note.signature === "unchecked"
                text: qsTr("Key")
                size: 13
                Accessible.name: qsTr("Show the sender's key")
                onClicked: details.open()
            }
        }
        Line {
            icon: "warning"
            words: note.differs
            tint: UI.Style.warning
        }
        Line {
            icon: "warning"
            words: note.rest
            tint: UI.Style.warning
            UI.LinkButton {
                text: note.mail.showUnprotected ? qsTr("Hide them") : qsTr("Show them")
                size: 13
                onClicked: note.mail.showUnprotected = !note.mail.showUnprotected
            }
        }
    }

    // The fingerprint, to read out to its owner.
    UI.Dialog {
        id: details
        readonly property bool trusted: note.signature === "verified"
        title: note.about.signer || note.about.signerAddress || ""
        text: trusted ? qsTr("This is the key you trust for %1.").arg(note.about.signerAddress || "")
            : qsTr("Compare this fingerprint with %1 in person or by phone, not by email. If every group is the same, the key is theirs.").arg(note.who)
        UI.Label {
            Layout.fillWidth: true
            text: note.about.fingerprint || ""
            font.family: "monospace"
            size: 14
            wrapMode: Text.WordWrap
            Accessible.name: qsTr("Fingerprint: %1").arg(text)
        }
        buttons: [
            UI.Button {
                text: qsTr("Close")
                onClicked: details.close()
            },
            UI.Button {
                kind: "primary"
                visible: !details.trusted
                text: qsTr("It's the same")
                onClicked: {
                    keys.setChecked((note.about.fingerprint || "").replace(/ /g, ""), note.about.signerAddress, true);
                    details.close();
                    note.mail.reload();
                }
            }
        ]
    }
}
