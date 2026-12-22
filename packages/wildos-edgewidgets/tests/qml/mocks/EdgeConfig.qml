pragma Singleton

import QtQuick

QtObject {
    property bool enabled: true
    property bool bare: false
    property bool reserve: false
    property var saved: ({})
    signal layoutChanged(string display)
    function layout(display) {
        return Object.assign({ top: [], bottom: [], left: [], right: [] }, saved);
    }
    function setLayout(display, layout) {
        saved = layout;
    }
}
