import QtQuick
import QtQuick.Layouts
import WildOS.Settings
import WildOS.UI as UI

// Updates, laid out as Updates.dc.html: the status card, how updates are
// installed, what was installed recently and the way to app updates. System
// updates go through PackageKit, the service the Store uses, so both always
// agree on what is waiting; the automatic ones are apt's unattended
// upgrades, set through a small polkit helper.
PageScroll {
    id: page

    property bool showAll: false
    property string policyError
    property date now: new Date()
    // The restart picked in the Wild OS restart prompt (wildos-dialogs), read
    // again each time the clock above ticks.
    readonly property string restartAt: page.now, System.config("wildos-restartrc", "Restart", "Label", "")
    readonly property string restartPrompt: "/usr/libexec/wildos/wildos-dialogs"

    Timer {
        interval: 30000
        running: true
        repeat: true
        onTriggered: page.now = new Date()
    }

    Component.onCompleted: {
        System.refreshUpdatePolicy();
        Updates.refreshApps();
        takeRequest();
    }

    // Install on the taskbar's Updates icon opens this page with
    // Navigator.request "install". Settings may have only just started and
    // still be reading the list, so the install waits for it; when the list
    // turns out empty there is nothing to do.
    property bool installWanted: false

    function takeRequest() {
        if (Navigator.request !== "install") {
            return;
        }
        Navigator.request = "";
        installWanted = true;
        installIfWanted();
    }

    function installIfWanted() {
        if (!installWanted) {
            return;
        }
        if (Updates.state === "available" || (Updates.state === "error" && Updates.count > 0)) {
            installWanted = false;
            Updates.install();
        } else if (Updates.state !== "checking" && Updates.state !== "idle") {
            installWanted = false;
        }
    }

    Connections {
        target: Navigator
        function onRequestChanged() {
            page.takeRequest();
        }
    }

    Connections {
        target: Updates
        function onStateChanged() {
            page.installIfWanted();
        }
    }

    Connections {
        target: System
        function onUpdatePolicyFailed(reason) {
            page.policyError = reason;
            autoToggle.checked = Qt.binding(() => page.policy.auto === true);
            installToggle.checked = Qt.binding(() => page.policy.autoInstall === true);
        }
        function onUpdatePolicyChanged() {
            page.policyError = "";
        }
    }

    readonly property bool working: Updates.state === "checking" || Updates.state === "installing"
    readonly property var policy: System.updatePolicy
    // Paused in Settings, until a date; a pause that has run out is over
    // without anyone doing anything.
    readonly property bool paused: page.now, page.policy.paused === true && Format.isValid(page.policy.pausedUntil) && page.policy.pausedUntil > page.now
    readonly property string resumeDay: paused ? Format.longDate(page.policy.pausedUntil) : ""
    readonly property bool scheduleAvailable: page.policy.scheduleAvailable === true
    readonly property int activeStart: typeof page.policy.activeStart === "number" ? page.policy.activeStart : 8
    readonly property int activeEnd: typeof page.policy.activeEnd === "number" ? page.policy.activeEnd : 17

    // How the last automatic install went, so nobody has to guess whether
    // it happens at all.
    function lastInstallText() {
        if (!Format.isValid(policy.lastInstall)) {
            return "";
        }
        const when = Format.ago(policy.lastInstall);
        switch (policy.lastInstallResult) {
        case "installed": return " " + qsTr("Last ran %1 and installed updates.").arg(when);
        case "nothing": return " " + qsTr("Last ran %1 and found nothing new.").arg(when);
        case "failed": return " " + qsTr("Last tried %1, but the updates could not be installed. It will try again.").arg(when);
        case "offline":
        case "battery":
        case "metered": return " " + qsTr("Last tried %1, but the PC was offline, on battery or on a metered connection.").arg(when);
        }
        return "";
    }

    function hourText(hour) {
        return Format.time(new Date(2000, 0, 1, hour, 0));
    }

    // Windows allows at most 18 hours of active hours.
    function hourSpan(start, end) {
        return (end - start + 24) % 24;
    }
    // "Wild OS 0.1 Beta 2, build 1024.": the build is what changes from day
    // to day, so it is shown with the version.
    readonly property string version: {
        const name = System.osName + (System.osVersion.length > 0 ? " " + System.osVersion : "");
        return Updates.installedBuild > 0 ? qsTr("%1, build %2.").arg(name).arg(Updates.installedBuild) : name + ".";
    }
    readonly property string lastChecked: {
        page.now;
        // PackageKit may not have refreshed yet when apt was refreshed some
        // other way; the status tool reads apt's own timestamps.
        const fromApt = parseInt(Protection.status.updates_checked || "0");
        const when = Format.isValid(Updates.lastChecked) ? Format.ago(Updates.lastChecked)
            : fromApt > 0 ? Format.ago(new Date(fromApt * 1000)) : "";
        return when.length > 0 ? qsTr("Last checked %1.").arg(when) : "";
    }

    // Updates are shown by what they are to a person, never by package:
    // apps by their own names, everything else by the part of the system it
    // belongs to, as Windows Update words its entries.
    readonly property var groupNames: ({
        "wildos": "Wild OS", "core": qsTr("Core system"), "browser": qsTr("Web browser"), "desktop": qsTr("Desktop and graphics"),
        "library": qsTr("System libraries"), "other": qsTr("System tools")
    })

    function groupTitle(group, security) {
        switch (group) {
        case "wildos": return qsTr("Wild OS update");
        case "core": return security ? qsTr("Core system security fixes") : qsTr("Core system updates");
        case "browser": return security ? qsTr("Security fixes for the browser") : qsTr("Browser update");
        case "desktop": return security ? qsTr("Desktop security fixes") : qsTr("Desktop updates");
        case "library": return security ? qsTr("Security fixes for system libraries") : qsTr("System library updates");
        default: return security ? qsTr("Security fixes for system tools") : qsTr("System tool updates");
        }
    }

    // Packages gathered into the groups a person reads, security first.
    function gather(packages, security) {
        const groups = [];
        const byKey = {};
        packages.forEach((name, i) => {
            const d = Updates.describe(name);
            const key = d.group === "app" ? "app:" + d.title : d.group;
            let g = byKey[key];
            if (!g) {
                g = { group: d.group, app: d.title, count: 0, security: false };
                byKey[key] = g;
                groups.push(g);
            }
            g.count += 1;
            g.security = g.security || (security ? security[i] === true : false);
        });
        return groups.sort((a, b) => (b.security ? 1 : 0) - (a.security ? 1 : 0));
    }

    function label(g) {
        return g.group === "app" ? g.app : groupNames[g.group];
    }

    function listOf(names) {
        if (names.length <= 1) {
            return names.join("");
        }
        const shown = names.slice(0, 3);
        const more = names.length - shown.length;
        return more > 0 ? qsTr("%1 and %2 more").arg(shown.join(", ")).arg(more) : qsTr("%1 and %2").arg(shown.slice(0, -1).join(", ")).arg(shown[shown.length - 1]);
    }

    // Flatpak apps install with the system's updates, each by its own name.
    readonly property var pending: gather(Updates.updates.map(u => u.name), Updates.updates.map(u => u.security))
        .concat(Updates.apps.map(a => ({ group: "app", app: a.name, count: 1, security: false })))

    // A Flatpak app by its name, with its version where the record has it.
    function appText(a) {
        const name = a.name && a.name.length > 0 ? a.name : a.id;
        return a.version && a.version.length > 0 ? qsTr("%1 %2").arg(name).arg(a.version) : name;
    }

    function historyTitle(entry) {
        if (entry.kind === "apps") {
            return entry.apps.length === 1 ? qsTr("Update to %1").arg(entry.apps[0].name || entry.apps[0].id)
                : qsTr("%1 app updates").arg(entry.apps.length);
        }
        const groups = gather(entry.packages);
        const apps = entry.apps ? entry.apps.map(a => a.name || a.id) : groups.filter(g => g.group === "app").map(g => g.app);
        if (entry.kind === "update") {
            if (!entry.succeeded) {
                return qsTr("Updates that did not finish");
            }
            if (groups.some(g => g.group === "wildos")) {
                return entry.build > 0 ? qsTr("Wild OS build %1").arg(entry.build) : qsTr("Wild OS update");
            }
            if (groups.length === 1) {
                return groups[0].group === "app" ? qsTr("Update to %1").arg(groups[0].app) : groupTitle(groups[0].group, false);
            }
            return entry.packages.length === 1 ? qsTr("1 update") : qsTr("%1 updates").arg(entry.packages.length);
        }
        if (!entry.succeeded) {
            return entry.kind === "install" ? qsTr("An install that did not finish") : qsTr("A removal that did not finish");
        }
        const what = apps.length > 0 ? listOf(apps)
            : entry.packages.length === 1 ? qsTr("1 system part") : qsTr("%1 system parts").arg(entry.packages.length);
        return entry.kind === "install" ? qsTr("Installed %1").arg(what) : qsTr("Removed %1").arg(what);
    }

    function historyDetail(entry) {
        page.now;
        const when = Format.dayText(entry.when);
        const removed = entry.kind === "remove";
        const prefix = when.length > 0 ? (removed ? qsTr("Removed %1").arg(when) : qsTr("Installed %1").arg(when))
            : (removed ? qsTr("Removed") : qsTr("Installed"));
        if (entry.apps) {
            return entry.kind === "apps" || entry.apps.some(a => a.version && a.version.length > 0)
                ? qsTr("%1: %2").arg(prefix).arg(listOf(entry.apps.map(appText))) : prefix;
        }
        const groups = gather(entry.packages);
        return groups.length > 1 ? qsTr("%1: %2").arg(prefix).arg(listOf(groups.map(label))) : prefix;
    }

    // What the waiting Wild OS build brings, from the update site's notes:
    // every build since the one installed, or just the waiting one when the
    // installed build is not known. Empty when the notes could not be
    // fetched, and the page reads as it did before there were notes.
    readonly property var pendingNotes: Updates.notes, Updates.pendingBuild > 0
        ? Updates.notesBetween(Updates.installedBuild > 0 ? Updates.installedBuild : Updates.pendingBuild - 1, Updates.pendingBuild) : []
    readonly property string pendingSummary: Updates.notes, Updates.pendingBuild > 0
        ? Updates.summary(Updates.installedBuild > 0 ? Updates.installedBuild : Updates.pendingBuild - 1, Updates.pendingBuild) : ""
    readonly property int newestRelease: Updates.history.findIndex(e => e.kind === "update" && e.succeeded && e.packages.some(n => n.startsWith("wildos")))

    function sentence(text) {
        return text.length > 0 ? text.charAt(0).toUpperCase() + text.slice(1) + "." : "";
    }

    StatusCard {
        id: statusBanner
        flat: true
        iconCircle: 56
        iconSize: 28
        // A list read before the first check is empty, which is not the same
        // as up to date.
        readonly property bool unchecked: Updates.state === "uptodate" && page.lastChecked.length === 0
        readonly property bool working: Updates.state === "checking" || Updates.state === "installing"
        readonly property bool restartWaiting: Updates.restartNeeded && !working && Updates.state !== "error"
        readonly property bool done: !restartWaiting && ((Updates.state === "uptodate" && !unchecked) || Updates.state === "installed")
        iconStroke: done ? 2.6 : 2.2
        // The taskbar's Orbit ring while checking or installing, closing
        // into a tick when it is done. Opened on an update that finished
        // earlier, the tick is already there.
        property bool ranHere: false
        onWorkingChanged: if (working) ranHere = true
        customIcon: !showPaused && (working || done) ? orbitIcon : null

        Component {
            id: orbitIcon
            UI.UpdateOrbit {
                width: 30
                height: 30
                color: statusBanner.iconColor
                stage: statusBanner.done ? "done"
                    : Updates.state === "installing" ? (Updates.waiting ? "download" : Updates.stage)
                    : "checking"
                stageProgress: Updates.state === "installing" ? Updates.stageProgress / 100 : -1
                running: !Updates.waiting
                settled: statusBanner.done && !statusBanner.ranHere
            }
        }
        readonly property bool showPaused: page.paused && !working
        tone: showPaused ? "accent" : done ? "success"
            : restartWaiting || Updates.state === "error" || (Updates.state === "available" && Updates.securityCount > 0) ? "warning"
            : "accent"
        iconName: showPaused ? "update"
                : Updates.state === "error" ? "warning"
                : done ? "checkmark"
                : restartWaiting ? "restart"
                : "update"
        title: {
            if (showPaused) {
                return qsTr("Updates are paused");
            }
            switch (Updates.state) {
            case "checking": return qsTr("Checking for updates");
            case "installing": return qsTr("Installing updates");
            case "available":
                return Updates.securityCount > 0
                    ? (Updates.securityCount === 1 ? qsTr("1 security fix is ready to install") : qsTr("%1 security fixes are ready to install").arg(Updates.securityCount))
                    : (Updates.count === 1 ? qsTr("1 update is ready to install") : qsTr("%1 updates are ready to install").arg(Updates.count));
            case "installed": return Updates.restartNeeded ? qsTr("Restart to finish updating") : qsTr("Updates installed");
            case "uptodate": return unchecked ? qsTr("Not checked for updates yet") : qsTr("You're up to date");
            case "error": return Updates.count > 0 && !Updates.checkFailed ? qsTr("The updates were not installed") : qsTr("Wild OS could not check for updates");
            default: return Updates.available ? qsTr("Updates") : qsTr("Updates are not available");
            }
        }
        description: {
            if (showPaused) {
                return qsTr("Updates will resume on %1.").arg(page.resumeDay);
            }
            switch (Updates.state) {
            case "checking":
                if (Updates.clockWaiting)
                    return (Updates.clockBehind.length > 0 ? qsTr("The clock on this computer is at least %1 behind.").arg(Updates.clockBehind) + " " : "")
                        + qsTr("Wild OS is setting it through Tor, which can take a few minutes after start-up, and checks again as soon as it has.");
                return Updates.waiting ? qsTr("Waiting for another install to finish first, such as the automatic security updates.")
                                       : qsTr("This can take a minute on a slow connection.");
            case "installing":
                if (Updates.waiting)
                    return qsTr("Waiting for another install to finish first, such as the automatic security updates. Your updates start straight after.");
                return (Updates.progress > 0 ? qsTr("%1% done.").arg(Updates.progress) : qsTr("Getting ready."))
                    + (Updates.detail.length > 0 ? " " + qsTr("Now: %1.").arg(Updates.detail) : "");
            case "available":
                return (Updates.securityCount > 0 ? qsTr("Install them now to stay protected.") + " " : "") + page.version + " " + page.lastChecked;
            case "installed":
                return Updates.restartNeeded
                    ? (page.restartAt.length > 0 ? qsTr("Wild OS will restart %1, as you chose.").arg(page.restartAt.charAt(0).toLowerCase() + page.restartAt.slice(1)) : qsTr("Some updates only take effect after a restart."))
                    : page.version + " " + page.lastChecked;
            case "error": return Updates.error;
            case "uptodate": return unchecked ? page.version + " " + qsTr("Check now to see what's new.") : page.version + " " + page.lastChecked;
            default:
                return Updates.available ? page.version + " " + page.lastChecked : qsTr("The update service is not installed on this computer.");
            }
        }

        UI.Button {
            visible: Updates.restartNeeded && !page.busy
            text: qsTr("Restart now")
            kind: "primary"
            onClicked: Updates.restart()
        }

        UI.Button {
            visible: statusBanner.showPaused
            enabled: page.scheduleAvailable
            text: qsTr("Resume updates")
            kind: "primary"
            onClicked: System.setUpdateSchedule(["resume"])
        }

        UI.Button {
            visible: Updates.state === "available" && !statusBanner.showPaused
            text: qsTr("Install now")
            kind: !Updates.restartNeeded ? "primary" : "secondary"
            onClicked: Updates.install()
        }

        // Stays beside Install now, so a list found a while ago can be
        // brought up to date before installing it.
        UI.Button {
            visible: Updates.state !== "installing" && !statusBanner.showPaused && !moreButton.visible
            enabled: Updates.available && !page.busy
            text: Updates.state === "checking" ? (Updates.clockWaiting ? qsTr("Waiting for the clock") : qsTr("Checking"))
                : Updates.state === "error" && Updates.checkFailed ? qsTr("Try again")
                : Updates.state === "available" || (Updates.state === "uptodate" && page.lastChecked.length > 0) ? qsTr("Check again")
                : qsTr("Check now")
            onClicked: Updates.check()
        }

        UI.Button {
            visible: Updates.state === "error" && Updates.clockProblem && Pages.exists("datetime")
            text: qsTr("Date and time")
            onClicked: Navigator.open("datetime")
        }

        // With a restart waiting there are four things to do here, too many
        // for one row in most languages. The rest wait in this menu.
        UI.IconButton {
            id: moreButton
            visible: Updates.restartNeeded && !page.busy
            iconName: "more"
            tip: qsTr("Options for %1").arg(qsTr("Updates"))
            onClicked: {
                const entries = [{ text: qsTr("Update and shut down"), icon: "power", run: () => Updates.shutDown() }];
                if (System.hasProgram(page.restartPrompt)) {
                    entries.push({
                        text: page.restartAt.length > 0 ? qsTr("Change time") : qsTr("Schedule restart"),
                        icon: "clock",
                        run: () => System.launch(page.restartPrompt, ["restart"])
                    });
                }
                if (!statusBanner.showPaused) {
                    entries.push({ text: qsTr("Check again"), icon: "refresh", enabled: Updates.available, run: () => Updates.check() });
                }
                moreMenu.entries = entries;
                moreMenu.popup(moreButton, 0, moreButton.height + 4);
            }
        }
    }

    UI.Menu {
        id: moreMenu
    }

    // PackageKit's error and apt's lines, for anyone helping to fix a check
    // that failed; the card above says why in plain words.
    UI.LinkButton {
        id: copyDetails
        property bool copied: false
        Layout.leftMargin: -4
        Layout.topMargin: -8
        visible: Updates.state === "error" && Updates.errorDetails.length > 0
        text: copied ? qsTr("Technical details copied") : qsTr("Copy technical details")
        onVisibleChanged: copied = false
        onClicked: {
            detailsClipboard.text = Updates.errorDetails;
            detailsClipboard.selectAll();
            detailsClipboard.copy();
            copied = true;
        }
    }

    TextEdit {
        id: detailsClipboard
        visible: false
    }

    UI.ProgressBar {
        Layout.fillWidth: true
        visible: Updates.state === "installing"
        barHeight: 8
        value: Updates.progress / 100
        indeterminate: Updates.progress <= 0
    }

    StatusCard {
        visible: Updates.skippedSources.length > 0 && Updates.state !== "checking" && Updates.state !== "error"
        iconName: "warning"
        warning: true
        title: qsTr("Not every software source could be checked")
        description: Updates.skippedSources
    }

    StatusCard {
        visible: Updates.keptBack.length > 0 && Updates.state !== "checking" && Updates.state !== "installing"
        iconName: "warning"
        warning: true
        title: qsTr("Some updates were kept back")
        description: Updates.keptBack
    }

    ColumnLayout {
        Layout.fillWidth: true
        visible: page.pending.length > 0
        spacing: 10

        SectionTitle {
            text: qsTr("Ready to install")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                Repeater {
                    model: page.showAll ? page.pending : page.pending.slice(0, 6)

                    UI.SettingRow {
                        id: pendingRow
                        required property var modelData
                        readonly property bool wildos: modelData.group === "wildos"
                        // A Wild OS package left over from an older build (one an
                        // update could not install) is not a new build to name.
                        title: wildos && Updates.pendingBuild > Updates.installedBuild ? qsTr("Wild OS build %1").arg(Updates.pendingBuild)
                            : modelData.group === "app" ? modelData.app : page.groupTitle(modelData.group, modelData.security)
                        description: wildos && page.pendingSummary.length > 0 ? page.sentence(page.pendingSummary)
                            : modelData.group === "app" ? qsTr("App update") : (modelData.count === 1 ? qsTr("1 update") : qsTr("%1 updates").arg(modelData.count))
                        status: modelData.security ? qsTr("Security fix") : ""
                        below: BuildNotes {
                            width: parent ? parent.width : 0
                            visible: pendingRow.wildos && page.pendingNotes.length > 0
                            builds: page.pendingNotes
                            limit: 5
                        }
                    }
                }

                UI.SettingRow {
                    visible: !page.showAll && page.pending.length > 6
                    title: qsTr("Show all %1 groups of updates").arg(page.pending.length)
                    chevron: true
                    onClicked: page.showAll = true
                }
            }
        }
    }

    UI.Card {
        Layout.fillWidth: true

        Column {
            width: parent.width

            // Windows' Pause updates: nothing checks, downloads or installs
            // until the date, then updates carry on by themselves.
            UI.SettingRow {
                title: qsTr("Pause updates")
                description: page.paused ? qsTr("Paused until %1").arg(page.resumeDay)
                    : qsTr("Stop checking for and installing updates for a while")
                enabled: page.scheduleAvailable

                UI.ComboBox {
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.name: qsTr("Pause updates")
                    model: [1, 2, 3, 4, 5].map(n => ({ value: n, text: Format.count(n, qsTr("Pause for 1 week"), qsTr("Pause for %n weeks", "", n)) }))
                    readonly property int weeksLeft: page.paused ? Math.round((page.policy.pausedUntil - page.now) / (7 * 86400000)) : 1
                    currentIndex: Math.max(0, Math.min(4, weeksLeft - 1))
                    onActivated: index => System.setUpdateSchedule(["pause", String(model[index].value)])
                }
            }

            UI.SettingRow {
                title: qsTr("Install updates automatically")
                description: page.policy.autoInstall === true ? qsTr("Wild OS checks for updates every few hours and installs them in the background, at any time of day. Only the restart waits for you.") + page.lastInstallText()
                    : qsTr("Wild OS finds updates and waits for you to install them.")
                enabled: page.policy.available === true
                status: page.policy.autoInstall === true ? qsTr("On") : qsTr("Off")

                UI.Toggle {
                    id: installToggle
                    anchors.verticalCenter: parent.verticalCenter
                    checked: page.policy.autoInstall === true
                    Accessible.name: qsTr("Install updates automatically")
                    onToggled: System.setUpdatePolicy("install", checked ? "auto" : "manual")
                }
            }

            UI.SettingRow {
                title: qsTr("Install security updates automatically")
                description: page.policyError.length > 0 ? page.policyError
                    : page.policy.available === false ? qsTr("The automatic updates service is not installed on this computer.")
                    : qsTr("Small fixes install quietly in the background.")
                enabled: page.policy.available === true
                status: (page.policy.auto === true) ? qsTr("On") : qsTr("Off")

                UI.Toggle {
                    id: autoToggle
                    anchors.verticalCenter: parent.verticalCenter
                    checked: page.policy.auto === true
                    Accessible.name: qsTr("Install security updates automatically")
                    onToggled: System.setUpdatePolicy("auto", checked ? "on" : "off")
                }
            }

            UI.SettingRow {
                title: qsTr("When a restart is needed")
                description: {
                    const by = page.policy.restartHeldBy || "";
                    const promise = qsTr("Wild OS will never restart in the middle of your work");
                    return page.policy.restart !== "idle" || by.length === 0 || by.startsWith("*") || !Format.isValid(page.policy.restartHeld) ? promise
                        : promise + ". " + qsTr("%1 held up the restart %2.").arg(by).arg(Format.ago(page.policy.restartHeld));
                }

                UI.ComboBox {
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.name: qsTr("When a restart is needed")
                    enabled: page.policy.available === true
                    model: [
                        { value: "ask", text: qsTr("Ask me first") },
                        { value: "idle", text: qsTr("Restart when no one is using the PC") }
                    ]
                    readonly property var choice: page.policy.restart || "ask"
                    currentIndex: model ? model.findIndex(o => o.value === choice) : -1
                    onActivated: index => System.setUpdatePolicy("restart", model[index].value)
                }
            }

            // Windows' active hours: a restart for updates never happens
            // inside them, and the restart prompt waits until they end.
            UI.SettingRow {
                title: qsTr("Active hours")
                description: {
                    const span = qsTr("Updates still install, but Wild OS won't restart for them between %1 and %2.").arg(page.hourText(page.activeStart)).arg(page.hourText(page.activeEnd));
                    if (page.policy.activeAuto !== true) {
                        return span;
                    }
                    return page.policy.activeLearned === true ? span + " " + qsTr("Set from when you use this PC.")
                        : span + " " + qsTr("These change once Wild OS learns when you use this PC.");
                }
                enabled: page.scheduleAvailable

                UI.ComboBox {
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.name: qsTr("Adjust active hours")
                    model: [
                        { value: "auto", text: qsTr("Automatically") },
                        { value: "manual", text: qsTr("Manually") }
                    ]
                    readonly property string choice: page.policy.activeAuto === true ? "auto" : "manual"
                    currentIndex: model.findIndex(o => o.value === choice)
                    onActivated: index => {
                        if (model[index].value === choice) {
                            return;
                        }
                        System.setUpdateSchedule(model[index].value === "auto" ? ["active", "auto"]
                            : ["active", String(page.activeStart), String(page.activeEnd)]);
                    }
                }
            }

            UI.SettingRow {
                id: hoursRow
                visible: page.policy.activeAuto !== true
                title: qsTr("Start and end time")
                enabled: page.scheduleAvailable

                readonly property var hourChoices: Array.from({ length: 24 }, (_, h) => ({ value: h, text: page.hourText(h) }))
                readonly property int startHour: page.activeStart
                readonly property int endHour: page.activeEnd

                UI.ComboBox {
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.name: qsTr("Start time")
                    model: hoursRow.hourChoices
                    currentIndex: hoursRow.startHour
                    onActivated: index => {
                        const span = page.hourSpan(index, hoursRow.endHour);
                        const end = span === 0 || span > 18 ? (index + 9) % 24 : hoursRow.endHour;
                        System.setUpdateSchedule(["active", String(index), String(end)]);
                    }
                }

                UI.Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: qsTr("to")
                    size: 13
                    color: UI.Style.inkMuted
                }

                UI.ComboBox {
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.name: qsTr("End time")
                    // Up to 18 hours after the start, as Windows allows.
                    model: hoursRow.hourChoices.filter(o => page.hourSpan(hoursRow.startHour, o.value) > 0 && page.hourSpan(hoursRow.startHour, o.value) <= 18)
                    currentIndex: model.findIndex(o => o.value === hoursRow.endHour)
                    onActivated: index => System.setUpdateSchedule(["active", String(hoursRow.startHour), String(model[index].value)])
                }
            }

            // Beta gets each new build as soon as it is made, before it is
            // promoted to Stable.
            UI.SettingRow {
                title: qsTr("Update channel")
                description: qsTr("Stable gets tested releases. Recommended for most people.")

                UI.ComboBox {
                    anchors.verticalCenter: parent.verticalCenter
                    Accessible.name: qsTr("Update channel")
                    enabled: page.policy.channelAvailable === true
                    model: [
                        { value: "stable", text: qsTr("Stable") },
                        { value: "beta", text: qsTr("Beta") }
                    ]
                    readonly property var choice: page.policy.channel || "stable"
                    currentIndex: model ? model.findIndex(o => o.value === choice) : -1
                    onActivated: index => System.setUpdatePolicy("channel", model[index].value)
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        SectionTitle {
            text: qsTr("Recently installed")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                Repeater {
                    model: Updates.history.slice(0, 5)

                    UI.SettingRow {
                        required property var modelData
                        required property int index
                        title: page.historyTitle(modelData)
                        description: page.historyDetail(modelData)

                        // The restore point taken just before this build
                        // installed (System > Recovery's go-back dialog).
                        UI.LinkButton {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: index === page.newestRelease && page.goBackPoint >= 0
                            text: qsTr("Go back")
                            onClicked: goBackDialog.openFor(page.goBackPoint)
                        }

                        UI.LinkButton {
                            anchors.verticalCenter: parent.verticalCenter
                            visible: index === page.newestRelease && WhatsNew.builds.length > 0
                            text: qsTr("What's new")
                            onClicked: Navigator.open("whatsnew")
                        }
                    }
                }

                UI.SettingRow {
                    visible: Updates.history.length > 0
                    title: qsTr("Update history")
                    description: qsTr("Every update installed, Wild OS, apps and system parts, with versions")
                    chevron: true
                    onClicked: Navigator.open("updatehistory")
                }

                UI.SettingRow {
                    visible: WhatsNew.builds.length > 0
                    title: qsTr("What's new in Wild OS")
                    description: WhatsNew.builds.length > 0 ? qsTr("You have build %1. See what recent builds changed.").arg(Updates.installedBuild) : ""
                    chevron: true
                    onClicked: Navigator.open("whatsnew")

                    // Until What's new has been opened since the update.
                    UI.Chip {
                        anchors.verticalCenter: parent.verticalCenter
                        visible: WhatsNew.unseen
                        text: qsTr("New")
                    }
                }

                UI.SettingRow {
                    visible: Updates.history.length === 0
                    title: qsTr("Nothing installed yet")
                    description: qsTr("Updates appear here once they are installed.")
                }
            }
        }
    }

    UI.Card {
        Layout.fillWidth: true
        visible: System.storeApp.length > 0

        Column {
            width: parent.width

            UI.SettingRow {
                title: qsTr("App updates")
                description: Updates.apps.length > 0
                    ? (Updates.apps.length === 1 ? qsTr("1 app update installs with the updates above") : qsTr("%1 app updates install with the updates above").arg(Updates.apps.length))
                    : qsTr("Apps from the Store are up to date")
                chevron: true
                onClicked: System.openStore("updates")
            }
        }
    }

    UI.Card {
        Layout.fillWidth: true

        FixRow {
            topic: "updates"
        }
    }

    readonly property int goBackPoint: Recovery.points, Recovery.pointForBuild(Updates.installedBuild)

    GoBackDialog {
        id: goBackDialog
    }
}
