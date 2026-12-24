import QtQuick
import org.wildos.edgewidgets

// Blocks that fill with the share of memory in use.
Row {
    id: blocks

    required property var owner
    property int count: 24

    spacing: 2

    Repeater {
        model: blocks.count

        Rectangle {
            required property int index

            width: (blocks.width - blocks.spacing * (blocks.count - 1)) / blocks.count
            height: blocks.height
            radius: 2
            color: index < Math.round(blocks.owner.share * blocks.count) ? blocks.owner.colour : EdgeInk.track

            Behavior on color {
                enabled: blocks.owner.animate
                ColorAnimation { duration: 500 }
            }
        }
    }
}
