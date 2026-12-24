pragma ComponentBehavior: Bound

import QtQuick
import org.kde.plasma.plasmoid
import org.kde.plasma.core as PlasmaCore
import org.kde.plasma.plasma5support as P5Support
import WildOS.UI as UI
import org.wildos.shell as WildOS

// The Updates icon beside the shield on the taskbar and its flyout. The icon
// is there unless hidden in Settings, drawn as the Updates page draws its
// banner: the Orbit ring while checking or installing, the closed ring and tick when up to
// date; the flyout says what is happening and installs through
// Settings, which asks for the password. Everything shown comes from
// /usr/libexec/wildos/update-status, which asks PackageKit for the system
// and Flatpak for apps, so it always agrees with Settings > Updates and the
// Store. The count is both, and Install installs both.
PlasmoidItem {
    id: updates

    readonly property string libexec: "/usr/libexec/wildos/"

    // key -> value, as printed by update-status.
    property var status: ({})
    readonly property bool loaded: Object.keys(status).length > 0
    property real now: Date.now()
    // Check now was pressed here and update-status is still refreshing.
    property bool checkRunning: false

    readonly property string phase: !loaded ? "loading" : checkRunning && status.state !== "installing" ? "checking" : status.state
    readonly property int count: number(status.updates)
    readonly property int securityCount: number(status.security)
    readonly property bool busy: phase === "checking" || phase === "installing"
    // Downloading or installing: the Orbit ring.
    readonly property bool installing: phase === "installing"
    // Queued, or waiting for apt's lock or the password: there, but still.
    readonly property bool working: installing && status.waiting !== "yes"
    readonly property bool byAuto: status.by === "auto"
    readonly property bool byBackground: status.by === "background"
    // Paused in Settings > Updates: nothing checks or installs until then.
    readonly property bool paused: number(status.paused) * 1000 > now
    readonly property bool showPaused: paused && !busy
    readonly property bool restartNeeded: status.restart === "yes"
    readonly property bool ready: phase === "available"
    readonly property bool failed: phase === "error"
    // Where the install has got, for the Orbit ring (UI.UpdateOrbit). Once
    // dpkg is at work the download is over for good, so the stage only
    // moves forward; a read that cannot say keeps the last one.
    property string stage: "download"
    readonly property real stageProgress: {
        const p = number(status.progress === undefined ? "-1" : status.progress);
        return status.stage === stage && p >= 0 ? p / 100 : -1;
    }
    onPhaseChanged: {
        if (phase === "installing") {
            if (lastPhase !== "installing") {
                stage = "download";
            }
            finishing = false;
        } else if (lastPhase === "installing" && phase !== "error" && phase !== "loading") {
            // Finished: the ring closes into a tick, which stays.
            finishing = true;
            finishTimer.restart();
        }
        lastPhase = phase;
    }
    Connections {
        target: updates
        function onStatusChanged() {
            if (updates.status.stage === "install") {
                updates.stage = "install";
            }
        }
    }
    property string lastPhase: ""
    property bool finishing: false
    // An update or check ran while the shell was up, so the tick draws when
    // it ends instead of already being there.
    property bool ranHere: false
    onBusyChanged: if (busy) ranHere = true
    Timer {
        id: finishTimer
        // The tick's 0.8 s and a moment to see it.
        interval: 1800
        onTriggered: updates.finishing = false
    }

    // A restart only stands out once nothing else is going on.
    readonly property bool restartShown: restartNeeded && (phase === "current" || phase === "unchecked")
    readonly property bool canCheck: loaded && phase !== "na" && !busy && !paused

    function number(value: var): int {
        const n = parseInt(value, 10);
        return isNaN(n) ? 0 : n;
    }

    // one is the whole phrase for 1 ("1 update"), many has %1 for the count.
    function plural(n: int, one: string, many: string): string {
        return n === 1 ? one : many.arg(n);
    }

    // Times in the regional format chosen in Settings > Language and region,
    // on the 12 or 24-hour clock chosen in Settings > Date and time,
    // as the clock writes them (org.wildos.clock's Formats.js).
    function timeText(when: var): string {
        return Qt.locale(UI.RegionFormat.time).toString(when, UI.TimeFormat.shortFormat);
    }

    function dateText(when: var): string {
        return Qt.locale(qsTr("en_GB", "locale for day and month names")).toString(when, Qt.locale(UI.RegionFormat.time).dateFormat(Locale.ShortFormat));
    }

    // "just now", "10 minutes ago", "today at 13:10", "yesterday at 13:10",
    // then the date, as Settings > Updates words it.
    function ago(when: var): string {
        const minutes = Math.floor((now - when.getTime()) / 60000);
        if (minutes < 1) {
            return qsTr("just now");
        }
        if (minutes < 60) {
            return plural(minutes, qsTr("1 minute ago"), qsTr("%1 minutes ago"));
        }
        const today = new Date(now);
        if (today.toDateString() === when.toDateString()) {
            return qsTr("today at %1").arg(timeText(when));
        }
        if (new Date(now - 86400000).toDateString() === when.toDateString()) {
            return qsTr("yesterday at %1").arg(timeText(when));
        }
        return qsTr("%1 at %2").arg(dateText(when)).arg(timeText(when));
    }

    readonly property string checkedText: {
        const at = number(status.checked);
        return at > 0 ? qsTr("Last checked %1").arg(ago(new Date(at * 1000))) : qsTr("Not checked yet");
    }

    readonly property string readyText: securityCount > 0
        ? plural(securityCount, qsTr("1 security fix is ready to install"), qsTr("%1 security fixes are ready to install"))
        : plural(count, qsTr("1 update is ready to install"), qsTr("%1 updates are ready to install"))

    readonly property string resumeText: paused ? qsTr("Updates will resume on %1.").arg(dateText(new Date(number(status.paused) * 1000))) : ""

    // One line for the tooltip and the screen reader.
    readonly property string summary: {
        if (showPaused) {
            return qsTr("Updates are paused");
        }
        switch (phase) {
        case "loading": return qsTr("Updates");
        case "na": return status.why === "live" ? qsTr("Updates start once Wild OS is installed") : qsTr("Updates are not available");
        case "installing": return byAuto ? qsTr("Installing security updates") : qsTr("Installing updates");
        case "checking": return qsTr("Checking for updates");
        case "error": return qsTr("Couldn't check for updates");
        case "available": return plural(count, qsTr("1 update ready"), qsTr("%1 updates ready"));
        case "unchecked": return number(status.checked) > 0 ? qsTr("Updates not checked lately") : qsTr("Updates not checked yet");
        default: return restartNeeded ? qsTr("Restart to finish updating") : qsTr("Wild OS is up to date");
        }
    }

    readonly property string title: {
        if (showPaused) {
            return qsTr("Updates are paused");
        }
        switch (phase) {
        case "loading": return qsTr("Updates");
        case "na": return status.why === "live" ? qsTr("Updates start once Wild OS is installed") : qsTr("Updates are not available");
        case "installing": return byAuto ? qsTr("Installing security updates") : qsTr("Installing updates");
        case "checking": return qsTr("Checking for updates");
        case "error": return qsTr("Couldn't check for updates");
        case "available": return readyText;
        case "unchecked": return number(status.checked) > 0 ? qsTr("Not checked for updates lately") : qsTr("Not checked for updates yet");
        default: return restartNeeded ? qsTr("Restart to finish updating") : qsTr("You're up to date");
        }
    }

    readonly property string detail: {
        if (showPaused) {
            return resumeText;
        }
        switch (phase) {
        case "loading": return "";
        case "na": return status.why === "live" ? qsTr("Wild OS keeps itself up to date once it is on your computer.") : qsTr("The update service is not installed on this computer.");
        case "installing": return byAuto ? qsTr("Small fixes install by themselves. You can keep working.")
            : byBackground ? qsTr("Wild OS updates install by themselves. You can keep working.")
            : qsTr("You can keep working while they install.");
        case "checking": return qsTr("This can take a minute on a slow connection.");
        case "error": return status.error || qsTr("Try again in a few minutes.");
        case "available": return count === 1
            ? (securityCount > 0 ? qsTr("Install it now to stay protected.") : qsTr("Install it when it suits you."))
            : (securityCount > 0 ? qsTr("Install them now to stay protected.") : qsTr("Install them when it suits you."));
        case "unchecked": return qsTr("Check now to see what's new.");
        default: return restartNeeded ? qsTr("Some updates only take effect after a restart.") : qsTr("Nothing is waiting to install.");
        }
    }

    P5Support.DataSource {
        id: checker
        engine: "executable"
        readonly property string command: updates.libexec + "update-status"
        // Each read is its own source (a numbered comment): the engine hands
        // a source it already has its last output.
        property string current: command
        connectedSources: [current]
        onNewData: (source, data) => updates.receiveStatus(data.stdout)
    }

    // After a fresh install (wildosrc [Updates] OfferAfterInstall, which new
    // accounts get): the first time updates are ready, with the welcome
    // closed, the flyout opens by itself to say so, once. offered marks that
    // opening, for the flyout's note.
    property bool offered: false
    property bool offerChecked: false

    P5Support.DataSource {
        id: offer
        engine: "executable"
        onNewData: (source, data) => {
            disconnectSource(source);
            const out = String(data.stdout);
            if (out.indexOf("welcome") >= 0) {
                // The welcome is still open; ask again on a later check.
                updates.offerChecked = false;
                return;
            }
            if (out.indexOf("true") >= 0) {
                updates.offered = true;
                updates.expanded = true;
                offer.connectSource("kwriteconfig6 --file wildosrc --group Updates --key OfferAfterInstall --delete #" + Date.now());
            }
        }
    }

    function considerOffer(): void {
        if (offerChecked || !ready || count < 1) {
            return;
        }
        offerChecked = true;
        offer.connectSource("sh -c 'pgrep -x wildos-welcome >/dev/null && echo welcome; kreadconfig6 --file wildosrc --group Updates --key OfferAfterInstall' #" + Date.now());
    }

    onReadyChanged: considerOffer()
    onCountChanged: considerOffer()
    function receiveStatus(stdout: string): void {
        const next = {};
        for (const line of String(stdout).trim().split("\n")) {
            const at = line.indexOf("=");
            if (at > 0) {
                next[line.slice(0, at)] = line.slice(at + 1);
            }
        }
        if (next.state === undefined) {
            return;
        }
        status = next;
        now = Date.now();
        considerOffer();
    }

    property int readCount: 0

    function refreshStatus(): void {
        checker.disconnectSource(checker.current);
        readCount = (readCount + 1) % 20;
        checker.current = checker.command + " #" + readCount;
        checker.connectSource(checker.current);
    }

    // Every few seconds while something is checking or installing, the
    // flyout is open or Install was just pressed (Settings takes a moment to
    // start), so the icon keeps up; every half minute otherwise, which is
    // cheap because update-status only asks PackageKit again after the lists
    // or the installed packages change.
    property bool justAsked: false

    Timer {
        id: askedWindow
        interval: 120000
        onTriggered: updates.justAsked = false
    }

    Timer {
        running: true
        repeat: true
        // Every two minutes when nothing is happening: each check starts a
        // program, and nothing the icon shows needs to be fresher.
        interval: updates.busy || updates.expanded || updates.justAsked || updates.packageKitUp ? 4000 : 120000
        onTriggered: updates.refreshStatus()
    }

    // Settings > Updates and update-status keep the check they share in one
    // folder (who is checking, why the last check failed). Its time changes
    // whenever either writes, so a check started or finished in Settings
    // shows here within seconds, for the price of one stat. Whether
    // PackageKit and the automatic security updates are running goes with
    // it, so the icon comes up within seconds of an install starting,
    // however it was started, without asking PackageKit (which would start
    // it) every few seconds.
    property string sharedStamp: ""
    readonly property bool packageKitUp: / (active|activating)/.test(sharedStamp)
    // The numbers go round: a DataSource keeps every name it was ever given,
    // and each new one costs more than the last, so counting up for ever made
    // the taskbar slower the longer somebody stayed signed in.
    property int stampCount: 0

    P5Support.DataSource {
        id: stamp
        engine: "executable"
        onNewData: (source, data) => {
            disconnectSource(source);
            const next = String(data.stdout).trim();
            if (next !== updates.sharedStamp) {
                const first = updates.sharedStamp === "";
                updates.sharedStamp = next;
                if (!first) {
                    updates.refreshStatus();
                }
            }
        }
    }

    Timer {
        running: updates.loaded && updates.phase !== "na"
        repeat: true
        interval: 5000
        onTriggered: {
            updates.stampCount = (updates.stampCount + 1) % 20;
            stamp.connectSource("{ stat -c %.9Y \"${XDG_RUNTIME_DIR:-/tmp}/wildos-updates\" 2>/dev/null || echo none; "
                + "systemctl is-active packagekit.service apt-daily-upgrade.service; } | tr '\n' ' ' #" + updates.stampCount);
        }
    }

    // One-off commands; a check answers with the status once it is done.
    P5Support.DataSource {
        id: shell
        engine: "executable"
        onNewData: (source, data) => {
            disconnectSource(source);
            if (source.indexOf("update-status check") >= 0) {
                updates.checkRunning = false;
                updates.receiveStatus(data.stdout);
            }
        }
    }

    property int runCount: 0

    function run(command: string): void {
        runCount += 1;
        shell.connectSource(command + " #" + runCount);
    }

    function checkNow(): void {
        if (!canCheck || checkRunning) {
            return;
        }
        checkRunning = true;
        run(libexec + "update-status check");
    }

    // Settings ships with Wild OS, but if it has gone the click still says
    // something rather than doing nothing. Started through the shell's
    // launcher, which brings an activation token, so an open Settings comes
    // to the front on the page instead of changing page behind (#351).
    function openSettings(page: string): void {
        const quoted = text => "'" + text.replace(/'/g, "'\\''") + "'";
        WildOS.AppLauncher.start(updates.fullRepresentationItem ?? updates, "org.wildos.settings", ["sh", "-c",
            'if command -v wildos-settings >/dev/null; then exec wildos-settings --page "$1"; fi; '
            + "notify-send -a 'Wild OS' -i preferences-system " + quoted(qsTr("Settings is missing")) + " "
            + quoted(qsTr("Reinstall it from the Store to change this.")),
            "sh", page]);
        expanded = false;
    }

    function openUpdates(): void {
        openSettings("update");
    }

    // Settings installs, so the password prompt, progress and any restart
    // it asks for are the ones Settings > Updates already shows.
    function install(): void {
        justAsked = true;
        askedWindow.restart();
        openSettings("update-install");
    }

    onExpandedChanged: () => {
        if (updates.expanded) {
            now = Date.now();
            refreshStatus();
        } else {
            offered = false;
        }
    }

    Plasmoid.backgroundHints: PlasmaCore.Types.NoBackground
    Plasmoid.icon: "system-software-update"
    Plasmoid.title: qsTr("Updates")
    // Settings > Personalisation > Taskbar can hide it, as Windows 11 lets
    // its own corner icons be hidden; it still comes back while an update
    // installs or a restart is needed, the times Windows shows its Update
    // icon. Undefined on a taskbar older than that switch, which counts as
    // shown. The panel only hides a Hidden widget as it loads, so the
    // button also takes no room while hidden (UpdateButton).
    readonly property bool hiddenByChoice: WildOS.TaskbarStyle.updatesIcon === false
        && !installing && !finishing && !restartShown
    // Otherwise always on the taskbar, so a check for updates is one click
    // away. Active while there is something to see: an update under way,
    // waiting to install or failed. The panel still shows a Passive applet.
    Plasmoid.status: hiddenByChoice ? PlasmaCore.Types.HiddenStatus
        : installing || finishing || ready || failed ? PlasmaCore.Types.ActiveStatus : PlasmaCore.Types.PassiveStatus
    toolTipMainText: summary
    toolTipSubText: loaded && phase !== "na" ? checkedText : ""

    preferredRepresentation: compactRepresentation
    compactRepresentation: UpdateButton {
        updates: updates
    }
    fullRepresentation: Flyout {
        updates: updates
    }

    Component.onCompleted: {
        if (Plasmoid.hasOwnProperty("activationTogglesExpanded")) {
            Plasmoid.activationTogglesExpanded = true;
        }
    }
}
