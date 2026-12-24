import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.private.sessions as Sessions
import org.kde.kirigami as Kirigami
import WildOS.UI as UI
import org.wildos.shell as WildOS

MouseArea {
    id: button

    required property PlasmoidItem launcher

    property bool wasExpanded: false
    // Start closes by itself as the Search button beside it is pressed, so
    // whether it was open is taken from just before.
    property bool searchCloses: false
    property double closedAt: 0

    Connections {
        target: button.launcher
        function onExpandedChanged(): void {
            if (!button.launcher.expanded) {
                button.closedAt = Date.now();
            }
        }
    }
    // The taskbar's size (Settings > Personalisation > Taskbar): 1 at
    // Standard, and everything here in proportion.
    readonly property real s: WildOS.TaskbarStyle.scale

    Layout.minimumWidth: Math.round(46 * s)
    Layout.preferredWidth: Math.round(46 * s)
    Layout.minimumHeight: Math.round(46 * s)
    Layout.preferredHeight: Math.round(46 * s)

    hoverEnabled: true
    acceptedButtons: Qt.LeftButton | Qt.RightButton
    Accessible.name: qsTr("Start")
    Accessible.role: Accessible.Button

    // Remembering the state at press time stops a click that closes the popup
    // (it loses focus first) from immediately opening it again.
    onContainsMouseChanged: if (containsMouse) launcher.checkUpdateWaiting()

    onPressed: mouse => {
        if (mouse.button === Qt.LeftButton) {
            wasExpanded = launcher.expanded;
        }
    }
    onClicked: mouse => {
        if (mouse.button === Qt.RightButton) {
            openShortcutMenu(false);
        } else {
            launcher.expanded = !wasExpanded;
        }
    }

    // Win+X (KWin's org.wildos.windowkeys) opens the menu here, on the
    // taskbar of the screen in use, or the main screen's when that one has
    // none. The cog in KWin's snap layouts asks for the Multitasking page of
    // Settings, which has to be started from here to open in front.
    readonly property string screenName: Screen.name

    Connections {
        target: WildOS.ShellRequests
        function onOpenRequested(what: string, screen: string): void {
            // The Search button on this screen's taskbar (org.wildos.search):
            // Start opens with its search box ready to type in.
            if (what === "searchpressed" || what === "search") {
                if (screen !== button.screenName) {
                    return;
                }
                if (what === "searchpressed") {
                    button.searchCloses = button.launcher.expanded || Date.now() - button.closedAt < 250;
                } else {
                    button.launcher.expanded = !button.searchCloses;
                    button.searchCloses = false;
                }
                return;
            }
            if (what !== "startmenu" && what !== "multitasking") {
                return;
            }
            const containment = Plasmoid.containment;
            if (screen ? screen !== button.screenName : !containment || containment.screen !== 0) {
                return;
            }
            WildOS.ShellRequests.answer();
            if (what === "multitasking") {
                // From the button, whose window is up: KWin gives no
                // activation token to Start's while it is closed.
                if (button.launcher.hasWildSettings) {
                    WildOS.AppLauncher.start(button, "org.wildos.settings", ["wildos-settings", "--page", what]);
                } else {
                    button.launcher.settingsMissing();
                }
                return;
            }
            if (shortcutMenu.visible) {
                shortcutMenu.close();
            } else {
                button.launcher.expanded = false;
                button.openShortcutMenu(true);
            }
        }
    }

    // The taskbar is given the keyboard while the menu opened from Win+X is
    // up, so its letters and arrows reach it.
    property bool tookKeyboard: false

    // A right click gives the power-user list Windows keeps on Win+X
    // (MenusShell.dc "Start button"): every row is reachable elsewhere too,
    // and an app that is not installed is left out. Each row has the letter
    // Windows gives it there; opened from the keyboard they are underlined.
    function openShortcutMenu(fromKeyboard: bool): void {
        const start = launcher;
        const session = start.session;
        const has = id => start.appRow(id) >= 0;
        const entries = [];
        if (start.hasWildSettings) {
            entries.push({ text: qsTr("Apps"), icon: "menu-apps", accessKey: "P", run: () => start.openSettingsPage("installedapps") });
        }
        if (has("org.wildos.taskmanager.desktop")) {
            entries.push({ text: qsTr("Task Manager"), icon: "menu-task-manager", accessKey: "T", shortcut: qsTr("Ctrl+Shift+Esc"),
                run: () => start.launchApp("org.wildos.taskmanager.desktop", "") });
        }
        if (start.hasWildSettings) {
            entries.push({ text: qsTr("Settings"), icon: "menu-settings", accessKey: "N", shortcut: "Win+I", run: () => start.openSettings() });
        }
        if (has("org.wildos.files.desktop")) {
            entries.push({ text: qsTr("Files"), icon: "folder", accessKey: "E", shortcut: "Win+E", run: () => start.launchApp("org.wildos.files.desktop", "") });
        }
        if (has("org.wildos.terminal.desktop")) {
            entries.push({ text: qsTr("Terminal"), icon: "terminal", accessKey: "I", run: () => start.launchApp("org.wildos.terminal.desktop", "") });
        }
        if (entries.length > 0) {
            entries.push({ separator: true });
        }
        // Win+S and Win+R open Start, where typing searches and runs.
        entries.push({ text: qsTr("Search"), icon: "search", accessKey: "S", shortcut: "Win+S", run: () => start.expanded = true });
        entries.push({ text: qsTr("Run"), icon: "menu-run", accessKey: "R", shortcut: "Win+R", run: () => start.expanded = true });
        entries.push({ separator: true });
        const power = [
            { text: qsTr("Sign out"), icon: "sign-out", accessKey: "I", run: () => session.requestLogout(Sessions.SessionManagement.ConfirmationMode.Skip) }
        ];
        if (session.canSuspend) {
            power.push({ text: qsTr("Sleep"), icon: "moon", accessKey: "S", run: () => session.suspend() });
        }
        power.push({ text: start.updateWaiting ? qsTr("Update and shut down") : qsTr("Shut down"), icon: "power", accessKey: "U", run: () => start.shutDown() },
            { text: start.updateWaiting ? qsTr("Update and restart") : qsTr("Restart"), icon: "refresh", accessKey: "R", run: () => start.restart() });
        entries.push({ text: qsTr("Shut down or sign out"), icon: "menu-power", accessKey: "U", submenu: power, submenuWidth: 200 });

        shortcutMenu.showAccessKeys = fromKeyboard;
        shortcutMenu.entries = entries;
        // On a rail at the left or right it opens beside the bar, level
        // with the button, as there is nothing above Start to open into.
        if (WildOS.TaskbarStyle.vertical) {
            const at = WildOS.TaskbarStyle.popupPosition(button, shortcutMenu.implicitWidth, shortcutMenu.implicitHeight,
                button.width / 2, button.height / 2);
            shortcutMenu.x = Math.round(at.x);
            shortcutMenu.y = Math.round(at.y);
        } else {
            const scene = button.mapToItem(null, 0, 0);
            shortcutMenu.x = 0;
            shortcutMenu.y = Math.round(-scene.y - 12 - shortcutMenu.implicitHeight);
        }
        if (fromKeyboard && Plasmoid.containment) {
            Plasmoid.containment.status = PlasmaCore.Types.AcceptingInputStatus;
            tookKeyboard = true;
        }
        shortcutMenu.open();
    }

    UI.Menu {
        id: shortcutMenu
        popupType: T.Popup.Window
        minimumWidth: 236
        maximumWidth: 320
        onClosed: {
            if (button.tookKeyboard && Plasmoid.containment) {
                Plasmoid.containment.status = PlasmaCore.Types.PassiveStatus;
            }
            button.tookKeyboard = false;
        }
    }

    // The Taskbar artboard tints the button while Start is open (startBg);
    // hovering gives the same light fill as the app buttons beside it, and
    // holding it down the deeper one the clock and quick settings show.
    Rectangle {
        anchors.centerIn: parent
        width: Math.round(40 * button.s)
        height: Math.round(40 * button.s)
        radius: 8 * button.s
        color: button.pressed ? Style.pressed
             : button.launcher.expanded ? Style.accentTint
             : button.containsMouse ? Style.hover
             : UI.Style.surfaceHoverClear
        Behavior on color {
            ColorAnimation { duration: Style.hoverDuration }
        }
    }

    // The press dip the taskbar's app buttons share (LaunchStates artboard):
    // on the press itself the glyph goes down to 0.86 and back to full size,
    // one quick motion in all. Skipped with reduced motion.
    property real logoScale: 1

    onPressedChanged: {
        if (pressed && !UI.Style.reducedMotion) {
            dip.restart();
        }
    }

    SequentialAnimation {
        id: dip
        NumberAnimation { target: button; property: "logoScale"; to: 0.86; duration: Math.round(UI.Style.motionFast / 3); easing: UI.Style.easeOut }
        NumberAnimation { target: button; property: "logoScale"; to: 1; duration: UI.Style.motionFast - Math.round(UI.Style.motionFast / 3); easing: UI.Style.easeOut }
    }

    // Plasma centres the popup on its visual parent. This invisible strip has
    // the button's height but sits at the middle of the screen, so Start rises
    // from the centre of the taskbar as the design shows, wherever the button
    // is in the centred group. With the taskbar aligned left it sits on the
    // button instead, and Start opens above it, as on Windows. On a rail at
    // the left or right it sits on the button too, so Start opens beside the
    // bar level with the button rather than halfway down the screen.
    Item {
        id: screenCentre
        y: 0
        width: 2
        height: button.height

        function recentre(): void {
            if (WildOS.TaskbarStyle.vertical || launcher.taskbarLeftAligned()) {
                x = (button.width - width) / 2;
                return;
            }
            const origin = button.mapToGlobal(0, 0);
            x = Screen.virtualX + Screen.width / 2 - origin.x - width / 2;
        }
    }

    Component.onCompleted: launcher.popupAnchor = screenCentre

    // The app grid glyph at 30 px, or the W logo when Settings > Taskbar
    // asks for it. Both follow light and dark mode; any other icon set in
    // the widget's settings is shown as it is.
    readonly property var lightVariants: ["wildos-start", "wildos-start-logo"]

    Kirigami.Icon {
        anchors.centerIn: parent
        width: Math.round(30 * button.s)
        height: Math.round(30 * button.s)
        roundToIconSize: false
        source: button.lightVariants.includes(Plasmoid.icon) && !UI.Style.dark ? Plasmoid.icon + "-light" : Plasmoid.icon
        scale: button.logoScale
    }
}
