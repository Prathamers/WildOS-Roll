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
        colour: face.owner.memoryColour
    }
    Figure {
        width: parent.width
        size: 22
        text: face.owner.used
    }
    MemoryBlocks {
        width: parent.width
        height: 12
        count: 12
        owner: face.owner
    }
}
