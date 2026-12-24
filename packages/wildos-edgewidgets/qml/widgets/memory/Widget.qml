import QtQuick
import QtQuick.Window
import WildOS.UI as UI
import org.wildos.edgewidgets

// Memory in use out of what the PC has: a row of blocks that fill in a card,
// a bar in a strip. Both turn red when nearly all of it is in use.
EdgeWidget {
    id: widget

    readonly property bool strip: shape === "strip"
    readonly property bool shown: visible && Window.window !== null && Window.window.visible
    readonly property real padX: strip ? 12 : 13
    readonly property real padY: strip ? 9 : 11
    readonly property real gib: 1024 * 1024 * 1024

    readonly property real share: Memory.total > 0 ? Memory.used / Memory.total : 0
    readonly property color colour: share > 0.85 ? dangerColour : memoryColour

    title: qsTr("Memory")
    iconName: "memory"
    stripWidth: 160
    implicitHeight: content.height + 2 * padY

    Uses {
        reading: Memory
        when: widget.shown
    }

    component Label: Text {
        font.family: UI.Style.fontFamily
        font.pixelSize: 13
        font.features: ({ "tnum": 1 })
        color: EdgeInk.ink
        elide: Text.ElideRight
    }

    Column {
        id: content

        x: 0
        y: 0
        width: widget.width - 2 * widget.padX
        spacing: widget.strip ? 4 : 6

        Item {
            width: parent.width
            height: 15

            Row {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 6

                UI.Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: widget.iconName
                    size: 13
                    color: widget.memoryColour
                }

                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: widget.title
                    font.pixelSize: 12
                    font.weight: UI.Style.weightMedium
                    color: EdgeInk.sub
                }
            }

            Label {
                anchors.right: parent.right
                anchors.verticalCenter: parent.verticalCenter
                visible: !widget.strip && Memory.total > 0
                text: qsTr("%1%").arg(Math.round(widget.share * 100))
                font.pixelSize: 12
                font.weight: UI.Style.weightMedium
                color: EdgeInk.sub
            }
        }

        Label {
            width: parent.width
            text: qsTr("%1 GB").arg((Memory.used / widget.gib).toLocaleString(Qt.locale(UI.RegionFormat.numeric), "f", 1))
            font.pixelSize: widget.strip ? 23 : 27
            font.weight: UI.Style.weightLight
        }

        // The kernel keeps some memory for itself, so the total it reports
        // is a little under what is fitted; the whole number above is the
        // figure on the box.
        Label {
            width: parent.width
            text: qsTr("of %1 GB").arg(Math.ceil(Memory.total / widget.gib))
            font.pixelSize: 12
            color: EdgeInk.sub
            visible: Memory.total > 0
        }

        EdgeBar {
            visible: widget.strip
            width: parent.width
            height: 5
            value: widget.share
            colour: widget.colour
            animate: widget.animate
        }

        Row {
            id: blocks

            readonly property int count: 24

            visible: !widget.strip
            width: parent.width
            height: 14
            spacing: 2

            Repeater {
                model: widget.strip ? 0 : blocks.count

                Rectangle {
                    required property int index

                    width: (blocks.width - blocks.spacing * (blocks.count - 1)) / blocks.count
                    height: blocks.height
                    radius: 2
                    color: index < Math.round(widget.share * blocks.count) ? widget.colour : EdgeInk.track

                    Behavior on color {
                        enabled: widget.animate
                        ColorAnimation { duration: 500 }
                    }
                }
            }
        }
    }
}
