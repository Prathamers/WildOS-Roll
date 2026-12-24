import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

Tile {
    id: face

    required property var owner

    FaceHeading {
        width: parent.width
        glyph: face.owner.glyph
        text: face.owner.title
        colour: face.owner.batteryColour
    }
    Figure {
        text: qsTr("%1%").arg(Math.round(Battery.level))
    }
    Row {
        spacing: 6

        BatteryShape {
            owner: face.owner
        }
        UI.Glyph {
            anchors.verticalCenter: parent.verticalCenter
            visible: face.owner.charging
            width: 14
            height: 14
            fillPath: "M13 3L5 13.5h6L10 21l8-10.5h-6z"
            color: face.owner.batteryColour
        }
    }
}
