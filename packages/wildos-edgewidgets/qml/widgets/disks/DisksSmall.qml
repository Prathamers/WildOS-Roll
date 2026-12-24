import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The system disk alone.
Tile {
    id: face

    required property var owner
    readonly property var disk: Disks.disks.length > 0 ? Disks.disks[0] : null
    readonly property real full: disk && disk.total > 0 ? 1 - disk.free / disk.total : 0

    FaceHeading {
        width: parent.width
        glyph: face.owner.glyph
        text: face.owner.title
        colour: face.owner.diskColour
    }
    Figure {
        visible: face.disk !== null
        width: parent.width
        size: 22
        text: face.disk ? face.owner.amount(face.disk.free) : ""
    }
    UI.Label {
        width: parent.width
        size: 11.5
        color: EdgeInk.sub
        text: face.disk ? qsTr("free on %1").arg(face.disk.name) : qsTr("No disks to show")
    }
    EdgeBar {
        visible: face.disk !== null
        width: parent.width
        value: face.full
        colour: face.owner.fullColour(face.full)
        animate: face.owner.animate
    }
}
