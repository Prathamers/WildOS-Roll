pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Window
import QtQuick.Templates as T
import org.kde.plasma.plasmoid
import org.kde.notificationmanager as NotificationManager
import WildOS.UI as UI
import org.wildos.overlays
import org.wildos.shell as WildOS

// New notifications as toasts in the top right corner (Overlays.dc): 380
// wide, the flyouts' glass and 22px corners, 18px in from the edges, the
// newest on top and older ones below. Settings > System > Notifications can
// put them bottom right instead, as on Windows: above the taskbar, the
// newest at the bottom and older ones above it. Each slides in from the right, stays 6 seconds
// (the pointer on it holds it there), then goes to the notification list in
// the clock flyout. Buttons sit under the text, the main one on the right.
// As on Windows, one can be swiped away toward the edge, which sends it to
// the list early, and a right click gives the list's own menu.
// With the taskbar a rail down the right edge they stay on the right,
// beside it, as Windows 10 puts them next to a taskbar on the right.
// They follow Plasma's notification settings for which apps may pop up and
// for do not disturb, and stay hidden while the flyout is open, since the
// same notifications are listed there.
Item {
    id: toasts

    required property var clock
    required property var settings

    readonly property int edgeMargin: 18
    // At the bottom they sit above the taskbar, measured from the screen
    // edge, since floating pills keep no space free for them and they would
    // cover the clock. The bar's own window is the room it takes, the gap
    // under the pills included. A taskbar set to hide (Plasma's AutoHide and
    // DodgeWindows) is out of the way, so they go down to the edge, as
    // Windows puts them with an auto-hiding taskbar.
    readonly property var taskbarWindow: clock.Window.window
    readonly property bool taskbarHides: taskbarWindow !== null && taskbarWindow.visibilityMode !== undefined
        && (taskbarWindow.visibilityMode === 1 || taskbarWindow.visibilityMode === 2)
    // While a hiding taskbar slides in (KWin's org.wildos.taskbarreveal says
    // so) they rise above it, and drop back to the edge when it goes.
    property bool taskbarShowing: false
    // A rail down the side takes nothing from the bottom: its window is
    // the screen's whole height.
    readonly property int taskbarRoom: (taskbarHides && !taskbarShowing) || WildOS.TaskbarStyle.vertical ? 0 : taskbarWindow ? taskbarWindow.height : 52
    // The room glides with the taskbar rather than jumping.
    property real lift: taskbarRoom
    Behavior on lift {
        NumberAnimation {
            duration: UI.Style.motionNormal
            easing: UI.Style.easeOut
        }
    }

    Connections {
        target: WildOS.ShellRequests
        function onTaskbarHiddenChanged(x: int, y: int, hidden: bool): void {
            const g = Plasmoid.containment ? Plasmoid.containment.screenGeometry : null;
            if (g && x >= g.x && y >= g.y && x < g.x + g.width && y < g.y + g.height) {
                toasts.taskbarShowing = !hidden;
            }
        }
    }
    // A rail down the right edge is measured from the screen edge, like the
    // taskbar at the bottom, since floating pills may keep no space free.
    // It is the rail's own window, the gap beside the pills included.
    readonly property bool railOnRight: WildOS.TaskbarStyle.edge === "right"
    readonly property int railRoom: !railOnRight || (taskbarHides && !taskbarShowing) ? 0 : taskbarWindow ? taskbarWindow.width : 52
    property real railLift: railRoom
    Behavior on railLift {
        NumberAnimation {
            duration: UI.Style.motionNormal
            easing: UI.Style.easeOut
        }
    }
    // Measured from the screen edge at the top too, they keep clear of a
    // top bar there themselves.
    readonly property bool fromScreenEdge: atBottom || railOnRight
    readonly property int topBar: sideBar("top")
    // Measured from the screen edge, they also keep clear of a top bar
    // standing on the right edge.
    readonly property int rightBar: sideBar("right")

    function sideBar(side: string): int {
        const bar = WildOS.TopBarSettings;
        if (!bar || !bar.enabled || bar.autoHide) {
            return 0;
        }
        const name = screenInfo ? screenInfo.name : "";
        return bar.positionFor(name) === side ? bar.thicknessFor(name) : 0;
    }
    readonly property bool atBottom: settings.popupPosition === NotificationManager.Settings.BottomRight
        || settings.popupPosition === NotificationManager.Settings.BottomCenter
        || settings.popupPosition === NotificationManager.Settings.BottomLeft
    // Overlays.dc puts the second toast's top 130px below the first's.
    readonly property int gap: 24

    // Wild OS shows toasts for 6 seconds. Plasma's own default is 5, so a
    // timeout still at that default means nobody chose one.
    readonly property int defaultTimeout: settings.popupTimeout === 5000 ? 6000 : settings.popupTimeout

    // The screen the taskbar is on, which is where Windows shows toasts.
    readonly property var screenInfo: {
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

    NotificationManager.Notifications {
        id: popups
        limit: 3
        showExpired: false
        showDismissed: false
        showAddedDuringInhibition: false
        showJobs: toasts.settings.jobsInNotifications
        sortMode: NotificationManager.Notifications.SortByDate
        sortOrder: Qt.DescendingOrder
        groupMode: NotificationManager.Notifications.GroupDisabled
        blacklistedDesktopEntries: toasts.settings.popupBlacklistedApplications
        blacklistedNotifyRcNames: toasts.settings.popupBlacklistedServices
        whitelistedDesktopEntries: toasts.clock.doNotDisturb ? toasts.settings.doNotDisturbPopupWhitelistedApplications : []
        whitelistedNotifyRcNames: toasts.clock.doNotDisturb ? toasts.settings.doNotDisturbPopupWhitelistedServices : []
        urgencies: {
            const dnd = toasts.clock.doNotDisturb;
            let urgencies = 0;
            if (!dnd || toasts.settings.criticalPopupsInDoNotDisturbMode) {
                urgencies |= NotificationManager.Notifications.CriticalUrgency;
            }
            if (!dnd) {
                urgencies |= NotificationManager.Notifications.NormalUrgency;
                if (toasts.settings.lowPriorityPopups) {
                    urgencies |= NotificationManager.Notifications.LowUrgency;
                }
            }
            return urgencies;
        }
    }

    function place(): void {
        const cards = [];
        for (let i = 0; i < windows.count; i++) {
            if (windows.objectAt(i)) {
                cards.push(windows.objectAt(i));
            }
        }
        // The newest sits in the corner and pushes older ones away from it.
        cards.sort((a, b) => b.created - a.created);
        let top = edgeMargin;
        for (const toast of cards) {
            toast.offset = top;
            top += toast.height + gap;
        }
    }

    CopyWindows {
        id: copies
        screenInfo: toasts.screenInfo
    }

    Instantiator {
        id: windows
        model: popups

        delegate: Window {
            id: toast

            required property var model
            required property int index
            readonly property int notificationId: model.notificationId
            readonly property real created: model.created ? model.created.getTime() : 0
            readonly property bool critical: model.urgency === NotificationManager.Notifications.CriticalUrgency
            property int offset: toasts.edgeMargin
            // When a toast above goes, the ones left glide up to their new
            // place. A toast still arriving is put straight where it belongs.
            Behavior on offset {
                enabled: toast.visible
                NumberAnimation {
                    duration: UI.Style.motionNormal
                    easing: UI.Style.easeOut
                }
            }
            // The compositor takes the new margin with the window's next
            // frame, and nothing else in the toast changes while it moves.
            onOffsetChanged: toast.update()
            readonly property int lift: Math.round(toasts.lift)
            onLiftChanged: toast.update()
            readonly property int railLift: Math.round(toasts.railLift)
            onRailLiftChanged: toast.update()

            readonly property int timeout: {
                // A copy still going stays up, as Windows' copy window does.
                if (critical || content.runningJob) {
                    return 0;
                }
                const own = model.timeout;
                return own === -1 || own === undefined || own === 0 && !model.resident ? toasts.defaultTimeout : own;
            }

            screen: toasts.screenInfo
            // DialogCopy.dc draws the copy window 520 wide; with fewer
            // details it is little more than a toast. Longer words on its
            // buttons widen it.
            width: content.runningJob ? Math.max(content.jobExpanded ? 520 : 400, content.leastWidth + 32) : 380
            height: content.implicitHeight + 28
            color: "transparent"
            flags: Qt.FramelessWindowHint | Qt.WindowStaysOnTopHint | Qt.WindowDoesNotAcceptFocus
                | (placement.wayland ? 0 : Qt.ToolTip)
            title: content.title
            // Shown once placed (see Component.onCompleted).
            visible: false
            onHeightChanged: Qt.callLater(toasts.place)

            OverlayPlacement {
                id: placement
                window: toast
                edges: (toasts.atBottom ? OverlayPlacement.Bottom : OverlayPlacement.Top) | OverlayPlacement.Right
                marginTop: toasts.atBottom ? 0 : toast.offset + (toasts.fromScreenEdge ? toasts.topBar : 0)
                marginBottom: toasts.atBottom ? toast.lift + toast.offset : 0
                fromScreenEdge: toasts.fromScreenEdge
                marginRight: toasts.edgeMargin + (toasts.fromScreenEdge ? toasts.rightBar + toast.railLift : 0)
                // Critical ones stay above full screen apps, as Windows'
                // alarms and calls do.
                layer: toast.critical ? OverlayPlacement.Overlay : OverlayPlacement.AboveWindows
                keyboard: OverlayPlacement.NoKeyboard
                scope: "wildos-toast"
            }

            UI.WindowFrame {
                window: toast
                radius: UI.Style.radius2xl
                shadowColor: UI.Style.shadowWindow
                // The compositor's shadow and blur stay where the window
                // is, so they go while the card is pulled away from it.
                shadow: toast.swipe === 0
                blur: toast.swipe === 0
            }

            // Toward the right edge, where it came in from.
            readonly property int outward: 1
            // How far the card has been pulled toward that edge.
            property real swipe: 0
            readonly property bool swiping: swipeDrag.active || swipeBack.running || swipeOut.running

            // As on Windows, a swiped toast goes to the notification list
            // rather than being deleted, the same as when its time is up.
            function dismissToList(): void {
                // Resident ones keep their buttons working from the list.
                if (toast.model.resident) {
                    toast.model.expired = true;
                } else {
                    popups.expire(popups.index(toast.index, 0));
                }
            }

            NumberAnimation {
                id: swipeBack
                target: toast
                property: "swipe"
                to: 0
                duration: UI.Style.motionNormal
                easing: UI.Style.easeOut
            }

            SequentialAnimation {
                id: swipeOut
                NumberAnimation {
                    target: toast
                    property: "swipe"
                    to: toast.width
                    duration: UI.Style.motionFast
                    easing: UI.Style.easeOut
                }
                // After the animation has let go of the toast, which expiring
                // it takes away.
                ScriptAction {
                    script: Qt.callLater(toast.dismissToList)
                }
            }

            Item {
                id: card
                width: toast.width
                height: toast.height
                x: toast.outward * toast.swipe
                // Fully gone by the time it is most of the way out.
                opacity: Math.max(0, 1 - toast.swipe / (toast.width * 0.8))

                Rectangle {
                    anchors.fill: parent
                    radius: UI.Style.radius2xl
                    color: UI.Style.glassPanel
                    border.width: 1
                    border.color: UI.Style.borderGlass
                }

                HoverHandler {
                    id: hover
                    onHoveredChanged: {
                        if (hovered) {
                            toast.model.read = true;
                        }
                    }
                }

                // Pointer or finger, as Windows' swipe to dismiss: the card
                // follows sideways and fades; let go past a third of the way,
                // or with a flick, it slides out, otherwise it springs back.
                // A press that never moves stays a click for whatever is
                // under it, and the buttons on the card keep working.
                DragHandler {
                    id: swipeDrag
                    target: null
                    enabled: !content.runningJob
                    yAxis.enabled: false
                    onActiveTranslationChanged: {
                        if (active) {
                            toast.swipe = Math.max(0, toast.outward * activeTranslation.x);
                        }
                    }
                    onActiveChanged: {
                        if (active) {
                            swipeBack.stop();
                            return;
                        }
                        const flick = toast.outward * centroid.velocity.x > 600 && toast.swipe > 12;
                        if (flick || toast.swipe > toast.width / 3) {
                            swipeOut.start();
                        } else {
                            swipeBack.start();
                        }
                    }
                }

                NotificationItem {
                    id: content
                    x: 16
                    y: 14
                    width: toast.width - 32
                    toast: true
                    cardHovered: hover.hovered
                    notification: toast.model
                    onDefaultActionInvoked: toasts.clock.invokeDefault(popups, popups.index(toast.index, 0), !!toast.model.resident)
                    onActionInvoked: name => toasts.clock.invokeAction(popups, popups.index(toast.index, 0), name, !!toast.model.resident)
                    onCloseRequested: toasts.clock.closeNotification(popups, popups.index(toast.index, 0))
                    onKillJobRequested: popups.killJob(popups.index(toast.index, 0))
                    onMinimiseRequested: copies.minimise(toast.model, content.jobSnapshot())
                    onLinkActivated: link => {
                        Qt.openUrlExternally(link);
                        toasts.clock.closeNotification(popups, popups.index(toast.index, 0));
                    }
                    // The list's own menu. The toast is too small to hold
                    // it, so it opens in a window of its own.
                    onMenuRequested: (x, y) => {
                        menu.entries = toasts.clock.notificationMenu(content.n);
                        menu.popup(content, x, y);
                    }
                }
            }

            UI.Menu {
                id: menu
                popupType: T.Popup.Window
                minimumWidth: 220
                maximumWidth: 320
            }

            // Waits while the pointer is on the card, so it does not vanish
            // while someone is reading it or reaching for a button; leaving
            // it starts the full time again, as on Windows. Its menu and a
            // swipe in progress hold it too.
            Timer {
                interval: toast.timeout
                running: toast.timeout > 0 && !hover.hovered && !menu.visible && !toast.swiping
                    && !toasts.clock.expanded && toast.visible
                onTriggered: toast.dismissToList()
            }

            Component.onCompleted: {
                // As Plasma does, remember apps seen sending notifications, so they
                // appear in Settings and their notifications are kept in the list.
                if (model.type === NotificationManager.Notifications.NotificationType
                        && model.desktopEntry && !model.notifyRcName) {
                    toasts.settings.registerKnownApplication(model.desktopEntry);
                    toasts.settings.save();
                }
                // This card times itself out, so the model must not as well.
                popups.stopTimeout(popups.index(index, 0));
                toasts.place();
                // The surface is set up by OverlayPlacement before the
                // window first shows. A new card slides in from the screen
                // edge into its place, fading in as it comes, the way a swipe
                // takes it out. It is the card that moves, inside its
                // window, so it travels the same way on every compositor.
                Qt.callLater(() => {
                    if (!UI.Style.reducedMotion) {
                        toast.swipe = toast.width;
                    }
                    toast.visible = Qt.binding(() => !toasts.clock.expanded);
                    swipeBack.start();
                });
            }
        }

        onObjectAdded: Qt.callLater(toasts.place)
        onObjectRemoved: (index, object) => {
            popups.startTimeout(object.notificationId);
            Qt.callLater(toasts.place);
        }
    }
}
