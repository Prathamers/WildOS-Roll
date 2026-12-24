import QtQuick
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// A message in a window of its own, from a double-click in the list: the
// reading pane with Reply, Reply all, Forward, Delete and the rest above it.
// Replies open in a window of their own, leaving this one where it is.
UI.AppWindow {
    id: window

    property string messageKey
    property var main: null

    stateKey: "message"
    width: 900
    height: 760
    minimumWidth: 560
    minimumHeight: 480
    visible: true
    title: pane.view.subject.length > 0 ? pane.view.subject : qsTr("Message")

    function reply(mode, source) {
        const view = source || pane.view;
        if (main && !view.answerable()) {
            printToast.show(view.error || qsTr("This message is still opening."));
        } else if (main) {
            main.composeInWindow(view.replyData(mode));
        }
    }

    ColumnLayout {
        anchors.fill: parent
        anchors.margins: window.maximised ? 0 : 1
        spacing: 0

        UI.TitleBar {
            Layout.fillWidth: true
            title: window.title
            tinted: true
            frame: window.frame
        }

        Rectangle {
            Layout.fillWidth: true
            Layout.leftMargin: 12
            Layout.rightMargin: 12
            Layout.topMargin: 8
            implicitHeight: 46
            radius: UI.Style.radiusPanel
            color: MailStyle.pane
            border.width: 1
            border.color: UI.Style.borderSubtle

            RowLayout {
                anchors.fill: parent
                anchors.leftMargin: 8
                anchors.rightMargin: 8
                spacing: 2

                CommandButton {
                    text: qsTr("Reply")
                    iconName: "reply"
                    onClicked: window.reply("reply")
                }
                CommandButton {
                    text: qsTr("Reply all")
                    iconName: "reply-all"
                    onClicked: window.reply("replyAll")
                }
                CommandButton {
                    text: qsTr("Forward")
                    iconName: "forward"
                    onClicked: window.reply("forward")
                }
                Rectangle {
                    implicitWidth: 1
                    implicitHeight: 22
                    Layout.leftMargin: 6
                    Layout.rightMargin: 6
                    color: UI.Style.borderSubtle
                }
                CommandButton {
                    text: qsTr("Delete")
                    iconName: "trash"
                    onClicked: {
                        MailEngine.removeKeys([window.messageKey]);
                        window.close();
                    }
                }
                CommandButton {
                    text: qsTr("Archive")
                    iconName: "archive"
                    onClicked: {
                        MailEngine.archiveKeys([window.messageKey]);
                        window.close();
                    }
                }
                CommandButton {
                    text: qsTr("Flag")
                    iconName: "flag"
                    onClicked: MailEngine.toggleFlag(window.messageKey)
                }
                CommandButton {
                    text: qsTr("Print")
                    iconName: "printer"
                    enabled: pane.hasMessage
                    onClicked: pane.print()
                }
                Item {
                    Layout.fillWidth: true
                }
            }
        }

        ReadingPane {
            id: pane
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 12
            messageKey: window.messageKey
            onReply: function (mode, source) {
                window.reply(mode, source);
            }
            onEditDraft: {
                if (window.main && !pane.view.editable()) {
                    printToast.show(qsTr("This draft can't be edited until it opens."));
                } else if (window.main) {
                    window.main.composeInWindow(pane.view.draftData());
                    window.close();
                }
            }
            onOpenLink: function (url, text) {
                if (!url.startsWith("mailto:")) {
                    linkConfirm.ask(url, text);
                } else if (window.main) {
                    window.main.openLink(url, text);
                }
            }
            onAddContact: (name, address) => {
                if (window.main) {
                    window.main.addContact(name, address);
                    window.main.raise();
                    window.main.requestActivate();
                }
            }
            onMoreMenu: function (x, y, from) {
                moreMenu.popup(from, x, y);
            }
            onForwardInvitation: function (file, title) {
                if (window.main) {
                    window.main.forwardInvitation(file, title);
                    window.main.raise();
                    window.main.requestActivate();
                }
            }
            onSaved: path => printToast.show(qsTr("Saved to %1").arg(path))
            onPrintFailed: printToast.show(qsTr("The printer couldn't be reached."))
        }
    }

    LinkConfirm {
        id: linkConfirm
    }
    // The commands above cover the rest.
    UI.Menu {
        id: moreMenu
        entries: [
            { text: qsTr("Find in this message"), shortcut: "F4", run: () => pane.openFind() },
            { text: qsTr("Print"), icon: "printer", shortcut: "Ctrl+P", run: () => pane.print() }
        ]
    }

    UI.Toast {
        id: printToast
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        z: 60
    }

    Shortcut {
        sequence: StandardKey.Print
        enabled: pane.hasMessage
        onActivated: pane.print()
    }

    Component.onCompleted: {
        raise();
        requestActivate();
    }

    Shortcut {
        sequence: "Escape"
        onActivated: pane.previewing ? pane.previewBack() : pane.finding ? pane.closeFind() : window.close()
    }
}
