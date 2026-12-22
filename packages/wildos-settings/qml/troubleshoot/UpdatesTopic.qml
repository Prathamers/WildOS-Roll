import QtQuick
import WildOS.Settings

// Why updates don't check or install: paused, no room, an install that was
// cut off, updates held back, then the update servers themselves, asked by
// the same check the Updates page makes.
Topic {
    id: topic

    clearText: qsTr("You're up to date")

    property var asking: null
    property bool known: false
    property var knowing: null

    Connections {
        target: Updates
        function onStateChanged() {
            topic.answered();
        }
    }

    steps: [
        { label: qsTr("Pause"), run: paused },
        { label: qsTr("Free space"), run: space },
        { label: qsTr("Earlier installs"), run: installs },
        { label: qsTr("Updates held back"), run: held },
        // Updates keeps trying for a while before it calls a server
        // unreachable, as a connection often comes back by itself.
        { label: qsTr("Update servers"), slow: qsTr("This can take up to three minutes."), run: servers }
    ]

    function prepare() {
        confirmed = "";
        asking = null;
        known = false;
        System.refreshUpdatePolicy();
    }

    function stillPaused() {
        const policy = System.updatePolicy;
        return policy.paused === true && Format.isValid(policy.pausedUntil) && policy.pausedUntil > new Date();
    }

    // The policy is read by another process, so what it says is waited for.
    Connections {
        target: System
        function onUpdatePolicyChanged() {
            topic.known = true;
            const then = topic.knowing;
            topic.knowing = null;
            if (then) {
                then();
            }
        }
    }

    function whenKnown(then) {
        if (known) {
            then();
        } else {
            knowing = then;
        }
    }

    function paused(report) {
        whenKnown(() => report(stillPaused() ? { findings: [{ id: "paused", blocks: true, icon: "update", title: qsTr("Updates are paused"),
            text: qsTr("Updates will resume on %1.").arg(Format.longDate(System.updatePolicy.pausedUntil)) + " " + qsTr("Fix resumes them now."),
            fix: done => {
                known = false;
                System.setUpdateSchedule(["resume"]);
                whenKnown(() => done(!stillPaused()));
            } }] } : {}));
    }

    function space(report) {
        const low = PcCheck.lowSpace();
        report(low.length === 0 ? {} : { findings: low.map(drive => ({ id: drive.startup ? "startupspace" : "space", blocks: true, icon: "storage",
            title: qsTr("There isn't enough free space for updates"),
            text: drive.startup ? qsTr("Only %1 is left on the start-up partition. Free up space can clear old system versions.").arg(System.formatBytes(drive.free))
                : qsTr("Only %1 is left.").arg(System.formatBytes(drive.free)),
            link: { text: qsTr("Free up space"), page: "freespace" } })) });
    }

    function installs(report) {
        const packages = PcCheck.packages();
        // An install that is running looks half done too, so this is first.
        if (packages.locked || Updates.state === "installing") {
            report({ findings: [{ id: "busy", blocks: true, icon: "download", title: qsTr("Something is installing right now"),
                text: qsTr("Another install is still running, such as the automatic security updates. Try again when it has finished.") }] });
            return;
        }
        if (packages.interrupted) {
            report({ findings: [{ id: "interrupted", blocks: true, icon: "warning", title: qsTr("An earlier install was cut off"),
                text: qsTr("Nothing else can install until this is fixed. Fix asks for your password and makes a restore point first. It can take a few minutes."),
                fix: repair }] });
            return;
        }
        PcCheck.complete(ok => report(ok ? {} : { findings: [{ id: "incomplete", blocks: true, icon: "warning",
            title: qsTr("Some software is missing parts it needs"),
            text: qsTr("Nothing else can install until this is fixed. Fix asks for your password and makes a restore point first. It can take a few minutes."),
            fix: repair }] }));
    }

    function repair(done) {
        PcCheck.repairPackages(result => done(result === "cancelled" ? "cancelled" : result === "done"));
    }

    function held(report) {
        const packages = PcCheck.packages();
        const findings = [];
        if (packages.keptAway) {
            findings.push({ id: "keptaway", info: true, icon: "restore", title: qsTr("An update you went back from is being kept away"),
                text: qsTr("It can install again two weeks after you went back, or once a newer one is out."), link: { text: qsTr("Recovery"), page: "recovery" } });
        }
        if (packages.held.length > 0) {
            const shown = packages.held.slice(0, 5).join(", ") + (packages.held.length > 5 ? ", …" : "");
            findings.push({ id: "held", info: true, icon: "lock", title: qsTr("Some software is held at its version"),
                text: qsTr("Updates skip %1, because someone chose that in a terminal.").arg(shown) });
        }
        report({ findings: findings });
    }

    function servers(report) {
        if (!Updates.available) {
            report({ findings: [{ id: "service", blocks: true, icon: "update", title: qsTr("Updates are not available"),
                text: qsTr("The update service is not installed on this computer.") }] });
            return;
        }
        // Without this, a check with no internet keeps trying for minutes.
        PcCheck.internet(NetworkSettings.current.dnsServers || [], answer => {
            if (answer.result !== "online" && answer.result !== "unknown") {
                report({ findings: [{ id: "offline", blocks: true, icon: "wifi-off", title: qsTr("The internet can't be reached"),
                    text: "", link: { text: qsTr("Check the internet"), topic: "internet" } }] });
                return;
            }
            asking = report;
            Updates.check();
            answered();
        });
    }

    function answered() {
        if (!asking || Updates.state === "checking" || Updates.state === "idle") {
            return;
        }
        const report = asking;
        asking = null;
        if (Updates.state === "error") {
            report({ findings: [{ id: "servers", blocks: true, icon: "update", title: qsTr("Wild OS could not check for updates"), text: Updates.error,
                link: Updates.clockProblem ? { text: qsTr("Date and time"), page: "datetime" } : undefined }] });
            return;
        }
        const findings = [];
        const open = { text: qsTr("Updates"), page: "update" };
        if (Updates.skippedSources.length > 0) {
            findings.push({ id: "sources", info: true, icon: "warning", title: qsTr("Not every software source could be checked"), text: Updates.skippedSources });
        }
        if (Updates.restartNeeded) {
            findings.push({ id: "restart", info: true, icon: "restart", title: qsTr("Restart to finish updating"),
                text: qsTr("Some updates only take effect after a restart."), link: open });
        }
        if (Updates.count > 0) {
            clearText = qsTr("Updates can be checked and installed.");
            findings.push({ id: "waiting", info: true, icon: "download",
                title: Updates.count === 1 ? qsTr("1 update is ready to install") : qsTr("%1 updates are ready to install").arg(Updates.count),
                text: "", link: open });
        } else {
            clearText = qsTr("You're up to date");
        }
        report({ findings: findings });
    }
}
