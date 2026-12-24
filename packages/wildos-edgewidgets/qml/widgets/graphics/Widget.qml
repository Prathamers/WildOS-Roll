import QtQuick
import QtQuick.Window
import WildOS.UI as UI
import org.wildos.edgewidgets

// The graphics card as a round dial of moving liquid, Cooler's Liquid face
// in small: the liquid rises with the card's temperature and the ring
// around it fills with its load. Beside it, the load and video memory.
EdgeWidget {
    id: widget

    readonly property bool strip: shape === "strip"
    readonly property bool shown: visible && Window.window !== null && Window.window.visible
    readonly property real padX: strip ? 12 : 13
    readonly property real padY: strip ? 9 : 11
    readonly property real gib: 1024 * 1024 * 1024

    readonly property string status: Graphics.asleep ? qsTr("Asleep")
        : Graphics.memoryTotal > 0 ? qsTr("%1 GB used").arg((Graphics.memoryUsed / gib).toLocaleString(Qt.locale(UI.RegionFormat.numeric), "f", 1))
        : ""

    title: qsTr("Graphics")
    iconName: "graphics-card"
    stripWidth: 210
    available: Graphics.available
    implicitHeight: dial.height + 2 * padY

    smallFace: Component {
        GraphicsSmall {
            owner: widget
        }
    }
    largeFace: Component {
        GraphicsLarge {
            owner: widget
        }
    }

    Uses {
        reading: Graphics
        when: widget.shown
    }

    component Label: Text {
        font.family: UI.Style.fontFamily
        font.pixelSize: 13
        font.features: ({ "tnum": 1 })
        color: EdgeInk.ink
        elide: Text.ElideRight
    }

    Row {
        visible: widget.regular
        x: 0
        anchors.verticalCenter: parent.verticalCenter
        width: widget.width - 2 * widget.padX
        spacing: 12

        GraphicsDial {
            id: dial
            anchors.verticalCenter: parent.verticalCenter
            width: widget.strip ? 72 : 92
            owner: widget
        }

        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - dial.width - parent.spacing
            spacing: 3

            Row {
                height: 15
                spacing: 6

                UI.Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: widget.iconName
                    size: 13
                    color: widget.graphicsColour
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
                width: parent.width
                visible: Graphics.usage >= 0
                text: qsTr("%1%").arg(Math.round(Graphics.usage))
                font.pixelSize: widget.strip ? 23 : 27
                font.weight: UI.Style.weightLight
            }

            Label {
                width: parent.width
                visible: text.length > 0
                text: widget.status
                font.pixelSize: 12
                color: EdgeInk.sub
            }

            EdgeBar {
                visible: !widget.strip && !Graphics.asleep && Graphics.memoryTotal > 0
                width: parent.width
                height: 4
                value: Graphics.memoryTotal > 0 ? Graphics.memoryUsed / Graphics.memoryTotal : 0
                colour: widget.graphicsColour
                animate: widget.animate
            }
        }
    }
}
