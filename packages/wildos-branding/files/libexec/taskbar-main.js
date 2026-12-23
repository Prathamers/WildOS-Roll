// Keeps the taskbar on the main display, as Windows does. Plasma numbers
// the main display 0 and moves whatever is on 0 when the main display
// changes, so a taskbar that was made on another screen (number 1, say)
// stayed on whichever screen was not the main one. Moving it to 0 once puts
// it right, and it follows the main display from then on. A taskbar is a
// bar with the clock; the top bar and any bar already on the main display
// are left alone. taskbar-items runs this at every sign-in.
var bars = panels().filter(function (p) { return p.widgets("org.wildos.clock").length > 0; });
// With a taskbar on every display (taskbar-screens.js) it is the one with
// quick settings that belongs there, not one of the copies.
var whole = bars.filter(function (p) { return p.widgets("org.wildos.quicksettings").length > 0; });
var choice = whole.length > 0 ? whole : bars;
var onMain = choice.some(function (p) { return p.screen === 0; });
if (!onMain && choice.length > 0) {
    var bar = choice[0];
    var locked = bar.locked;
    bar.locked = false;
    bar.screen = 0;
    bar.locked = locked;
}
