pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Layouts
import org.kde.kirigami as Kirigami
import org.kde.notificationmanager as NotificationManager
import WildOS.UI as UI
import "Formats.js" as Formats

// One notification as the design draws it: a 20 px icon, a 13 px semibold
// title with the time on the right, a 12 px body, and any actions as a row of
// buttons, the last one filled. Notifications asking for a decision (with
// actions, or critical) sit on the accent tint; the rest on a light fill.
// In a pop-up toast the window's glass is the card, so no fill is drawn, and
// the app's name sits over the title; in the list the group's heading names
// the app. A body longer than its few lines gets a chevron that opens it.
// The cross that dismisses it sits in the card's top right corner, as on
// Windows. A pop-up offers Dismiss and Open as its buttons, which is what
// people reach for; the app's own buttons wait in the list, except on
// critical ones (calls, alarms), whose own buttons are the point.
CardButton {
    id: item

    required property var notification
    // The model row goes away a moment before this item does.
    readonly property var n: notification ? notification : ({})
    property bool toast: false
    // The pointer is on the pop-up around it, whose margins are outside
    // this item, so its cross shows as soon as the pop-up is pointed at.
    property bool cardHovered: false
    property real now: Date.now()
    // Toasts draw a 24px icon (Overlays.dc), the list 20px (Flyouts.dc).
    readonly property int iconSize: toast ? 24 : 20

    readonly property bool isJob: n?.type === NotificationManager.Notifications.JobType
    // A copy still going is drawn by JobProgress (DialogCopy.dc); a finished
    // one is an ordinary notification again.
    readonly property bool runningJob: isJob && n?.jobState !== NotificationManager.Notifications.JobStateStopped
    readonly property var actionNames: n?.actionNames || []
    readonly property var actionLabels: n?.actionLabels || []
    readonly property bool tinted: actionNames.length > 0
        || n?.urgency === NotificationManager.Notifications.CriticalUrgency
    readonly property bool hasDefault: !!n?.hasDefaultAction
    // A pop-up names the app on a line of its own above the title.
    readonly property bool nameLine: toast && appName.length > 0 && appName !== title
    readonly property bool plainButtons: toast && !isJob
        && n?.urgency !== NotificationManager.Notifications.CriticalUrgency
    // A finished or failed copy closes like any other notification. One still
    // going can only be hidden from its pop-up, as Plasma's does: the copy
    // carries on in the list, and only Cancel stops it.
    readonly property bool canClose: runningJob ? toast : n?.closable !== false
    // The keyboard is on this notification or one of its buttons.
    readonly property bool keyboardInside: Nav.keyboard && Nav.current !== null
        && (Nav.current === item || Nav.current === closeButton || Nav.current === minimiseButton || Nav.current === cancelJob
            || Nav.current === expandButton || Nav.current.parent === actionsGrid)
    readonly property var iconSource: n?.image || n?.iconName || n?.applicationIconName || ""
    // A notification about one picture (Capture's "Screenshot copied")
    // shows it, as Windows does.
    readonly property string picture: {
        const urls = n?.urls || [];
        if (urls.length !== 1) {
            return "";
        }
        const url = String(urls[0]);
        return /^file:.*\.(png|jpe?g|webp|gif|bmp)$/i.test(url) ? url : "";
    }
    readonly property string appName: String(n?.applicationName || "")
    readonly property string title: {
        const summary = String(n?.summary || "").trim();
        return summary.length > 0 ? summary : appName;
    }
    // A copy still going: its heading, the narrowest it can be, and what it
    // has gathered so far, to carry over to its own window.
    readonly property string jobHeading: jobProgress.item?.heading ?? ""
    readonly property real leastWidth: jobProgress.item?.leastWidth ?? 0
    readonly property bool jobExpanded: jobProgress.item?.expanded ?? false

    function jobSnapshot(): var {
        return jobProgress.item ? jobProgress.item.snapshot() : ({});
    }

    function restoreJob(was: var): void {
        if (jobProgress.item) {
            jobProgress.item.restore(was);
        }
    }

    // The whole body instead of its first few lines.
    property bool expanded: false

    // Every button in the item, in reading order, for keyboard focus.
    function stops(): var {
        if (runningJob) {
            const stops = jobProgress.item ? jobProgress.item.stops() : [];
            return canClose ? stops.concat([minimiseButton, closeButton]) : stops;
        }
        const list = [];
        if (opensSomething) {
            list.push(item);
        }
        if (expandButton.visible) {
            list.push(expandButton);
        }
        for (let i = 0; i < actionRepeater.count; i++) {
            list.push(actionRepeater.itemAt(i));
        }
        if (dismissAction.visible) {
            list.push(dismissAction);
        }
        if (openAction.visible) {
            list.push(openAction);
        }
        if (cancelJob.visible) {
            list.push(cancelJob);
        }
        if (canClose) {
            list.push(closeButton);
        }
        return list.filter(b => b !== null);
    }

    signal defaultActionInvoked()
    signal actionInvoked(string name)
    signal closeRequested()
    signal killJobRequested()
    signal minimiseRequested()
    // The cross on a copy still going.
    signal hideRequested()
    signal linkActivated(string link)
    // A right click, or the Menu key, at this point on the item.
    signal menuRequested(real x, real y)

    function requestMenu(): void {
        menuRequested(width / 2, height / 2);
    }

    implicitHeight: (runningJob ? jobProgress.implicitHeight : content.implicitHeight) + (toast ? 0 : 28)
    radius: Metrics.itemRadius
    // Without an action of its own, a click opens the app that sent it.
    readonly property bool opensSomething: hasDefault || String(n?.desktopEntry || "").length > 0
    clickable: opensSomething && !runningJob
    baseColor: toast ? "transparent" : tinted ? UI.Style.accentSoft : UI.Style.surfaceControl
    hoverColor: toast ? UI.Style.tone(0.04) : tinted ? UI.Style.fillSelected(0.16, 0.13) : UI.Style.surfaceHover
    accessibleName: (appName.length > 0 && appName !== title ? appName + ". " : "") + title + ". " + body.text.replace(/<[^>]*>/g, "")
    onClicked: defaultActionInvoked()

    function ago(time: var): string {
        if (!time) {
            return "";
        }
        const minutes = Math.floor((now - time.getTime()) / 60000);
        if (minutes < 1) {
            return qsTr("now");
        }
        if (minutes < 60) {
            return qsTr("%1 min").arg(minutes);
        }
        const hours = Math.floor(minutes / 60);
        if (hours < 24) {
            return qsTr("%1 hr").arg(hours);
        }
        return hours < 48 ? qsTr("Yesterday") : Formats.shortDate(time);
    }

    Rectangle {
        anchors.fill: parent
        visible: item.tinted && !item.toast
        radius: Metrics.itemRadius
        color: "transparent"
        border.width: 1
        border.color: UI.Style.accentBorder
    }

    HoverHandler {
        id: hover
    }

    TapHandler {
        acceptedButtons: Qt.RightButton
        onTapped: eventPoint => item.menuRequested(eventPoint.position.x, eventPoint.position.y)
    }

    function close(): void {
        if (runningJob) {
            n.dismissed = true;
            hideRequested();
        } else {
            closeRequested();
        }
    }

    // On the card's first line, in its top right corner, while the pointer
    // or the keyboard is on the card. A copy's pop-up has it in its title
    // bar, always there, beside Minimise.
    CardButton {
        id: closeButton
        visible: item.canClose && (item.runningJob || hover.hovered || item.cardHovered || item.keyboardInside)
        x: item.width - width - (item.toast ? 0 : 14)
        y: item.toast ? (item.runningJob ? 6 : 0) : 15
        z: 1
        width: 20
        height: 16
        fillWidth: 22
        fillHeight: 22
        radius: 6
        accessibleName: qsTr("Dismiss %1").arg(item.title)
        onClicked: item.close()

        UI.Glyph {
            anchors.centerIn: parent
            width: 12
            height: 12
            path: "M6 6l12 12M18 6L6 18"
            strokeWidth: 2.4
            color: UI.Style.inkMuted
        }

        // A finger-sized target around the small cross.
        MouseArea {
            anchors.centerIn: parent
            width: item.runningJob ? 32 : 44
            height: 44
            onClicked: item.close()
        }
    }

    CardButton {
        id: minimiseButton
        visible: item.runningJob && item.toast
        x: closeButton.x - width - 12
        y: closeButton.y
        z: 1
        width: 20
        height: 16
        fillWidth: 22
        fillHeight: 22
        radius: 6
        accessibleName: qsTr("Minimise")
        onClicked: item.minimiseRequested()

        UI.Glyph {
            anchors.centerIn: parent
            width: 12
            height: 12
            path: "M5 12h14"
            strokeWidth: 2.4
            color: UI.Style.inkMuted
        }

        // Finger sized too, but stopping halfway to the cross.
        MouseArea {
            anchors.verticalCenter: parent.verticalCenter
            x: -18
            width: 44
            height: 44
            onClicked: item.minimiseRequested()
        }
    }

    Loader {
        id: jobProgress
        x: item.toast ? 0 : 14
        y: item.toast ? 0 : 14
        width: parent.width - (item.toast ? 0 : 28)
        active: item.runningJob
        visible: active
        sourceComponent: JobProgress {
            n: item.n
            toast: item.toast
            titleRoom: 60
            onKillRequested: item.killJobRequested()
        }
    }

    ColumnLayout {
        id: content
        x: item.toast ? 0 : 14
        y: item.toast ? 0 : 14
        width: parent.width - (item.toast ? 0 : 28)
        visible: !item.runningJob
        spacing: 10

        RowLayout {
            Layout.fillWidth: true
            spacing: 12

            Kirigami.Icon {
                Layout.preferredWidth: item.iconSize
                Layout.preferredHeight: item.iconSize
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: item.toast ? 0 : 1
                visible: item.iconSource !== ""
                source: item.iconSource
                roundToIconSize: false
            }

            UI.Glyph {
                Layout.preferredWidth: item.iconSize
                Layout.preferredHeight: item.iconSize
                Layout.alignment: Qt.AlignTop
                Layout.topMargin: item.toast ? 0 : 1
                visible: item.iconSource === ""
                path: "M6 16V11a6 6 0 0 1 12 0v5l1.5 2h-15zM10 20.5a2 2 0 0 0 4 0"
                color: UI.Style.iconInk
            }

            ColumnLayout {
                Layout.fillWidth: true
                spacing: 3

                UI.Label {
                    Layout.fillWidth: true
                    visible: item.nameLine
                    text: item.appName
                    size: 11
                    color: UI.Style.inkMuted
                }

                RowLayout {
                    Layout.fillWidth: true
                    spacing: 8

                    UI.Label {
                        Layout.fillWidth: true
                        text: item.title
                        font.weight: UI.Style.weightSemiBold
                    }

                    CardButton {
                        id: expandButton
                        visible: body.visible && (body.truncated || item.expanded)
                        Layout.preferredWidth: 20
                        Layout.preferredHeight: 16
                        fillWidth: 22
                        fillHeight: 22
                        radius: 6
                        accessibleName: item.expanded ? qsTr("Show less") : qsTr("Show more")
                        onClicked: item.expanded = !item.expanded

                        UI.Icon {
                            anchors.centerIn: parent
                            name: item.expanded ? "chevron-up" : "chevron-down"
                            size: 12
                            strokeWidth: 2.4
                            color: UI.Style.inkMuted
                        }

                        // A finger-sized target around the small chevron.
                        MouseArea {
                            anchors.centerIn: parent
                            width: parent.width
                            height: 44
                            onClicked: expandButton.activate()
                        }
                    }

                    // The cross covers the time while the pointer is on the
                    // card; the time keeps its room so nothing shifts.
                    UI.Label {
                        opacity: closeButton.visible && !item.nameLine ? 0 : 1
                        text: item.isJob ? (item.n?.percentage || 0) + "%" : item.ago(item.n?.updated || item.n?.created)
                        size: 11
                        color: UI.Style.inkMuted
                    }

                }

                UI.Label {
                    id: body
                    Layout.fillWidth: true
                    // A long body opens in place with the expand button.
                    tipWhenTruncated: false
                    visible: text.length > 0
                    text: item.n?.body || ""
                    color: UI.Style.inkStatus
                    size: 12
                    // The design sets this body at 1.45 line height (17 px lines) and
                    // the others at the font's natural spacing.
                    lineHeightMode: item.tinted ? Text.FixedHeight : Text.ProportionalHeight
                    lineHeight: item.tinted ? 17 : 1
                    wrapMode: Text.Wrap
                    maximumLineCount: item.expanded ? (item.toast ? 15 : 30) : item.toast ? 3 : 4
                    elide: Text.ElideRight
                    textFormat: Text.StyledText
                    linkColor: UI.Style.accentText
                    onLinkActivated: link => item.linkActivated(link)
                }

                Kirigami.ShadowedImage {
                    id: thumbnail
                    Layout.fillWidth: true
                    Layout.topMargin: 6
                    // A screen's shape whatever the picture's, filled and
                    // cropped, as Windows draws a notification's picture.
                    Layout.preferredHeight: Math.round(width * 0.5625)
                    visible: item.picture !== "" && status === Image.Ready
                    radius: 6
                    source: item.picture
                    sourceSize.width: 640
                    fillMode: Image.PreserveAspectCrop
                    asynchronous: true
                }

                // Copying or downloading: how far along it is.
                Item {
                    Layout.fillWidth: true
                    Layout.topMargin: 6
                    Layout.preferredHeight: 4
                    visible: item.isJob

                    Rectangle {
                        anchors.fill: parent
                        radius: 2
                        color: UI.Style.surfaceTrack
                    }

                    Rectangle {
                        width: parent.width * Math.min(100, item.n?.percentage || 0) / 100
                        height: parent.height
                        radius: 2
                        color: UI.Style.accent
                    }
                }
            }
        }

        GridLayout {
            id: actionsGrid
            Layout.fillWidth: true
            Layout.leftMargin: item.iconSize + 12
            Layout.topMargin: -6
            Layout.bottomMargin: -6
            readonly property int buttons: actionRepeater.count + (cancelJob.visible ? 1 : 0)
                + (dismissAction.visible ? 1 : 0) + (openAction.visible ? 1 : 0)
            visible: buttons > 0
            columns: Math.max(1, Math.min(buttons, 2))
            columnSpacing: 8
            rowSpacing: -4

            Repeater {
                id: actionRepeater
                model: item.plainButtons ? 0 : item.actionLabels.length

                CardAction {
                    required property int index
                    Layout.fillWidth: true
                    Layout.preferredWidth: 1
                    text: item.actionLabels[index] || ""
                    primary: index === item.actionLabels.length - 1 && item.actionLabels.length > 1
                    onClicked: item.actionInvoked(item.actionNames[index])
                }
            }

            CardAction {
                id: dismissAction
                visible: item.plainButtons && item.n?.closable !== false
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                text: qsTr("Dismiss")
                onClicked: item.closeRequested()
            }

            CardAction {
                id: openAction
                visible: item.plainButtons && item.opensSomething
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                text: qsTr("Open")
                primary: true
                onClicked: item.defaultActionInvoked()
            }

            CardAction {
                id: cancelJob
                visible: item.isJob && !!item.n?.killable
                    && item.n?.jobState !== NotificationManager.Notifications.JobStateStopped
                Layout.fillWidth: true
                Layout.preferredWidth: 1
                text: qsTr("Cancel")
                onClicked: item.killJobRequested()
            }
        }
    }
}
