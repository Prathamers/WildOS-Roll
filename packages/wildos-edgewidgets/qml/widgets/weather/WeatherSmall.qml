import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The sky, or its picture in the corner of a bare widget, with the
// temperature, the place and the conditions.
Item {
    id: face

    required property var owner
    readonly property var forecast: owner.outlook

    WeatherSky {
        visible: face.owner.hasPlace && !face.owner.pictured
        anchors.right: parent.right
        anchors.rightMargin: -10
        y: -10
        scale: 0.7
        condition: face.forecast.iconName
        animate: face.owner.animate && visible
    }

    Figure {
        visible: face.owner.hasPlace && face.forecast.ready
        size: 28
        text: face.owner.degrees
    }

    Column {
        anchors.bottom: parent.bottom
        width: parent.width
        visible: face.owner.hasPlace

        UI.Label {
            width: parent.width
            size: 11.5
            color: EdgeInk.ink
            text: face.owner.placeName
        }
        UI.Label {
            width: parent.width
            visible: text.length > 0
            size: 11.5
            color: EdgeInk.sub
            text: face.forecast.ready ? face.forecast.conditions : ""
        }
    }

    // Before a place is chosen the whole square asks for one.
    Tile {
        anchors.fill: parent
        visible: !face.owner.hasPlace

        FaceHeading {
            width: parent.width
            iconName: face.owner.iconName
            text: face.owner.title
        }
        UI.Label {
            width: parent.width
            size: 12.5
            wrapMode: Text.WordWrap
            maximumLineCount: 3
            color: EdgeInk.ink
            text: qsTr("Choose a place")
        }
    }
    MouseArea {
        anchors.fill: parent
        visible: !face.owner.hasPlace
        enabled: !face.owner.editing
        cursorShape: Qt.PointingHandCursor
        onClicked: face.owner.openPicker()
    }
}
