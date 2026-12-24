import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

Tile {
    id: face

    required property var owner

    FaceHeading {
        width: parent.width
        iconName: face.owner.iconName
        text: face.owner.title
        colour: face.owner.graphicsColour
    }
    Row {
        width: parent.width
        spacing: face.owner.strip ? 6 : 8
        // Above the bottom edge, to sit in the middle of the room below the
        // heading.
        bottomPadding: 8

        GraphicsDial {
            id: dial
            width: face.owner.strip ? 32 : 40
            numbered: false
            owner: face.owner
        }
        Column {
            anchors.verticalCenter: dial.verticalCenter
            width: parent.width - dial.width - parent.spacing

            Figure {
                visible: Graphics.usage >= 0 && !Graphics.asleep
                size: face.owner.strip ? 17 : 19
                text: qsTr("%1%").arg(Math.round(Graphics.usage))
            }
            UI.Label {
                width: parent.width
                visible: Graphics.asleep || Graphics.temperature > 0
                size: 11.5
                color: EdgeInk.sub
                text: Graphics.asleep ? qsTr("Asleep") : qsTr("%1°").arg(Math.round(Graphics.temperature))
            }
        }
    }
}
