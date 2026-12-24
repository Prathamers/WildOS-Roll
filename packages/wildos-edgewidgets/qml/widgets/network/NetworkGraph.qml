import QtQuick
import org.wildos.edgewidgets

// Download rising from a faint line with upload hanging below it, each to
// its own scale, or both on one.
Item {
    id: graph

    required property var owner
    // One scale for both, as in a strip, instead of a half each.
    property bool shared: false
    property int samples: 60
    readonly property var downs: Network.downHistory.slice(-samples)
    readonly property var ups: Network.upHistory.slice(-samples)

    readonly property real downPeak: downs.reduce((most, value) => Math.max(most, value), 0)
    readonly property real upPeak: ups.reduce((most, value) => Math.max(most, value), 0)
    // The scale follows the busiest moment of the minute, never
    // under 1 MB/s so an idle line stays low.
    readonly property real downCeiling: Math.max(graph.owner.megabyte, downPeak, graph.shared ? upPeak : 0) * 1.15
    readonly property real upCeiling: graph.shared ? downCeiling : Math.max(graph.owner.megabyte / 2, upPeak) * 1.15

    EdgeGraph {
        width: parent.width
        height: graph.shared ? parent.height : Math.round(parent.height * 0.68)
        values: graph.downs
        ceiling: graph.downCeiling
        colour: graph.owner.downColour
        moving: graph.owner.animate
    }

    Rectangle {
        visible: !graph.shared
        y: Math.round(parent.height * 0.68)
        width: parent.width
        height: 1
        color: EdgeInk.track
    }

    EdgeGraph {
        y: graph.shared ? 0 : Math.round(parent.height * 0.68) + 1
        width: parent.width
        height: parent.height - y
        values: graph.ups
        ceiling: graph.upCeiling
        colour: graph.owner.sendColour
        downward: !graph.shared
        fill: graph.shared ? 0 : 0.42
        point: !graph.shared
        moving: graph.owner.animate
    }
}
