pragma Singleton

import QtQuick
import WildOS.UI as UI

// Sizes from the model's layout(): a side stack is 232 wide, a top or
// bottom strip 110 high, both with 8px of padding and 8px between widgets.
QtObject {
    readonly property int stackWidth: 232
    readonly property int stripHeight: 110
    readonly property int padding: 8
    readonly property int spacing: 8
    // A small widget: half a side stack's width and as tall as that, taller
    // with larger text; in a strip a square of the strip's height.
    readonly property int half: (stackWidth - 2 * padding - spacing) / 2
    readonly property int tile: Math.round(half * Math.max(1, UI.Style.textScale))
    readonly property int stripTile: stripHeight - 2 * padding
    // Transparent room on a stack's inner side so the plates' shadows are
    // not cut off at the surface's edge. It takes no clicks.
    readonly property int bleed: 24
    readonly property var edges: ["top", "bottom", "left", "right"]

    function vertical(edge) {
        return edge === "left" || edge === "right";
    }
    function thickness(edge) {
        return vertical(edge) ? stackWidth : stripHeight;
    }
    function emptyLayout() {
        return { top: [], bottom: [], left: [], right: [], sizes: {} };
    }
}
