import QtQuick

// A Tooltip made the first time it is wanted. A big window has hundreds of
// buttons with one each, and building them all, hardly any ever seen, was a
// good part of the time the window took to open.
Loader {
    id: lazy

    property Item target: parent
    property string text
    property bool shown: false
    property bool ownWindow: false
    property string side: "auto"
    // It has to be whole before it is told to show, or it opens without
    // the wait a tooltip has.
    property bool made: false

    active: false
    onShownChanged: {
        if (shown) {
            active = true;
        }
    }
    onLoaded: made = true

    sourceComponent: Tooltip {
        parent: lazy.target
        text: lazy.text
        ownWindow: lazy.ownWindow
        side: lazy.side
        visible: lazy.made && lazy.shown
    }
}
