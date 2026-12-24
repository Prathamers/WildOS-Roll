// A taskbar on every display, as Windows 11 does with "Show my taskbar on
// all displays" (Settings > Personalisation > Taskbar, wildosrc [Taskbar]
// AllDisplays, on unless turned off). taskbar-screens puts the setting in
// front of this as allDisplays and runs it at sign-in, when the switch
// changes and when a screen is plugged in.
//
// The main display keeps the taskbar the layout made. Each other display
// gets the Windows second taskbar: Start, Task view, the apps and the clock,
// without the tray or quick settings. A copy is told apart by having the
// apps but no quick settings. Copies for displays that are unplugged stay,
// and come back with them, as Plasma does for every panel.
var all = panels().filter(function (p) { return p.widgets("org.wildos.tasks").length > 0; });
var main = all.filter(function (p) { return p.widgets("org.wildos.quicksettings").length > 0; })[0];
var copies = all.filter(function (p) { return p.widgets("org.wildos.quicksettings").length === 0; });

// Plasma gives a bar's screen as -1 until its window is made, which on a
// busy PC can be long after sign-in. The main display then looked as if it
// had no taskbar and got a copy as well, under the real one (#469). So this
// prints "wait" and changes nothing until the main taskbar is placed. A copy
// not placed yet is waited for too, but not for ever (lastTry): one kept for
// an unplugged display never is.
function settled() {
    if (main.screen < 0) {
        return false;
    }
    if (!allDisplays || lastTry || !copies.some(function (p) { return p.screen < 0; })) {
        return true;
    }
    for (var s = 0; s < screenCount; s++) {
        if (!all.some(function (p) { return p.screen === s; })) {
            return false;
        }
    }
    return true;
}

function setting(widget, key, fallback) {
    widget.currentConfigGroup = ["General"];
    return widget.readConfig(key, fallback);
}

function lock(p) {
    p.locked = true;
    p.widgets().forEach(function (w) {
        w.currentConfigGroup = [];
        w.writeConfig("immutability", 2);
        w.locked = true;
    });
}

function leftSpacer(p) {
    var spacers = p.widgets("org.kde.plasma.panelspacer");
    spacers.sort(function (a, b) { return a.geometry.x - b.geometry.x || a.geometry.y - b.geometry.y; });
    return spacers.length ? spacers[0] : null;
}

function makeCopy(screen) {
    var mainTasks = main.widgets("org.wildos.tasks")[0];
    var mainSpacer = leftSpacer(main);

    var bar = new Panel;
    bar.screen = screen;
    bar.location = main.location;
    bar.lengthMode = "fill";
    bar.floating = false;
    bar.hiding = main.hiding;
    bar.height = main.height;

    var spacer = bar.addWidget("org.kde.plasma.panelspacer");
    spacer.currentConfigGroup = ["General"];
    spacer.writeConfig("expanding", mainSpacer ? String(setting(mainSpacer, "expanding", true)) : "true");
    spacer.writeConfig("length", 1);

    bar.addWidget("org.wildos.start");
    bar.addWidget("org.wildos.search");
    bar.addWidget("org.wildos.taskview");

    var divider = bar.addWidget("org.wildos.divider");
    divider.currentConfigGroup = ["General"];
    divider.writeConfig("lineHeight", "28");
    divider.writeConfig("sideMargin", "6");

    var tasks = bar.addWidget("org.wildos.tasks");
    tasks.currentConfigGroup = ["General"];
    if (mainTasks) {
        tasks.writeConfig("launchers", setting(mainTasks, "launchers", []));
        tasks.writeConfig("showOnlyCurrentDesktop", String(setting(mainTasks, "showOnlyCurrentDesktop", true)));
    }
    tasks.writeConfig("indicateAudioStreams", "true");

    var right = bar.addWidget("org.kde.plasma.panelspacer");
    right.currentConfigGroup = ["General"];
    right.writeConfig("expanding", "true");

    bar.addWidget("org.wildos.clock");

    var end = bar.addWidget("org.kde.plasma.panelspacer");
    end.currentConfigGroup = ["General"];
    end.writeConfig("expanding", "false");
    end.writeConfig("length", "8");

    lock(bar);
}

if (main && !settled()) {
    print("wait");
} else if (main) {
    var kept = {};
    copies.forEach(function (p) {
        // One copy per display, and none where the main taskbar is.
        if (!allDisplays || p.screen === main.screen || kept[p.screen]) {
            p.remove();
        } else {
            kept[p.screen] = true;
        }
    });
    if (allDisplays) {
        for (var s = 0; s < screenCount; s++) {
            if (s !== main.screen && !kept[s]) {
                makeCopy(s);
            }
        }
    }
}
