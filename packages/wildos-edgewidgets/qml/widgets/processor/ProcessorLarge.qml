pragma ComponentBehavior: Bound

import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The regular card with a taller graph, and the three apps using the most of
// the processor, as Top apps counts them.
Column {
    id: face

    required property var owner

    spacing: 6

    Uses {
        reading: TopApps
        when: face.owner.shown
    }

    Item {
        width: parent.width
        height: heading.height

        FaceHeading {
            id: heading
            width: parent.width - degrees.width
            iconName: face.owner.iconName
            text: face.owner.title
        }
        UI.Label {
            id: degrees
            anchors.right: parent.right
            visible: Processor.temperature > 0
            size: 12
            font.weight: UI.Style.weightMedium
            color: face.owner.lively ? face.owner.heatText((Processor.temperature - 35) / 55) : EdgeInk.sub
            text: qsTr("%1°").arg(Math.round(Processor.temperature))
        }
    }
    Figure {
        size: 27
        text: qsTr("%1%").arg(Math.round(Processor.usage))
    }
    EdgeGraph {
        width: parent.width
        height: 64
        values: Processor.history
        moving: face.owner.animate
    }
    ProcessorCores {
        visible: Processor.cores.length > 0
        width: parent.width
        owner: face.owner
    }

    UI.Label {
        width: parent.width
        topPadding: 4
        size: 11.5
        font.weight: UI.Style.weightMedium
        color: EdgeInk.sub
        text: TopApps.apps.length > 0 ? qsTr("Using the most") : qsTr("Nothing busy right now")
    }
    Column {
        visible: TopApps.apps.length > 0
        width: parent.width
        spacing: 4

        // By count, so the rows stay put while their figures change.
        Repeater {
            model: TopApps.apps.length

            Item {
                id: app
                required property int index
                readonly property var entry: TopApps.apps[index] || ({ name: "", usage: 0 })

                width: parent.width
                height: name.implicitHeight

                UI.Label {
                    id: name
                    anchors.left: parent.left
                    anchors.right: usage.left
                    anchors.rightMargin: 8
                    size: 12.5
                    color: EdgeInk.ink
                    text: app.entry.name
                }
                UI.Label {
                    id: usage
                    anchors.right: parent.right
                    size: 12.5
                    font.features: { "tnum": 1 }
                    color: EdgeInk.sub
                    text: app.entry.usage < 1 ? qsTr("<1%") : qsTr("%1%").arg(Math.round(app.entry.usage))
                }
            }
        }
    }
}
