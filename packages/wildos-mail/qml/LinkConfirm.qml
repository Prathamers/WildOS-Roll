import QtQuick
import WildOS.Mail
import WildOS.UI as UI

// A link in a message opens in the browser after one look at where it
// really goes. When it isn't what it seems (LinkCheck) the question says
// why, and Enter answers Cancel.
Item {
    id: confirm

    property string url
    property var found: ({ kind: "", shown: "", real: "" })
    readonly property bool asking: question.visible || warning.visible

    function ask(address, text) {
        url = address;
        found = LinkCheck.check(address, text || "");
        (found.kind.length > 0 ? warning : question).open();
    }
    function go() {
        Qt.openUrlExternally(confirm.url);
        question.close();
        warning.close();
    }

    UI.Dialog {
        id: question
        title: qsTr("Open this link?")
        text: confirm.url
        iconName: "external"
        buttons: [
            UI.Button {
                text: qsTr("Cancel")
                onClicked: question.close()
            },
            UI.Button {
                kind: "primary"
                text: qsTr("Open")
                onClicked: confirm.go()
            }
        ]
    }

    UI.Dialog {
        id: warning
        severity: "warning"
        keepInHistory: false
        title: confirm.found.kind === "other" ? qsTr("This link goes somewhere else") : qsTr("Be careful with this link")
        text: {
            const f = confirm.found;
            switch (f.kind) {
            case "other":
                return qsTr("It shows %1, but it goes to %2. Scams do this to steal passwords. Some newsletters do it to count clicks.").arg(f.shown).arg(f.real);
            case "number":
                return qsTr("It goes to %1, a number instead of a site's name. Real companies hardly ever do that.").arg(f.real);
            case "letters":
                return qsTr("The site's name uses letters from another alphabet, or ones that are easy to misread, to look like a different site. It is really %1.").arg(f.real);
            case "user":
                return qsTr("It goes to %1. The part of the address before the @ is not the site.").arg(f.real);
            }
            return "";
        }
        buttons: [
            UI.Button {
                kind: "primary"
                text: qsTr("Cancel")
                onClicked: warning.close()
            },
            UI.Button {
                text: qsTr("Open anyway")
                onClicked: confirm.go()
            }
        ]

        UI.Label {
            width: parent ? parent.width : 0
            text: confirm.url
            size: 12
            color: UI.Style.inkMuted
            wrapMode: Text.WrapAnywhere
            maximumLineCount: 3
            elide: Text.ElideRight
        }
    }
}
