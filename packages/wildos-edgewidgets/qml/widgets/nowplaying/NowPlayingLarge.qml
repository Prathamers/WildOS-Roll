import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The cover as wide as the card, over the names, how far through the track
// is and larger controls.
Column {
    id: face

    required property var owner

    spacing: 8

    AlbumArt {
        width: parent.width
        height: width
        radius: 10
        owner: face.owner
    }

    Row {
        width: parent.width
        spacing: 10

        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - meter.width - parent.spacing
            spacing: 1

            UI.Label {
                width: parent.width
                size: 15
                font.weight: UI.Style.weightMedium
                color: EdgeInk.ink
                text: face.owner.trackName
            }
            UI.Label {
                width: parent.width
                visible: text.length > 0
                size: 12
                color: EdgeInk.sub
                text: face.owner.artistName
            }
        }
        LevelMeter {
            id: meter
            anchors.verticalCenter: parent.verticalCenter
            playing: face.owner.playing
            animate: face.owner.animate
            colour: face.owner.colour
        }
    }

    Column {
        visible: face.owner.length > 0
        width: parent.width
        spacing: 5

        EdgeBar {
            width: parent.width
            value: face.owner.length > 0 ? face.owner.position / face.owner.length : 0
            colour: face.owner.colour
        }
        TrackTimes {
            width: parent.width
            owner: face.owner
        }
    }

    MediaControls {
        anchors.horizontalCenter: parent.horizontalCenter
        spacing: 16
        iconSize: 20
        more: 2
        owner: face.owner
    }
}
