.pragma library

// Every widget the core can place, by id: its Widget.qml under
// qml/widgets/. The id is what the config saves, so an id never changes
// once shipped. Phone screen waits for the phone to stream its screen.

// The order the tray lists the widgets not in use.
var order = [
    "clock", "weather", "calendar", "notifications", "nowplaying", "phone",
    "graphics", "processor", "memory", "temperatures", "network", "disks", "battery",
    "security", "notes", "topapps", "winmode"
];

// Readings of this PC (src/system/).
var system = {
    "processor": "processor/Widget.qml",
    "memory": "memory/Widget.qml",
    "graphics": "graphics/Widget.qml",
    "temperatures": "temperatures/Widget.qml",
    "network": "network/Widget.qml",
    "disks": "disks/Widget.qml",
    "battery": "battery/Widget.qml",
    "topapps": "topapps/Widget.qml"
};

// Wild OS apps and services (src/apps/).
var apps = {
    "clock": "clock/Widget.qml",
    "weather": "weather/Widget.qml",
    "calendar": "calendar/Widget.qml",
    "notifications": "notifications/Widget.qml",
    "nowplaying": "nowplaying/Widget.qml",
    "notes": "notes/Widget.qml",
    "security": "security/Widget.qml",
    "winmode": "winmode/Widget.qml",
    "phone": "phone/Widget.qml"
};

function file(id) {
    return system[id] || apps[id] || "";
}

// The sizes besides regular each widget comes in. One that is large on a
// side shows as regular in a strip, and is large again back on a side.
var small = ["clock", "weather", "calendar", "nowplaying", "processor", "graphics", "memory", "temperatures", "network", "disks", "battery"];
var large = ["clock", "weather", "calendar", "nowplaying", "processor", "graphics", "network"];

function sizes(id, vertical) {
    if (small.indexOf(id) < 0) {
        return [];
    }
    return vertical && large.indexOf(id) >= 0 ? ["small", "regular", "large"] : ["small", "regular"];
}

function sizeOn(id, saved, vertical) {
    return sizes(id, vertical).indexOf(saved) >= 0 ? saved : "regular";
}

function ids() {
    var all = order.filter(function (id) { return file(id) !== ""; });
    Object.keys(system).concat(Object.keys(apps)).forEach(function (id) {
        if (all.indexOf(id) < 0) {
            all.push(id);
        }
    });
    return all;
}
