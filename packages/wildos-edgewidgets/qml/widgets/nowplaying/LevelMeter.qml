import QtQuick
import org.wildos.edgewidgets

// Four bars that move while something plays, and rest when it is paused.
// Decoration: they are never driven by the sound itself.
Item {
    id: meter

    property bool playing: false
    property bool animate: false
    property color colour: EdgeInk.accent
    property real t: 0

    implicitWidth: 26
    implicitHeight: 22

    FrameAnimation {
        running: meter.playing && meter.animate && meter.visible
        onTriggered: meter.t += frameTime
    }

    Repeater {
        model: 4

        Rectangle {
            required property int index
            readonly property real level: meter.playing
                ? 0.25 + 0.7 * Math.abs(Math.sin(meter.t * (2.2 + index * 0.7) + index * 1.7)) : 0.25
            x: index * meter.width / 7 * 1.9
            width: meter.width / 7
            height: meter.height * level
            y: meter.height - height
            radius: width / 2
            color: meter.colour
        }
    }
}
