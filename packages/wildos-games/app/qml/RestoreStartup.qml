import QtQuick
import WildOS.UI as UI

// Shown in place of the library when putting back a backup was interrupted, until it is
// finished or undone. The engine's RestoreStartup.cpp opens it.
UI.AppWindow {
    id: window

    property bool couchMode: false

    width: 760
    height: 460
    visible: true
    rememberSize: false
    title: qsTr("Games")
    onClosing: event => {
        if (Recovery.busy) {
            event.accepted = false;
        }
    }

    function step(forward) {
        activeFocusItem?.nextItemInFocusChain(forward)?.forceActiveFocus(Qt.TabFocusReason);
    }

    Connections {
        target: RecoveryController
        function onAcceptRequested() {
            if (window.active && typeof window.activeFocusItem?.click === "function") {
                window.activeFocusItem.click();
            }
        }
        function onBackRequested() { if (window.active) window.close() }
        function onFocusDirectionRequested(key) {
            if (window.active) {
                window.step(key === Qt.Key_Down || key === Qt.Key_Right);
            }
        }
    }

    UI.TitleBar {
        id: titleBar
        width: parent.width
        title: window.title
        frame: window.frame
    }

    Column {
        anchors.centerIn: parent
        width: parent.width - 96
        spacing: 16

        UI.Label {
            width: parent.width
            text: Recovery.busy ? qsTr("Restoring your library") : qsTr("The restore did not finish")
            font.pixelSize: UI.Style.px(24)
            wrapMode: Text.Wrap
        }

        UI.Label {
            width: parent.width
            text: Recovery.message
            wrapMode: Text.Wrap
        }

        UI.Label {
            width: parent.width
            wrapMode: Text.Wrap
            color: UI.Style.inkMuted
            text: Recovery.busy ? qsTr("Keep Games open. Your library opens when this is done.")
                : Recovery.recorderRunning ? qsTr("The play time recorder is using your library. Stop it to put the backup in place. It starts again afterwards.")
                : qsTr("Your library stays closed until this is done. Try again, or undo the restore. Your saved copies are in the recovery folder.")
        }

        Flow {
            width: parent.width
            spacing: 8
            visible: !Recovery.busy

            UI.Button {
                focus: true
                text: Recovery.recorderRunning ? qsTr("Stop it and restore") : qsTr("Try again")
                onClicked: Recovery.recorderRunning ? Recovery.stopRecorderAndRetry() : Recovery.retry()
            }
            UI.Button {
                enabled: Recovery.canUndo
                text: qsTr("Undo the restore")
                onClicked: Recovery.undo()
            }
            UI.Button {
                text: qsTr("Open the recovery folder")
                onClicked: Qt.openUrlExternally(Recovery.recoveryFolder)
            }
            UI.Button {
                text: qsTr("Close")
                onClicked: window.close()
            }
        }
    }
}
