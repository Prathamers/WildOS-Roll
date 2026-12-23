import QtQuick
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// Asks before a key from a file or a message is kept: whose it says it is,
// and its fingerprint to compare. KeyRing does the keeping.
UI.Dialog {
    id: dialog

    required property KeyRing keys
    property string problem: ""
    readonly property bool own: keys.offered.some(k => k.secret)

    // What went wrong, where there is no toast to say it.
    function failed(words) {
        problem = words;
        open();
    }

    title: problem.length > 0 ? qsTr("The key wasn't added") : own ? qsTr("Add your key?") : keys.offered.length > 1 ? qsTr("Add these keys?") : qsTr("Add this key?")
    text: problem.length > 0 ? problem
        : own ? qsTr("This file has a private key. Add it only if it's your own.")
        : qsTr("A key can claim any name. Before trusting it, compare the fingerprint with its owner in person or by phone, then mark the key as checked.")

    Connections {
        target: dialog.keys
        function onOfferedChanged() {
            if (dialog.keys.offered.length > 0) {
                dialog.problem = "";
                dialog.open();
            }
        }
    }
    onClosed: {
        if (keys.offered.length > 0) {
            keys.refuseOffer();
        }
    }

    Repeater {
        model: dialog.problem.length > 0 ? [] : dialog.keys.offered.slice(0, 5)
        delegate: ColumnLayout {
            id: key
            required property var modelData
            Layout.fillWidth: true
            spacing: 2
            UI.Label {
                Layout.fillWidth: true
                text: key.modelData.name || key.modelData.address
                size: 14
                font.weight: UI.Style.weightSemiBold
                elide: Text.ElideRight
            }
            UI.Label {
                Layout.fillWidth: true
                text: key.modelData.addresses.join(", ")
                size: 12.5
                color: UI.Style.inkMuted
                wrapMode: Text.WordWrap
            }
            UI.Label {
                Layout.fillWidth: true
                text: key.modelData.fingerprint
                font.family: "monospace"
                size: 13
                wrapMode: Text.WordWrap
                Accessible.name: qsTr("Fingerprint: %1").arg(text)
            }
        }
    }
    UI.Label {
        visible: dialog.problem.length === 0 && dialog.keys.offered.length > 5
        text: qsTr("And %1 more").arg(dialog.keys.offered.length - 5)
        size: 12.5
        color: UI.Style.inkMuted
    }

    buttons: [
        UI.Button {
            text: dialog.problem.length > 0 ? qsTr("Close") : qsTr("Cancel")
            onClicked: dialog.close()
        },
        UI.Button {
            kind: "primary"
            visible: dialog.problem.length === 0
            text: qsTr("Add")
            onClicked: {
                dialog.keys.acceptOffer();
                dialog.close();
            }
        }
    ]
}
