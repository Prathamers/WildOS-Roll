import QtQuick
import QtQuick.Window
import WildOS.UI as UI
import org.wildos.edgewidgets

// How busy the processor is now, the last minute as a scrolling graph and,
// in a card, a bar for each core. The heading carries its temperature.
EdgeWidget {
    id: widget

    readonly property bool strip: shape === "strip"
    readonly property bool shown: visible && Window.window !== null && Window.window.visible
    readonly property real padX: strip ? 12 : 13
    readonly property real padY: strip ? 9 : 11

    title: qsTr("Processor")
    iconName: "chip"
    stripWidth: 190
    implicitHeight: content.height + 2 * padY

    Uses {
        reading: Processor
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
                    color: EdgeInk.accent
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
                visible: Processor.temperature > 0
                text: qsTr("%1°").arg(Math.round(Processor.temperature))
                font.pixelSize: 12
                font.weight: UI.Style.weightMedium
                color: widget.lively ? widget.heatText((Processor.temperature - 35) / 55) : EdgeInk.sub

                Behavior on color {
                    enabled: widget.animate
                    ColorAnimation { duration: 800 }
                }
            }
        }

        Label {
            width: parent.width
            text: qsTr("%1%").arg(Math.round(Processor.usage))
            font.pixelSize: widget.strip ? 23 : 27
            font.weight: UI.Style.weightLight
        }

        EdgeGraph {
            width: parent.width
            height: widget.strip ? 26 : 34
            values: Processor.history
            moving: widget.animate
        }

        Row {
            id: cores

            visible: !widget.strip && Processor.cores.length > 0
            width: parent.width
            height: 22
            spacing: 3

            Repeater {
                model: Processor.cores.length

                Rectangle {
                    required property int index

                    anchors.bottom: parent.bottom
                    width: (cores.width - cores.spacing * (Processor.cores.length - 1)) / Processor.cores.length
                    height: cores.height * Math.max(8, Math.min(100, Processor.cores[index] || 0)) / 100
                    radius: 2
                    color: widget.heat(Processor.cores[index] / 100)

                    Behavior on height {
                        enabled: widget.animate
                        NumberAnimation { duration: 800; easing: UI.Style.easeOut }
                    }
                    Behavior on color {
                        enabled: widget.animate
                        ColorAnimation { duration: 800 }
                    }
                }
            }
        }
    }
}
