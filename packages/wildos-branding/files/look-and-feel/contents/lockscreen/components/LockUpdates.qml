import QtQuick
import QtQuick.Effects
import QtCore
import WildOS.UI as UI

// One line on what happens to updates while the person is away. Nothing is
// worked out here: the session (wildos-dialogs' lockupdates.h), which knows
// the choices in Settings > Updates and makes the restart itself, writes one
// of four words while the screen is locked, and nothing else is ever shown.
// A word it stopped keeping up to date goes away.
Item {
    id: updates

    property real availableWidth: Infinity
    property string word: ""

    readonly property int maximumAge: 90 * 1000
    readonly property string line: {
        switch (word) {
        case "install": return qsTr("Any updates will be installed while you're away");
        case "install-restart": return qsTr("Any updates will be installed while you're away, with a restart if needed");
        case "restart": return qsTr("Wild OS will restart to finish updating while you're away");
        case "ready": return qsTr("Restart to finish updating");
        }
        return "";
    }

    function read(): void {
        store.sync();
        const age = Date.now() - parseFloat(String(store.value("time", "")));
        word = age > -maximumAge && age < maximumAge ? String(store.value("line", "")) : "";
    }

    implicitWidth: label.width
    implicitHeight: label.implicitHeight

    Settings {
        id: store
        location: StandardPaths.writableLocation(StandardPaths.RuntimeLocation) + "/wildos-updates/lock-screen"
        category: "Updates"
    }

    // The word comes a moment after the screen locks, so it is looked for
    // often at first and seldom after that.
    Timer {
        property int looks: 0
        interval: looks < 10 ? 1000 : 15000
        running: true
        repeat: true
        triggeredOnStart: true
        onTriggered: {
            looks++;
            updates.read();
        }
    }

    UI.Label {
        id: label
        width: Math.min(implicitWidth, Math.max(0, updates.availableWidth))
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        maximumLineCount: 2
        elide: Text.ElideRight
        textFormat: Text.PlainText
        text: updates.line
        size: 15
        color: UI.Style.inkOnWallpaper
        layer.enabled: GraphicsInfo.api !== GraphicsInfo.Software && text.length > 0
        layer.effect: MultiEffect {
            shadowEnabled: true
            shadowColor: UI.Style.textShadowOnWallpaper
            shadowBlur: 0.5
            blurMax: 24
            shadowVerticalOffset: 1
            shadowHorizontalOffset: 0
        }
    }
}
