import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// How far through the track it is, and how long it is.
Item {
    id: times

    required property var owner

    implicitHeight: elapsed.implicitHeight

    UI.Label {
        id: elapsed
        size: 11
        color: EdgeInk.sub
        font.features: { "tnum": 1 }
        text: times.owner.clock(times.owner.position)
    }
    UI.Label {
        anchors.right: parent.right
        size: 11
        color: EdgeInk.sub
        font.features: { "tnum": 1 }
        text: times.owner.clock(times.owner.length)
    }
}
