import QtQuick
import QtQuick.Shapes
import QtQuick.Window
import WildOS.UI as UI
import org.wildos.edgewidgets

// Download and upload speed now, and the last minute of both as a
// scrolling graph: in a card download rises from a faint line and upload
// hangs below it, each to its own scale; in a strip they share one.
EdgeWidget {
    id: widget

    readonly property bool strip: shape === "strip"
    readonly property bool shown: visible && Window.window !== null && Window.window.visible
    readonly property real padX: strip ? 12 : 13
    readonly property real padY: strip ? 9 : 11
    // Network speeds are counted in decimal megabytes.
    readonly property real megabyte: 1000 * 1000

    function speed(bytes) {
        const value = bytes / megabyte
        return value.toLocaleString(Qt.locale(UI.RegionFormat.numeric), "f", value < 10 ? 1 : 0)
    }

    title: qsTr("Network")
    iconName: "network-speed"
    stripWidth: 200
    implicitHeight: content.height + 2 * padY

    Uses {
        reading: Network
        when: widget.shown
    }

    component Label: Text {
        font.family: UI.Style.fontFamily
        font.pixelSize: 13
        font.features: ({ "tnum": 1 })
        color: EdgeInk.ink
        elide: Text.ElideRight
    }

    // The model's arrows, drawn on the 24px icon grid and scaled down as
    // UI.Icon scales its own.
    component Arrow: Item {
        id: arrow

        property bool down
        property color colour: EdgeInk.sub

        width: 11
        height: 11

        Shape {
            width: 24
            height: 24
            preferredRendererType: Shape.CurveRenderer
            transform: Scale {
                xScale: arrow.width / 24
                yScale: arrow.height / 24
            }

            ShapePath {
                strokeColor: arrow.colour
                strokeWidth: 2
                fillColor: "transparent"
                capStyle: ShapePath.RoundCap
                joinStyle: ShapePath.RoundJoin

                PathSvg {
                    path: arrow.down ? "M12 5v14M6 13l6 6 6-6" : "M12 19V5M6 11l6-6 6 6"
                }
            }
        }
    }

    Column {
        id: content

        x: 0
        y: 0
        width: widget.width - 2 * widget.padX
        spacing: widget.strip ? 4 : 6

        Row {
            height: 15
            spacing: 6

            UI.Icon {
                anchors.verticalCenter: parent.verticalCenter
                name: widget.iconName
                size: 13
                color: widget.downColour
            }

            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: widget.title
                font.pixelSize: 12
                font.weight: UI.Style.weightMedium
                color: EdgeInk.sub
            }
        }

        Row {
            spacing: 14

            Row {
                spacing: 4

                Arrow {
                    anchors.verticalCenter: parent.verticalCenter
                    down: true
                    colour: widget.downColour
                }

                Label {
                    text: widget.speed(Network.down)
                    font.weight: UI.Style.weightMedium
                }
            }

            Row {
                spacing: 4

                Arrow {
                    anchors.verticalCenter: parent.verticalCenter
                    down: false
                    colour: widget.lively ? widget.upColour : EdgeInk.sub
                }

                Label {
                    text: widget.speed(Network.up)
                    font.weight: UI.Style.weightMedium
                }
            }

            Label {
                text: qsTr("MB/s")
                font.pixelSize: 12
                color: EdgeInk.sub
            }
        }

        Item {
            id: graph

            readonly property real downPeak: Network.downHistory.reduce((most, value) => Math.max(most, value), 0)
            readonly property real upPeak: Network.upHistory.reduce((most, value) => Math.max(most, value), 0)
            // The scale follows the busiest moment of the minute, never
            // under 1 MB/s so an idle line stays low.
            readonly property real downCeiling: Math.max(widget.megabyte, downPeak, widget.strip ? upPeak : 0) * 1.15
            readonly property real upCeiling: widget.strip ? downCeiling : Math.max(widget.megabyte / 2, upPeak) * 1.15

            width: parent.width
            height: widget.strip ? 26 : 44

            EdgeGraph {
                width: parent.width
                height: widget.strip ? parent.height : Math.round(parent.height * 0.68)
                values: Network.downHistory
                ceiling: graph.downCeiling
                colour: widget.downColour
                moving: widget.animate
            }

            Rectangle {
                visible: !widget.strip
                y: Math.round(parent.height * 0.68)
                width: parent.width
                height: 1
                color: EdgeInk.track
            }

            EdgeGraph {
                y: widget.strip ? 0 : Math.round(parent.height * 0.68) + 1
                width: parent.width
                height: parent.height - y
                values: Network.upHistory
                ceiling: graph.upCeiling
                colour: widget.lively ? widget.upColour : EdgeInk.sub
                downward: !widget.strip
                fill: widget.strip ? 0 : 0.42
                point: !widget.strip
                moving: widget.animate
            }
        }
    }
}
