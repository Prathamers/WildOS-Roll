import QtQuick
import WildOS.UI as UI

// A portrait cover in the Library.
Item {
    id: cover

    property real em: 8
    property string title
    property string key
    property var picture: ({})
    property color tint: "#8fb5ff"
    property bool installed: true
    property real playedSeconds: 0
    property bool focused: false

    z: focused ? 1 : 0
    scale: focused ? 1.045 : 1
    Accessible.role: Accessible.ListItem
    Accessible.name: installed ? title : qsTr("%1, not installed").arg(title)

    onKeyChanged: want()
    Component.onCompleted: want()

    function want() {
        if (key.length > 0) {
            Shelves.want(key, "cover");
        }
    }

    Behavior on scale { NumberAnimation { duration: UI.Style.reducedMotion ? 0 : 200; easing.type: Easing.OutQuad } }

    Artwork {
        id: art
        anchors.fill: parent
        wide: false
        game: cover.picture
        tint: cover.tint
        corner: 0.8 * cover.em
        dimmed: !cover.installed
    }

    Rectangle {
        anchors.fill: parent
        radius: 0.8 * cover.em
        gradient: Gradient {
            GradientStop { position: 0.3; color: "transparent" }
            GradientStop { position: 0.45; color: Qt.rgba(0, 0, 0, art.proper ? 0 : 0.15) }
            GradientStop { position: art.proper ? 0.72 : 0.46; color: Qt.rgba(0, 0, 0, art.proper ? 0 : 0.16) }
            GradientStop { position: 1; color: Qt.rgba(0, 0, 0, 0.86) }
        }
    }

    // A real cover has the game's name on it already.
    Txt {
        visible: !art.proper
        em: cover.em
        size: 2.3
        x: cover.em
        width: parent.width - 2 * x
        anchors.bottom: small.top
        anchors.bottomMargin: 0.4 * cover.em
        horizontalAlignment: Text.AlignHCenter
        wrapMode: Text.Wrap
        maximumLineCount: 3
        elide: Text.ElideRight
        lineHeight: 0.95
        text: cover.title
    }

    Txt {
        id: small
        em: cover.em
        size: 1.25
        opacity: 0.75
        anchors.horizontalCenter: parent.horizontalCenter
        anchors.bottom: parent.bottom
        anchors.bottomMargin: 0.9 * cover.em
        text: !cover.installed ? qsTr("Not installed")
            : cover.playedSeconds > 0 ? Say.shortTime(cover.playedSeconds) : qsTr("Not played yet")
    }

    Ring {
        em: cover.em
        visible: cover.focused
    }
}
