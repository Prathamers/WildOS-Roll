pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Window
import org.kde.notificationmanager as NotificationManager
import WildOS.UI as UI
import org.wildos.overlays

// File copies that were minimised. A pop-up has no taskbar button, so
// Minimise turns the copy's pop-up into an ordinary window, minimised from
// the start: it sits under the button of the app that is copying, as
// Explorer's copies do on Windows, comes back with a click there and can be
// minimised again. That button shows the progress already, which Plasma
// publishes for the app of every job. Questions (replace or skip) come from
// the app in windows of their own. When the copy ends the window goes, and
// Plasma brings the notification back as a pop-up saying how it went.
Item {
    id: copies

    required property var screenInfo

    // The minimised copies: job id to what their pop-up had gathered.
    property var minimised: ({})

    // `n` is the job's row, in any model.
    function minimise(n: var, snapshot: var): void {
        const list = Object.assign({}, minimised);
        list[n.notificationId] = snapshot;
        minimised = list;
        // Leaves the pop-ups, as its cross does.
        n.dismissed = true;
    }

    function forget(id: int): void {
        const list = Object.assign({}, minimised);
        delete list[id];
        minimised = list;
    }

    // An app's copies go under its button. The desktop's own, and those
    // from a program that doesn't say what it is, go under Files.
    function appIdFor(desktopEntry: string): string {
        const entry = desktopEntry.replace(/\.desktop$/, "");
        return entry.length === 0 || entry === "org.kde.plasmashell" ? "org.wildos.files" : entry;
    }

    // All of them, unlike the pop-ups, which keep to the newest three.
    NotificationManager.Notifications {
        id: jobs
        showNotifications: false
        showJobs: true
        showExpired: true
        showDismissed: true
        groupMode: NotificationManager.Notifications.GroupDisabled
    }

    Instantiator {
        model: jobs

        delegate: Loader {
            id: slot

            required property var model
            readonly property int jobId: model.notificationId
            readonly property bool running: model.jobState !== NotificationManager.Notifications.JobStateStopped
            readonly property var snapshot: copies.minimised[jobId]
            required property int index

            active: running && snapshot !== undefined
            onRunningChanged: {
                if (!running && snapshot !== undefined) {
                    copies.forget(jobId);
                }
            }

            sourceComponent: Window {
                id: window

                screen: copies.screenInfo
                // Fixed, so auto-arranged windows leave it alone.
                readonly property int cardWidth: Math.max(content.jobExpanded ? 520 : 400, content.leastWidth + 32)
                readonly property int cardHeight: content.implicitHeight + 28
                width: cardWidth
                height: cardHeight
                minimumWidth: cardWidth
                maximumWidth: cardWidth
                minimumHeight: cardHeight
                maximumHeight: cardHeight
                color: "transparent"
                flags: Qt.Window | Qt.FramelessWindowHint
                title: content.jobHeading
                visible: false

                // Closed from the taskbar, it does what its cross does.
                onClosing: copies.forget(slot.jobId)

                UI.WindowFrame {
                    window: window
                    radius: UI.Style.radius2xl
                    shadowColor: UI.Style.shadowWindow
                }

                Rectangle {
                    anchors.fill: parent
                    radius: UI.Style.radius2xl
                    color: UI.Style.glassPanel
                    border.width: 1
                    border.color: UI.Style.borderGlass
                }

                DragHandler {
                    target: null
                    onActiveChanged: {
                        if (active) {
                            window.startSystemMove();
                        }
                    }
                }

                NotificationItem {
                    id: content
                    x: 16
                    y: 14
                    width: window.cardWidth - 32
                    toast: true
                    notification: slot.model
                    onKillJobRequested: jobs.killJob(jobs.index(slot.index, 0))
                    onMinimiseRequested: window.showMinimized()
                    onHideRequested: copies.forget(slot.jobId)
                }

                Component.onCompleted: {
                    content.restoreJob(slot.snapshot);
                    // Once it has its size, which KWin places it by.
                    Qt.callLater(() => ShellWindow.showMinimised(window, copies.appIdFor(String(slot.model.desktopEntry || ""))));
                }
            }
        }
    }
}
