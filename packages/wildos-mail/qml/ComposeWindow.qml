import QtQuick
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// A message being written in a window of its own: a reply from an opened
// message, or one popped out of the main window.
UI.AppWindow {
    id: window

    property var main: null
    readonly property alias pane: pane
    // Sent with Undo: the window hides while the main window's Sending bar
    // counts down, and comes back if Undo is pressed.
    property bool awaitingUndo: false

    stateKey: "compose"
    width: 900
    height: 760
    minimumWidth: 560
    minimumHeight: 480
    visible: true
    title: pane.composer.subject.length > 0 ? pane.composer.subject : qsTr("New message")

    function backFromUndo() {
        awaitingUndo = false;
        forget.stop();
        visible = true;
        raise();
        requestActivate();
    }

    // A draft still waiting to be filed is filed before the window goes.
    onClosing: pane.composer.flushDraft()
    Component.onDestruction: {
        if (main && main.sendingFrom === window) {
            main.sendingFrom = null;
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

        ComposePane {
            id: pane
            Layout.fillWidth: true
            Layout.fillHeight: true
            Layout.margins: 12
            onClosed: {
                if (window.awaitingUndo) {
                    window.visible = false;
                } else {
                    window.close();
                }
            }
            onFollowLink: function (url, text) {
                if (window.main) {
                    window.main.openLink(url, text);
                    window.main.raise();
                    window.main.requestActivate();
                }
            }
            onProblem: function (text) {
                toast.show(text);
            }
            onSentMessage: {
                if (window.main) {
                    window.main.showNotice(MailEngine.online ? qsTr("Sending") : qsTr("Saved in the Outbox. It goes when you're back online."));
                }
            }
            onSentWithUndo: function (name, seconds) {
                if (window.main) {
                    window.awaitingUndo = true;
                    forget.interval = (seconds + 2) * 1000;
                    forget.restart();
                    window.main.sentFromWindow(window, name, seconds);
                }
            }
            onScheduled: function (when) {
                if (window.main) {
                    window.main.showNotice(qsTr("Scheduled for %1. It waits in the Outbox until then.").arg(when));
                }
            }
            onNeedsKey: {
                if (window.main) {
                    window.main.makeKey();
                    window.main.raise();
                    window.main.requestActivate();
                }
            }
            onNeedsSignature: {
                if (window.main) {
                    window.main.makeSignature();
                    window.main.raise();
                    window.main.requestActivate();
                }
            }
        }
    }

    // Undo's time is up: the message has gone and the window can go too.
    Timer {
        id: forget
        onTriggered: {
            window.awaitingUndo = false;
            window.close();
        }
    }

    UI.Toast {
        id: toast
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 24
        z: 60
    }

    Component.onCompleted: {
        raise();
        requestActivate();
    }
}
