// Puts Search on taskbars made before it existed, just after Start, the
// copies on other displays included. It takes no room until chosen in
// Settings > Personalisation > Taskbar. taskbar-items runs this once per
// account, on a running shell.
panels().forEach(function (p) {
    var start = p.widgets("org.wildos.start")[0];
    if (!start || p.widgets("org.wildos.search").length > 0) {
        return;
    }
    // The layout locks the bar, and Plasma adds nothing to a locked one.
    var locked = p.locked;
    p.locked = false;
    // A widget dropped on the far half of another goes just after it. The
    // bar measures from inside its own margin, up to 12 px in, so this aims
    // just past Start's middle. The size has to be given too or the position
    // is ignored (taskbar-phone-place.js). Start is always there to aim at,
    // where Task view keeps an old place on the bar while it is hidden.
    var g = start.geometry;
    var item = p.formFactor === "vertical"
        ? p.addWidget("org.wildos.search", g.x + g.width / 2, g.y + g.height / 2 + 2, g.width, 27)
        : p.addWidget("org.wildos.search", g.x + g.width / 2 + 2, g.y + g.height / 2, 27, g.height);
    if (item) {
        // Locked like the rest of the bar (see the layout).
        item.currentConfigGroup = [];
        item.writeConfig("immutability", 2);
        item.locked = true;
    }
    p.locked = locked;
});
