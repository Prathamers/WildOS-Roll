import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The cover fills the square, or sits in the corner of a bare widget, with
// the title and artist at the bottom. A click brings the player forward.
Item {
    id: face

    required property var owner

    AlbumArt {
        visible: !face.owner.pictured && face.owner.hasTrack
        width: 40
        height: 40
        radius: 8
        owner: face.owner
    }

    LevelMeter {
        anchors.right: parent.right
        visible: face.owner.hasTrack
        width: 20
        height: 16
        playing: face.owner.playing
        animate: face.owner.animate
        colour: EdgeInk.ink
    }

    FaceHeading {
        visible: !face.owner.hasTrack
        width: parent.width
        iconName: face.owner.iconName
        text: face.owner.title
    }

    Column {
        anchors.bottom: parent.bottom
        width: parent.width

        UI.Label {
            width: parent.width
            size: 12.5
            wrapMode: face.owner.hasTrack ? Text.NoWrap : Text.WordWrap
            maximumLineCount: 2
            font.weight: UI.Style.weightMedium
            color: EdgeInk.ink
            text: face.owner.trackName
        }
        UI.Label {
            width: parent.width
            visible: text.length > 0
            size: 11.5
            color: EdgeInk.sub
            text: face.owner.artistName
        }
    }

    MouseArea {
        anchors.fill: parent
        enabled: !face.owner.editing && face.owner.current !== null && face.owner.current.canRaise === true
        cursorShape: Qt.PointingHandCursor
        onClicked: face.owner.container.Raise()
    }
}
