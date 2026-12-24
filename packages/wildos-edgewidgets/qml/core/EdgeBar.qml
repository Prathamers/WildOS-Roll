import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// A rounded bar filled from the left, `value` from 0 to 1.
Rectangle {
    id: bar

    property real value: 0
    property color colour: EdgeInk.accent
    property bool animate: false

    implicitHeight: 6
    radius: height / 2
    color: EdgeInk.track
    clip: true

    Rectangle {
        height: parent.height
        width: parent.width * Math.max(0, Math.min(1, bar.value))
        radius: parent.radius
        color: bar.colour

        Behavior on width {
            enabled: bar.animate
            NumberAnimation { duration: 800; easing: UI.Style.easeOut }
        }
        Behavior on color {
            enabled: bar.animate
            ColorAnimation { duration: 800 }
        }
    }
}
