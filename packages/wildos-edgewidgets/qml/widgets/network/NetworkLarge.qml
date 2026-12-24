import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The regular card with a taller graph, and the most the last minute saw.
Column {
    id: face

    required property var owner

    spacing: 6

    FaceHeading {
        width: parent.width
        iconName: face.owner.iconName
        text: face.owner.title
        colour: face.owner.downColour
    }
    Row {
        spacing: 14

        Row {
            spacing: 4

            NetworkArrow {
                anchors.verticalCenter: parent.verticalCenter
                down: true
                colour: face.owner.downColour
            }
            UI.Label {
                size: 13
                font.weight: UI.Style.weightMedium
                font.features: { "tnum": 1 }
                color: EdgeInk.ink
                text: face.owner.speed(Network.down)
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
                size: 13
                font.weight: UI.Style.weightMedium
                font.features: { "tnum": 1 }
                color: EdgeInk.ink
                text: face.owner.speed(Network.up)
            }
        }

        UI.Label {
            anchors.verticalCenter: parent.verticalCenter
            size: 12
            color: EdgeInk.sub
            text: qsTr("MB/s")
        }
    }
    NetworkGraph {
        id: graph
        width: parent.width
        height: 84
        owner: face.owner
    }
    Item {
        width: parent.width
        height: peaks.height

        UI.Label {
            anchors.left: parent.left
            anchors.right: peaks.left
            anchors.rightMargin: 8
            size: 12
            color: EdgeInk.sub
            text: qsTr("Highest this minute")
        }
        Row {
            id: peaks
            anchors.right: parent.right
            spacing: 8

            Row {
                spacing: 4

                NetworkArrow {
                    anchors.verticalCenter: parent.verticalCenter
                    down: true
                    colour: face.owner.downColour
                }
                UI.Label {
                    size: 12
                    font.weight: UI.Style.weightMedium
                    font.features: { "tnum": 1 }
                    color: EdgeInk.ink
                    text: face.owner.speed(graph.downPeak)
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
                    size: 12
                    font.weight: UI.Style.weightMedium
                    font.features: { "tnum": 1 }
                    color: EdgeInk.ink
                    text: face.owner.speed(graph.upPeak)
                }
            }
        }
    }
}
