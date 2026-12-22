pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import QtQuick.Window
import org.kde.taskmanager as TaskManager
import WildOS.UI as UI
import org.wildos.overlays
import org.wildos.shell as WildOS
import WildOS.Clipboard

// The clipboard and emoji panel (ClipboardEmoji.dc): 380 wide, the flyouts'
// glass and 22px corners, 12px inside, with Emoji, Symbols and Clipboard as
// pill tabs. It opens in the bottom right corner above the taskbar, where
// the flyouts open, and closes on Escape, on the same shortcut again, or
// when another window is clicked.
Window {
    id: panel

    readonly property bool clipboardTab: PanelApp.tab === "clipboard"
    property bool wasActive: false
    // The panel has lent the keyboard to the app for an emoji to go in. It
    // stays on the screen meanwhile: hiding it and showing it again played
    // its opening slide with every emoji.
    property bool lending: false

    // The app that was in front when the panel opened: emoji go into it,
    // and it is the app named under what it copied.
    property var target: null
    readonly property var appTask: target && target.valid ? target : tasks.activeTask
    readonly property string activeApp: appTask.valid
        ? String(tasks.data(appTask, TaskManager.AbstractTasksModel.AppName) || "") : ""
    // Terminals paste with Ctrl+Shift+V.
    readonly property bool activeIsTerminal: {
        if (!appTask.valid) {
            return false;
        }
        const id = String(tasks.data(appTask, TaskManager.AbstractTasksModel.AppId) || "").toLowerCase();
        return id.indexOf("terminal") >= 0 || id.indexOf("konsole") >= 0 || id.indexOf("alacritty") >= 0 || id.indexOf("kitty") >= 0;
    }

    Binding {
        target: PanelApp
        property: "appInFront"
        value: tasks.activeTask.valid
    }

    function sameTask(a: var, b: var): bool {
        return a && b && a.valid && b.valid
            && String(tasks.data(a, TaskManager.AbstractTasksModel.WinIdList)) === String(tasks.data(b, TaskManager.AbstractTasksModel.WinIdList));
    }

    width: 380
    height: clipboardTab ? 560 : 460
    color: "transparent"
    flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | (placement.wayland ? 0 : Qt.Tool)
    title: qsTr("Clipboard and emoji")
    visible: false

    TaskManager.TasksModel {
        id: tasks
        groupMode: TaskManager.TasksModel.GroupDisabled
    }

    OverlayPlacement {
        id: placement
        window: panel
        edges: OverlayPlacement.Bottom | OverlayPlacement.Right
        marginRight: 16
        // 14px above the taskbar, as the flyouts sit: the docked bar is
        // 52px tall, the floating pills 62px and 14px off the screen edge.
        fromScreenEdge: true
        marginBottom: (WildOS.TaskbarStyle.floating ? 76 : 52) + 14
        layer: OverlayPlacement.Overlay
        keyboard: OverlayPlacement.OnDemand
        slideFrom: UI.Style.reducedMotion ? OverlayPlacement.NoEdge : OverlayPlacement.Bottom
        scope: "wildos-clipboard"
        mainDisplay: true
    }

    UI.WindowFrame {
        window: panel
        radius: UI.Style.radius2xl
        shadowColor: UI.Style.shadowFlyout
    }

    Connections {
        target: PanelApp
        function onShownChanged() {
            if (PanelApp.shown) {
                panel.target = tasks.activeTask.valid ? tasks.makePersistentModelIndex(tasks.activeTask.row) : null;
                panel.lending = false;
                placement.keyboard = OverlayPlacement.OnDemand;
                panel.wasActive = false;
                panel.visible = true;
                panel.requestActivate();
                pages.focusCurrent();
            } else {
                panel.visible = false;
                panel.lending = false;
                placement.keyboard = OverlayPlacement.OnDemand;
            }
        }
    }

    onActiveChanged: {
        if (active) {
            wasActive = true;
        } else if (lending || PanelApp.typing) {
            PanelApp.keyboardLent();
        } else if (wasActive && visible) {
            PanelApp.shown = false;
        }
    }

    Connections {
        target: PanelApp
        function onTypingChanged() {
            if (PanelApp.typing) {
                // A layer surface that stops asking for the keyboard keeps
                // it until another window is activated, so the app is.
                panel.lending = true;
                placement.keyboard = OverlayPlacement.NoKeyboard;
                if (panel.target && panel.target.valid) {
                    tasks.requestActivate(panel.target);
                }
                if (!panel.active) {
                    PanelApp.keyboardLent();
                }
            } else if (panel.lending) {
                panel.lending = false;
                if (!PanelApp.shown) {
                    return;
                }
                // Another window was clicked meanwhile: the panel closes, as
                // it does when it has the keyboard.
                if (tasks.activeTask.valid && panel.target && !panel.sameTask(tasks.activeTask, panel.target)) {
                    PanelApp.shown = false;
                    return;
                }
                // KWin hands the keyboard straight back to a shown panel
                // that asks for it again; search and place in the list are
                // as they were.
                panel.wasActive = false;
                placement.keyboard = OverlayPlacement.OnDemand;
                panel.requestActivate();
            }
        }
    }

    Rectangle {
        anchors.fill: parent
        radius: UI.Style.radius2xl
        color: UI.Style.glassPanel
        border.width: 1
        border.color: UI.Style.borderGlass
    }

    Item {
        id: pages
        anchors.fill: parent
        anchors.margins: 12
        focus: true

        function focusCurrent(): void {
            if (PanelApp.tab === "clipboard") {
                clipboardPage.start();
            } else if (PanelApp.tab === "emoji") {
                emojiPage.focusSearch();
            } else {
                symbolsPage.focusSearch();
            }
        }

        Keys.onEscapePressed: PanelApp.shown = false

        ColumnLayout {
            anchors.fill: parent
            spacing: 10

            Row {
                id: tabs
                Layout.fillWidth: true
                spacing: 4

                UI.SegmentButton {
                    text: qsTr("Emoji")
                    checked: PanelApp.tab === "emoji"
                    onClicked: {
                        PanelApp.tab = "emoji";
                        pages.focusCurrent();
                    }
                }
                UI.SegmentButton {
                    text: qsTr("Symbols")
                    checked: PanelApp.tab === "symbols"
                    onClicked: {
                        PanelApp.tab = "symbols";
                        pages.focusCurrent();
                    }
                }
                UI.SegmentButton {
                    text: qsTr("Clipboard")
                    checked: PanelApp.tab === "clipboard"
                    onClicked: {
                        PanelApp.tab = "clipboard";
                        pages.focusCurrent();
                    }
                }
            }

            ClipboardPage {
                id: clipboardPage
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: PanelApp.tab === "clipboard"
                activeApp: panel.activeApp
                terminal: panel.activeIsTerminal
                pastes: PanelApp.canPaste && (!PanelApp.fromStart || panel.appTask.valid)
            }

            // The emoji and symbol pages read the whole emoji list, so each
            // is made the first time its tab opens and then kept. The
            // clipboard page stays loaded: its history records all session.
            Loader {
                id: emojiPage
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: PanelApp.tab === "emoji"
                active: visible || status === Loader.Ready
                sourceComponent: GridPage {
                    emoji: true
                    terminal: panel.activeIsTerminal
                }
                function focusSearch(): void {
                    if (item)
                        item.focusSearch();
                }
            }

            Loader {
                id: symbolsPage
                Layout.fillWidth: true
                Layout.fillHeight: true
                visible: PanelApp.tab === "symbols"
                active: visible || status === Loader.Ready
                sourceComponent: GridPage {
                    emoji: false
                    terminal: panel.activeIsTerminal
                }
                function focusSearch(): void {
                    if (item)
                        item.focusSearch();
                }
            }
        }
    }
}
