import QtQuick

// One kind of problem for Fix a problem: the checks to make, in the order
// that finds the cause soonest. Troubleshooter runs them one after another.
//
// A step is { label, run, slow }, slow being words to show while it runs
// when it can take minutes. run(report) looks at the PC and calls report
// once, with { note, findings }: note says in a few words how it stands and
// findings lists what is wrong, empty when nothing is. A finding is
//   id      the same for the same problem, to tell whether a fix helped
//   title, text
//   icon    optional
//   info    worth knowing, but not what is wrong
//   blocks  the steps after this one mean nothing until it is solved
//   fix     function(done), only where a safe and known fix exists; calls
//           done(true or false), or done("cancelled") when the person
//           changed their mind at the password prompt
//   link    { text, page }, { text, url } or { text, topic }
// Every finding comes from something read off this PC, and nobody is told a
// fix worked: the checks run again and answer that.
Item {
    property var steps: []
    // What finding nothing wrong means here.
    property string clearText
    // Shown when nothing is wrong, for what only the person can tell; it
    // sets `confirmed` to "yes" or "no".
    property Component confirm: null
    property string confirmed: ""
    property string confirmedText

    // Before every round of checks.
    function prepare() {
        confirmed = "";
    }

    visible: false
}
