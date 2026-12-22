pragma ComponentBehavior: Bound

import QtQuick
import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.plasma5support as P5Support
import org.kde.notificationmanager as NotificationManager
import org.kde.taskmanager as TaskManager
import org.wildos.shell as WildOS
import org.wildos.overlays
import WildOS.UI as UI
import "Formats.js" as Formats

// The clock at the end of the taskbar: 24-hour time over the date, opening
// the design's notifications and calendar cards. With "showPopups" on it also
// shows new notifications as the design's cards in the corner of the screen,
// in place of Plasma's own notifications widget.
PlasmoidItem {
    id: clock

    // Plasma's time engine follows time zone changes, which a plain Date in
    // this process would not notice until plasmashell restarts.
    P5Support.DataSource {
        id: timeSource
        engine: "time"
        connectedSources: ["Local"]
        interval: WildOS.TaskbarStyle.clockSeconds ? 1000 : 60000
        intervalAlignment: WildOS.TaskbarStyle.clockSeconds ? P5Support.Types.NoAlignment : P5Support.Types.AlignToMinute
    }

    readonly property date now: timeSource.data.Local ? timeSource.data.Local.DateTime : new Date()

    NotificationManager.Settings {
        id: settings
        live: true
    }

    readonly property bool doNotDisturb: {
        const until = settings.notificationsInhibitedUntil;
        const timed = !isNaN(until.getTime()) && now.getTime() < until.getTime();
        return timed || settings.notificationsInhibitedByApplication
            || (settings.inhibitNotificationsWhenScreensMirrored && settings.screensMirrored)
            || (WildOS.DoNotDisturbRules.whenFullScreen && fullScreenApp);
    }

    // The window in front fills its screen, on any screen, as Windows' "When
    // using an app in full screen mode" rule sees it. Games get the same from
    // Wild OS's game mode, which holds notifications back itself.
    property bool fullScreenApp: false

    function checkFullScreen(): void {
        const active = appWindows.activeTask;
        fullScreenApp = active.valid && !!appWindows.data(active, TaskManager.AbstractTasksModel.IsFullScreen);
    }

    Connections {
        target: appWindows
        function onActiveTaskChanged() { clock.checkFullScreen(); }
        function onDataChanged() { clock.checkFullScreen(); }
        function onRowsRemoved() { clock.checkFullScreen(); }
        function onModelReset() { clock.checkFullScreen(); }
    }

    readonly property alias history: historyModel

    // As in Plasma and quick settings, a year from now stands for "until
    // switched off"; switching off also lifts any app's own inhibition.
    function setDoNotDisturb(on: bool): void {
        if (on) {
            const until = new Date();
            until.setFullYear(until.getFullYear() + 1);
            settings.notificationsInhibitedUntil = until;
        } else {
            settings.notificationsInhibitedUntil = undefined;
            settings.revokeApplicationInhibitions();
        }
        settings.save();
    }

    P5Support.DataSource {
        id: shell
        engine: "executable"
        onNewData: source => disconnectSource(source)
    }

    // Settings ships with Wild OS, but if it has gone the click still says
    // something rather than doing nothing.
    // A translated message can hold an apostrophe, which would end the
    // shell's single quotes.
    function shellQuote(text: string): string {
        return "'" + text.replace(/'/g, "'\\''") + "'";
    }

    // Through the shell's launcher, which brings an activation token, so an
    // open Settings comes to the front on the page instead of changing
    // page behind other windows (#351).
    function openSettings(page: string): void {
        WildOS.AppLauncher.start(clock.fullRepresentationItem ?? clock, "org.wildos.settings", ["sh", "-c",
            'if command -v wildos-settings >/dev/null; then exec wildos-settings --page "$1"; fi; '
            + "notify-send -a 'Wild OS' -i preferences-system " + shellQuote(qsTr("Settings is missing")) + " "
            + shellQuote(qsTr("Reinstall it from the Store to change this.")),
            "sh", page]);
        clock.expanded = false;
    }

    NotificationManager.Notifications {
        id: historyModel
        showExpired: true
        showDismissed: true
        showJobs: settings.jobsInNotifications
        sortMode: NotificationManager.Notifications.SortByDate
        sortOrder: Qt.DescendingOrder
        groupMode: NotificationManager.Notifications.GroupDisabled
        blacklistedDesktopEntries: settings.historyBlacklistedApplications
        blacklistedNotifyRcNames: settings.historyBlacklistedServices
        urgencies: NotificationManager.Notifications.CriticalUrgency
            | NotificationManager.Notifications.NormalUrgency
            | (settings.lowPriorityHistory ? NotificationManager.Notifications.LowUrgency : 0)
    }

    // The right-click menu of a notification, in the list and on a pop-up.
    function notificationMenu(n: var): var {
        const desktopEntry = String(n?.desktopEntry || "");
        const name = String(n?.applicationName || "");
        const entries = [];
        // Settings lists apps by their launcher, so only those can be
        // turned back on there.
        if (desktopEntry.length > 0 && name.length > 0) {
            entries.push({ text: qsTr("Turn off notifications from %1").arg(name), icon: "bell", run: () => clock.turnOffApp(desktopEntry) });
        }
        entries.push({ text: qsTr("Notification settings"), icon: "menu-settings", run: () => clock.openSettings("notifications") });
        return entries;
    }

    // No pop-ups, list entries or badges from this app: the switch Settings >
    // Notifications from apps shows for it, where it can be turned back on.
    function turnOffApp(desktopEntry: string): void {
        settings.setApplicationBehavior(desktopEntry, 0);
        settings.save();
    }

    readonly property bool showPopups: Plasmoid.configuration.showPopups

    // Plasma's notifications widget normally reports do not disturb to apps.
    // When this clock shows the pop-ups instead, it does that job too.
    Binding {
        when: clock.showPopups
        target: NotificationManager.Server
        property: "inhibited"
        value: clock.doNotDisturb
        restoreMode: Binding.RestoreBinding
    }

    // Only the clock on the main display's taskbar: the clock on another
    // display's taskbar ("Show my taskbar on all displays") showed every
    // notification a second time on its own screen. Windows puts them on
    // the main display.
    readonly property bool onMainDisplay: !Plasmoid.containment || Plasmoid.containment.screen <= 0

    Loader {
        active: clock.showPopups && clock.onMainDisplay
        sourceComponent: Toasts {
            clock: clock
            settings: settings
        }
    }

    Loader {
        active: clock.showPopups && clock.onMainDisplay
        source: "LockScreenWeather.qml"
        onLoaded: item.now = Qt.binding(() => clock.now)
    }

    // The Caps Lock and Num Lock square in the middle of this screen. Plasma
    // has no indicator of its own for these, so the clock, which is always
    // on the taskbar, carries it.
    Loader {
        active: Plasmoid.formFactor === PlasmaCore.Types.Horizontal || Plasmoid.formFactor === PlasmaCore.Types.Vertical
        sourceComponent: LockKeys {
            quiet: clock.fullScreenApp
            screenInfo: {
                const screens = Qt.application.screens;
                if (Plasmoid.containment) {
                    const g = Plasmoid.containment.screenGeometry;
                    for (let i = 0; i < screens.length; i++) {
                        if (screens[i].virtualX === g.x && screens[i].virtualY === g.y) {
                            return screens[i];
                        }
                    }
                }
                return screens.length > 0 ? screens[0] : null;
            }
        }
    }

    // These take the model the notification came from and its index there.
    function closeNotification(model: var, index: var): void {
        model.close(index);
    }

    // A click on a notification opens what it is about. One that no longer
    // has an action to run (it timed out, or the app that sent it has
    // closed since) opens its app instead, as Windows does.
    function invokeDefault(model: var, index: var, resident: bool): void {
        if (model.data(index, NotificationManager.Notifications.HasDefaultActionRole)) {
            model.invokeDefaultAction(index,
                resident ? NotificationManager.Notifications.None : NotificationManager.Notifications.Close);
            return;
        }
        const entry = String(model.data(index, NotificationManager.Notifications.DesktopEntryRole) || "");
        if (entry.length === 0) {
            return;
        }
        openApp(entry);
        if (!resident) {
            model.close(index);
        }
        clock.expanded = false;
    }

    // Every window on every desktop, for bringing an app's window forward.
    TaskManager.TasksModel {
        id: appWindows
        groupMode: TaskManager.TasksModel.GroupDisabled
    }

    // The app's window when it has one open, else the app started.
    function openApp(desktopEntry: string): void {
        const entry = desktopEntry.replace(/\.desktop$/, "");
        for (let row = 0; row < appWindows.count; row++) {
            const index = appWindows.index(row, 0);
            // A minimised copy (CopyWindows) goes by the app's name but is
            // not the app.
            if (appWindows.data(index, TaskManager.AbstractTasksModel.AppPid) === ShellWindow.pid) {
                continue;
            }
            const appId = String(appWindows.data(index, TaskManager.AbstractTasksModel.AppId) || "").replace(/\.desktop$/, "");
            if (appId.toLowerCase() === entry.toLowerCase()) {
                appWindows.requestActivate(index);
                return;
            }
        }
        shell.connectSource("setsid -f kstart --application " + shellQuote(entry) + " >/dev/null 2>&1");
    }

    function invokeAction(model: var, index: var, name: string, resident: bool): void {
        model.invokeAction(index, name,
            resident ? NotificationManager.Notifications.None : NotificationManager.Notifications.Close);
    }

    // "Clear all" empties the list, as Windows does: finished notifications
    // are removed and any still showing are dismissed. Running jobs stay.
    function clearAll(): void {
        history.clear(NotificationManager.Notifications.ClearExpired);
        for (let row = history.count - 1; row >= 0; row--) {
            const index = history.index(row, 0);
            // Only a copy still going stays; a finished or failed one is
            // cleared like any other notification.
            const job = history.data(index, NotificationManager.Notifications.TypeRole) === NotificationManager.Notifications.JobType;
            if (!job || history.data(index, NotificationManager.Notifications.JobStateRole) === NotificationManager.Notifications.JobStateStopped) {
                history.close(index);
            }
        }
    }

    // KWin's hot corners and touchpad gestures open the notifications
    // through plasmashell; only the clock on the screen they name answers.
    Connections {
        target: WildOS.ShellRequests
        function onNotificationsRequested(x: int, y: int): void {
            const screen = Plasmoid.containment ? Plasmoid.containment.screenGeometry : null;
            if (screen && x >= screen.x && y >= screen.y && x < screen.x + screen.width && y < screen.y + screen.height) {
                clock.expanded = !clock.expanded;
            }
        }
        // Win+Alt+D (KWin's org.wildos.windowkeys), on the taskbar of the
        // screen in use, or the main screen's when that one has none.
        function onOpenRequested(what: string, screen: string): void {
            const containment = Plasmoid.containment;
            if (what !== "calendar" || (screen ? screen !== clock.screenName : !containment || containment.screen !== 0)) {
                return;
            }
            WildOS.ShellRequests.answer();
            clock.expanded = !clock.expanded;
        }
    }

    readonly property string screenName: Screen.name

    onExpandedChanged: {
        if (!clock.expanded) {
            history.lastRead = new Date();
        }
    }

    Plasmoid.backgroundHints: PlasmaCore.Types.NoBackground
    Plasmoid.icon: "preferences-system-time"
    Plasmoid.title: qsTr("Date, time and notifications")
    toolTipMainText: Formats.longDate(now)
    toolTipSubText: {
        const unread = history.unreadNotificationsCount;
        const lines = [];
        if (unread > 0) {
            lines.push(unread === 1 ? qsTr("1 new notification") : qsTr("%1 new notifications").arg(unread));
        }
        if (doNotDisturb) {
            lines.push(qsTr("Do not disturb is on"));
        }
        return lines.join("\n");
    }

    preferredRepresentation: compactRepresentation
    compactRepresentation: ClockButton {
        clock: clock
    }
    fullRepresentation: ClockFlyout {
        clock: clock
    }

    Component.onCompleted: {
        checkFullScreen();
        if (Plasmoid.hasOwnProperty("activationTogglesExpanded")) {
            Plasmoid.activationTogglesExpanded = true;
        }
    }
}
