pragma Singleton

import QtQuick

// What Fix a problem can look into. A new kind of problem is a topic of its
// own (see Topic) and a line here, and shows on the page once both exist.
QtObject {
    // part is the area Report a problem opens with (wildos-report's parts).
    readonly property var all: [
        { id: "internet", part: "network", icon: "globe", component: "InternetTopic", title: qsTr("Internet"),
          description: qsTr("Can't get online, or pages won't load") },
        { id: "sound", part: "sound", icon: "sound", component: "SoundTopic", title: qsTr("Sound"),
          description: qsTr("No sound, or it plays in the wrong place") },
        { id: "updates", part: "updates", icon: "update", component: "UpdatesTopic", title: qsTr("Updates"),
          description: qsTr("Updates won't check or install") }
    ]

    function find(id) {
        return all.find(p => p.id === id) || null;
    }
}
