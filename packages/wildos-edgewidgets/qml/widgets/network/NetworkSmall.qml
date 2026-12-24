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
        colour: face.owner.downColour
    }
    Column {
        Row {
            spacing: 4

            NetworkArrow {
                anchors.verticalCenter: parent.verticalCenter
                down: true
                colour: face.owner.downColour
            }
            UI.Label {
                size: 12.5
                font.weight: UI.Style.weightMedium
                font.features: { "tnum": 1 }
                color: EdgeInk.ink
                text: face.owner.speed(Network.down)
            }
            UI.Label {
                size: 10.5
                anchors.verticalCenter: parent.verticalCenter
                color: EdgeInk.sub
                text: qsTr("MB/s")
            }
        }
        Row {
            spacing: 4

            NetworkArrow {
                anchors.verticalCenter: parent.verticalCenter
                down: false
                colour: face.owner.sendColour
            }
            UI.Label {
                size: 12.5
                font.weight: UI.Style.weightMedium
                font.features: { "tnum": 1 }
                color: EdgeInk.ink
                text: face.owner.speed(Network.up)
            }
            UI.Label {
                size: 10.5
                anchors.verticalCenter: parent.verticalCenter
                color: EdgeInk.sub
                text: qsTr("MB/s")
            }
        }
    }
    NetworkGraph {
        width: parent.width
        height: 26
        samples: 48
        owner: face.owner
    }
}
