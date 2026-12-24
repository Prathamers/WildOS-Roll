import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// Whichever sensor is hottest.
Tile {
    id: face

    required property var owner
    readonly property var hottest: Temperatures.rows.reduce((most, row) => !most || row.degrees > most.degrees ? row : most, null)

    FaceHeading {
        width: parent.width
        iconName: face.owner.iconName
        text: qsTr("Hottest")
    }
    Figure {
        visible: face.hottest !== null
        color: face.hottest ? face.owner.numberColour(face.hottest.degrees) : EdgeInk.ink
        text: face.hottest ? qsTr("%1°").arg(Math.round(face.hottest.degrees)) : ""
    }
    UI.Label {
        width: parent.width
        size: 11.5
        wrapMode: face.hottest ? Text.NoWrap : Text.WordWrap
        maximumLineCount: 2
        color: EdgeInk.sub
        text: face.hottest ? face.hottest.name : qsTr("No sensors on this PC")
    }
    EdgeBar {
        visible: face.hottest !== null
        width: parent.width
        value: face.hottest ? (face.hottest.degrees - 20) / 70 : 0
        colour: face.owner.heat(face.hottest ? (face.hottest.degrees - 30) / 60 : 0)
        animate: face.owner.animate
    }
}
