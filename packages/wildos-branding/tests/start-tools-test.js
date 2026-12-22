// Checks how Start's search finds clipboard history, which has no tile in
// All apps (org.wildos.start code/helpers.js). Run with:
// node tests/start-tools-test.js
const fs = require("fs");
const path = require("path");
const vm = require("vm");

const source = fs.readFileSync(path.join(__dirname, "../files/plasmoids/org.wildos.start/contents/ui/code/helpers.js"), "utf8")
    .replace(".pragma library", "");
const german = { "Clipboard history": "Zwischenablageverlauf", paste: "einfügen", Clipboard: "Zwischenablage" };
const lib = { QT_TR_NOOP: s => s, qsTr: s => german[s] || s };
vm.runInNewContext(source + "\nthis.tools = wildosToolMatches; this.pages = wildosPageMatches;", lib);

let failed = 0;
function check(name, got, want) {
    const ok = JSON.stringify(got) === JSON.stringify(want);
    failed += ok ? 0 : 1;
    console.log(`${ok ? "ok  " : "FAIL"} ${name}${ok ? "" : `: got ${JSON.stringify(got)}, want ${JSON.stringify(want)}`}`);
}
// "leads" the results, is "found" below the apps, or neither.
const tool = query => {
    const [match] = lib.tools(query);
    return !match ? "" : match.leads ? "leads" : "found";
};

for (const query of ["clipboard", "history", "paste", "Paste ", "clip", "clipboard history", "clipboard hist", "zwischenablage", "einfügen"]) {
    check(query, tool(query), "leads");
}
for (const query of ["pas", "cl", "copy", "clipboard manager"]) {
    check(query, tool(query), "found");
}
for (const query of ["", "c", "password", "clipart", "calculator"]) {
    check(query || "(nothing)", tool(query), "");
}
check("the Settings page comes too", lib.pages("clipboard").some(p => p.page === "clipboard" && p.named), true);
check("other pages are as they were", lib.pages("history").some(p => p.page === "history" && p.named), true);

process.exit(failed ? 1 : 0);
