import QtQuick
import QtQuick.Window
import WildOS.UI as UI
import org.wildos.edgewidgets

// The temperatures worth watching: processor, graphics, a Wild OS cooler's
// liquid and drives. A card gives each a bar; a strip lays them out two to
// a line, without bars.
EdgeWidget {
    id: widget

    readonly property bool strip: shape === "strip"
    readonly property bool shown: visible && Window.window !== null && Window.window.visible
    readonly property real padX: strip ? 12 : 13
    readonly property real padY: strip ? 9 : 11
    // A strip has room for two lines.
    readonly property var rows: strip ? Temperatures.rows.slice(0, 4) : Temperatures.rows

    function numberColour(degrees: real): color {
        return lively ? heatText((degrees - 30) / 60) : ink;
    }

    title: qsTr("Temperatures")
    iconName: "temperature"
    stripWidth: 230
    implicitHeight: content.height + 2 * padY

    smallFace: Component {
        TemperaturesSmall {
            owner: widget
        }
    }

    Uses {
        reading: Temperatures
        when: widget.shown
    }

    component Label: Text {
        font.family: UI.Style.fontFamily
        font.pixelSize: 13
        font.features: ({ "tnum": 1 })
        color: EdgeInk.ink
        elide: Text.ElideRight
    }

    // One temperature: its name on the left, degrees on the right.
    component Reading: Item {
        required property var entry
        property color colour: EdgeInk.ink

        height: 17

        Label {
            anchors.left: parent.left
            anchors.right: degrees.left
            anchors.rightMargin: 10
            anchors.verticalCenter: parent.verticalCenter
            text: parent.entry.name
        }

        Label {
            id: degrees

            anchors.right: parent.right
            anchors.verticalCenter: parent.verticalCenter
            text: qsTr("%1°").arg(Math.round(parent.entry.degrees))
            color: parent.colour
        }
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

        Column {
            visible: !widget.strip
            width: parent.width
            spacing: 5

            // By count, so a new reading updates the rows in place and the
            // bars glide instead of being made afresh each second.
            Repeater {
                model: widget.strip ? 0 : widget.rows.length

                Column {
                    id: row

                    required property int index
                    readonly property var entry: widget.rows[index] || ({ name: "", degrees: 0 })

                    width: parent.width
                    spacing: 3

                    Reading {
                        width: parent.width
                        entry: row.entry
                        colour: widget.numberColour(row.entry.degrees)
                    }

                    // 20 degrees reads as empty and 90 as full.
                    EdgeBar {
                        width: parent.width
                        value: (row.entry.degrees - 20) / 70
                        colour: widget.heat((row.entry.degrees - 30) / 60)
                        animate: widget.animate
                    }
                }
            }
        }

        Grid {
            visible: widget.strip
            width: parent.width
            columns: 2
            rowSpacing: 3
            columnSpacing: 10

            Repeater {
                model: widget.strip ? widget.rows.length : 0

                Reading {
                    required property int index

                    width: (content.width - 10) / 2
                    entry: widget.rows[index] || ({ name: "", degrees: 0 })
                    colour: widget.numberColour(entry.degrees)
                }
            }
        }

        Label {
            visible: widget.rows.length === 0
            width: parent.width
            text: qsTr("No sensors on this PC")
            font.pixelSize: 12
            color: EdgeInk.sub
        }
    }
}
