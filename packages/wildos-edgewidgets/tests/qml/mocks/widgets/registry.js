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

// The last ones come in no other size.
function sizes(id, vertical) {
    return Number(id.slice(1)) > 15 ? [] : vertical ? ["small", "regular", "large"] : ["small", "regular"];
}

function sizeOn(id, saved, vertical) {
    return sizes(id, vertical).indexOf(saved) >= 0 ? saved : "regular";
}
