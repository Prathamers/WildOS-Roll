import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The dial and readings over a graph of the load.
Column {
    id: face

    required property var owner

    spacing: 8

    Row {
        width: parent.width
        spacing: 12

        GraphicsDial {
            id: dial
            width: 88
            owner: face.owner
        }
        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - dial.width - parent.spacing
            spacing: 3

            FaceHeading {
                width: parent.width
                iconName: face.owner.iconName
                text: face.owner.title
                colour: face.owner.graphicsColour
            }
            Figure {
                visible: Graphics.usage >= 0
                size: 27
                text: qsTr("%1%").arg(Math.round(Graphics.usage))
            }
            UI.Label {
                width: parent.width
                visible: text.length > 0
                size: 12
                color: EdgeInk.sub
                text: face.owner.status
            }
            EdgeBar {
                visible: !Graphics.asleep && Graphics.memoryTotal > 0
                width: parent.width
                height: 4
                value: Graphics.memoryTotal > 0 ? Graphics.memoryUsed / Graphics.memoryTotal : 0
                colour: face.owner.graphicsColour
                animate: face.owner.animate
            }
        }
    }

    EdgeGraph {
        visible: Graphics.usage >= 0
        width: parent.width
        height: 44
        values: Graphics.history
        colour: face.owner.graphicsColour
        moving: face.owner.animate
    }
}
