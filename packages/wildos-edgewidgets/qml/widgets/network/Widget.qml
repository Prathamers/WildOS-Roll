import QtQuick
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

    // In the theme's colour alone, upload is told apart by being grey.
    readonly property color sendColour: lively ? upColour : sub

    title: qsTr("Network")
    iconName: "network-speed"
    stripWidth: 200
    implicitHeight: content.height + 2 * padY

    smallFace: Component {
        NetworkSmall {
            owner: widget
        }
    }
    largeFace: Component {
        NetworkLarge {
            owner: widget
        }
    }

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

    Column {
        id: content
        visible: widget.regular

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

                NetworkArrow {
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

                NetworkArrow {
                    anchors.verticalCenter: parent.verticalCenter
                    down: false
                    colour: widget.sendColour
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

        NetworkGraph {
            width: parent.width
            height: widget.strip ? 26 : 44
            shared: widget.strip
            samples: 48
            owner: widget
        }
    }
}
