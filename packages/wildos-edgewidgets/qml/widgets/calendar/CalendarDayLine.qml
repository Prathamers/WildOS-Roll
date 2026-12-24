pragma ComponentBehavior: Bound

import QtQuick
import org.wildos.edgewidgets

// The day from 08:00 to 20:00 as a line, each event a block on it in its
// calendar's colour, and a marker for now.
Rectangle {
    id: dayLine

    required property var owner

    implicitHeight: 8
    radius: 4
    color: EdgeInk.track

    Repeater {
        model: dayLine.owner.timed

        Rectangle {
            required property var modelData
            readonly property real from: dayLine.owner.along(modelData.start)
            readonly property real to: dayLine.owner.along(modelData.end)

            // Nothing to draw for one outside the line's hours.
            visible: to > from || (from > 0 && from < 1)
            x: Math.min(dayLine.width - width, from * dayLine.width)
            width: Math.max(4, (to - from) * dayLine.width)
            height: parent.height
            radius: 3
            color: modelData.colour.length > 0 ? modelData.colour : EdgeInk.accent
        }
    }

    Rectangle {
        x: dayLine.owner.along(dayLine.owner.now) * (dayLine.width - width)
        y: -3
        width: 2
        height: 14
        radius: 1
        color: EdgeInk.ink
    }
}
