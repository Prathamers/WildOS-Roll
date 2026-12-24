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
    }
    Figure {
        text: qsTr("%1%").arg(Math.round(Processor.usage))
    }
    EdgeGraph {
        width: parent.width
        height: 24
        values: Processor.history.slice(-48)
        moving: face.owner.animate
    }
}
