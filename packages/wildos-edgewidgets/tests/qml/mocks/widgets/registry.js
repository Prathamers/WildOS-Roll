.pragma library

// Twenty widgets, more than any edge has room for.
function file(id) {
    return "Widget.qml";
}

function ids() {
    var all = [];
    for (var i = 0; i < 20; ++i) {
        all.push("w" + i);
    }
    return all;
}
