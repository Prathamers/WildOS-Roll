import QtQuick

// Runs a Topic's checks one after another, and a fix followed by all of the
// checks again.
QtObject {
    id: engine

    property Topic topic: null
    // "", "checking", "fixing", "found" or "clear"
    property string state: ""
    // [{label, note, state}]: "checking", "ok", "info" or "problem"
    property var rows: []
    property var findings: []
    // Findings a fix was tried on that are still there.
    property var stuck: ({})
    property bool solved: false
    readonly property bool working: state === "checking" || state === "fixing"

    property var attempted: null
    // Answers from a round that is over are not listened to.
    property int round: 0

    function begin() {
        stuck = {};
        solved = false;
        attempted = null;
        check();
    }

    function stop() {
        ++round;
        state = "";
    }

    function check() {
        const mine = ++round;
        rows = [];
        findings = [];
        topic.prepare();
        state = "checking";
        step(mine, 0);
    }

    function step(mine, index) {
        if (mine !== round) {
            return;
        }
        if (index >= topic.steps.length) {
            finish(true);
            return;
        }
        const current = topic.steps[index];
        let told = false;
        rows = rows.concat([{ label: current.label, note: current.slow || "", state: "checking" }]);
        current.run(answer => {
            if (told || mine !== round) {
                return;
            }
            told = true;
            const found = answer.findings || [];
            const problem = found.some(f => !f.info);
            rows = rows.slice(0, -1).concat([{
                label: current.label,
                note: answer.note || (found.length > 0 ? found[0].title : ""),
                state: problem ? "problem" : found.length > 0 ? "info" : "ok"
            }]);
            findings = findings.concat(found);
            if (found.some(f => f.blocks)) {
                finish(false);
            } else {
                Qt.callLater(step, mine, index + 1);
            }
        });
    }

    function finish(complete) {
        if (attempted !== null) {
            const id = attempted.id;
            if (findings.some(f => f.id === id)) {
                stuck = Object.assign({}, stuck, { [id]: true });
            } else {
                // Said only once nothing else is wrong either, which takes
                // every check.
                solved = true;
            }
            attempted = null;
        }
        state = findings.some(f => !f.info) || !complete ? "found" : "clear";
    }

    function fix(finding) {
        if (working) {
            return;
        }
        const mine = ++round;
        state = "fixing";
        finding.fix(result => {
            if (mine !== round) {
                return;
            }
            if (result === "cancelled") {
                state = "found";
                return;
            }
            attempted = finding;
            check();
        });
    }
}
