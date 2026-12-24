import QtQuick
import QtQuick.Window
import WildOS.UI as UI
import org.wildos.edgewidgets

// Free space on each disk the person would recognise, with a bar of how
// full it is: the system disk first, then a separate home and any drives
// they mounted.
EdgeWidget {
    id: widget

    readonly property bool strip: shape === "strip"
    readonly property bool shown: visible && Window.window !== null && Window.window.visible
    readonly property real padX: strip ? 12 : 13
    readonly property real padY: strip ? 9 : 11
    readonly property real gib: 1024 * 1024 * 1024
    // A strip has room for two.
    readonly property int count: Math.min(Disks.disks.length, strip ? 2 : 4)

    function free(bytes) {
        const gigabytes = bytes / gib
        if (gigabytes >= 1000) {
            return qsTr("%1 TB free").arg((gigabytes / 1024).toLocaleString(Qt.locale(UI.RegionFormat.numeric), "f", 1))
        }
        return qsTr("%1 GB free").arg(gigabytes.toLocaleString(Qt.locale(UI.RegionFormat.numeric), "f", gigabytes < 10 ? 1 : 0))
    }

    title: qsTr("Disks")
    iconName: "drive"
    stripWidth: 220
    implicitHeight: content.height + 2 * padY

    Uses {
        reading: Disks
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

        Row {
            height: 15
            spacing: 6

            // The model's disk, a box with a shelf and a light, rather than
            // the drive icon used elsewhere.
            UI.Glyph {
                anchors.verticalCenter: parent.verticalCenter
                width: 13
                height: 13
                path: "M5 4h14a2 2 0 0 1 2 2v12a2 2 0 0 1 -2 2h-14a2 2 0 0 1 -2 -2v-12a2 2 0 0 1 2 -2zM3 14h18M7 17h.01"
                color: widget.diskColour
            }

            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: widget.title
                font.pixelSize: 12
                font.weight: UI.Style.weightMedium
                color: EdgeInk.sub
            }
        }

        // Running from the USB stick, or with only system mounts, there
        // is no disk to list.
        Label {
            visible: widget.count === 0
            width: parent.width
            text: qsTr("No disks to show")
            font.pixelSize: 12
            color: EdgeInk.sub
        }

        // By count, so new figures update the rows in place.
        Repeater {
            model: widget.count

            Column {
                id: disk

                required property int index
                readonly property var entry: Disks.disks[index] || ({ name: "", total: 0, free: 0 })

                readonly property real full: entry.total > 0 ? 1 - entry.free / entry.total : 0

                width: content.width
                spacing: widget.strip ? 4 : 6

                Item {
                    width: parent.width
                    height: 17

                    Label {
                        anchors.left: parent.left
                        anchors.right: free.left
                        anchors.rightMargin: 8
                        anchors.verticalCenter: parent.verticalCenter
                        text: disk.entry.name
                        font.weight: UI.Style.weightMedium
                    }

                    Label {
                        id: free

                        anchors.right: parent.right
                        anchors.verticalCenter: parent.verticalCenter
                        text: widget.free(disk.entry.free)
                        color: EdgeInk.sub
                    }
                }

                EdgeBar {
                    width: parent.width
                    // A strip squeezes the bars to fit two disks.
                    height: widget.strip ? 3 : 6
                    value: disk.full
                    colour: disk.full > 0.9 ? widget.dangerColour : disk.full > 0.8 ? widget.cautionColour : widget.diskColour
                    animate: widget.animate
                }
            }
        }
    }
}
