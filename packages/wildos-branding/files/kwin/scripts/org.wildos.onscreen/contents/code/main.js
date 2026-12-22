// A window never opens partly off the screen, as on Windows. KWin puts a
// window back where it was last closed when a rule says so (Settings has
// one, /etc/xdg/kwinrulesrc), without checking that the spot still fits:
// after a bigger screen was unplugged, or a spot remembered from a window
// placed before it had a size, Settings opened with most of it past the
// bottom right corner. One mostly off the usable area (more than a quarter
// of it) is centred; one only a little off is moved just far enough in.
//
// Only windows KWin lets people move. KWin's own windows that a script or
// effect places itself (the taskbar underglow, Docked windows' overlay) and
// layer-shell surfaces (banners, desktop widgets) count as normal windows
// too, but sit where they are on purpose: the underglow's strips, half over
// the taskbar, were centred on the screen (#89).

function fit(window) {
    if (!window || window.deleted || !window.normalWindow || window.fullScreen || window.specialWindow || !window.moveable) {
        return;
    }
    const area = workspace.clientArea(KWin.PlacementArea, window);
    const frame = window.frameGeometry;
    if (frame.width <= 0 || frame.height <= 0 || area.width <= 0 || area.height <= 0) {
        return;
    }
    const left = Math.max(frame.x, area.x);
    const top = Math.max(frame.y, area.y);
    const right = Math.min(frame.x + frame.width, area.x + area.width);
    const bottom = Math.min(frame.y + frame.height, area.y + area.height);
    const inside = Math.max(0, right - left) * Math.max(0, bottom - top);
    const whole = frame.width * frame.height;
    if (inside >= whole - 1) {
        return;
    }
    let x;
    let y;
    if (inside < whole * 0.75) {
        x = area.x + (area.width - frame.width) / 2;
        y = area.y + (area.height - frame.height) / 2;
    } else {
        x = Math.min(Math.max(frame.x, area.x), area.x + area.width - frame.width);
        y = Math.min(Math.max(frame.y, area.y), area.y + area.height - frame.height);
    }
    // Larger than the area: its top left corner stays in view.
    x = Math.round(Math.max(x, area.x));
    y = Math.round(Math.max(y, area.y));
    window.frameGeometry = { x: x, y: y, width: frame.width, height: frame.height };
}

workspace.windowAdded.connect(fit);

// Minimised file copies are plasmashell's windows, and KWin puts each in the
// middle of the screen: brought back, two copies would sit one exactly on
// top of the other. Each goes a step down and right of the one before.
const step = 32;

function stagger(window) {
    const copy = w => w && !w.deleted && w.normalWindow && w.moveable && !w.skipTaskbar && w.resourceName === "plasmashell";
    if (!copy(window)) {
        return;
    }
    const others = workspace.stackingOrder.filter(w => w !== window && copy(w));
    const frame = window.frameGeometry;
    let x = frame.x;
    let y = frame.y;
    for (let i = 0; i < others.length; i++) {
        if (!others.some(w => Math.abs(w.x - x) < step / 2 && Math.abs(w.y - y) < step / 2)) {
            break;
        }
        x += step;
        y += step;
    }
    if (x !== frame.x) {
        window.frameGeometry = { x: x, y: y, width: frame.width, height: frame.height };
        fit(window);
    }
}

workspace.windowAdded.connect(stagger);
