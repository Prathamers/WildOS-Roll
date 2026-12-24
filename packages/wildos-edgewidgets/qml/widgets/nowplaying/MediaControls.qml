import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// Previous, play or pause, and next.
Row {
    id: controls

    required property var owner
    // The icons' size, and how much larger play or pause is than the others.
    property real iconSize: 17
    property real more: 0
    readonly property var current: owner.current

    spacing: 4
    enabled: current !== null && current.canControl !== false && !owner.editing

    component MediaButton: UI.IconButton {
        anchors.verticalCenter: parent.verticalCenter
        width: iconSize + 6
        height: width
        iconSize: controls.iconSize
        iconColor: EdgeInk.ink
    }

    MediaButton {
        iconName: "media-previous"
        tip: qsTr("Previous track")
        enabled: controls.current !== null && controls.current.canGoPrevious
        onClicked: controls.owner.container.Previous()
    }
    MediaButton {
        iconName: controls.owner.playing ? "media-pause" : "play"
        iconSize: controls.iconSize + controls.more
        tip: controls.owner.playing ? qsTr("Pause") : qsTr("Play")
        onClicked: controls.owner.container.PlayPause()
    }
    MediaButton {
        iconName: "media-next"
        tip: qsTr("Next track")
        enabled: controls.current !== null && controls.current.canGoNext
        onClicked: controls.owner.container.Next()
    }
}
