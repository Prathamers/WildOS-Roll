import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// A bar for each core, coloured by its own load.
Row {
    id: cores

    required property var owner

    height: 22
    spacing: 3

    Repeater {
        model: Processor.cores.length

        Rectangle {
            required property int index

            anchors.bottom: parent.bottom
            width: (cores.width - cores.spacing * (Processor.cores.length - 1)) / Processor.cores.length
            height: cores.height * Math.max(8, Math.min(100, Processor.cores[index] || 0)) / 100
            radius: 2
            color: cores.owner.heat(Processor.cores[index] / 100)

            Behavior on height {
                enabled: cores.owner.animate
                NumberAnimation { duration: 800; easing: UI.Style.easeOut }
            }
            Behavior on color {
                enabled: cores.owner.animate
                ColorAnimation { duration: 800 }
            }
        }
    }
}
