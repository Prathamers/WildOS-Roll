import QtQuick
import QtQuick.Window
import WildOS.UI as UI
import org.wildos.edgewidgets

// The battery's level, whether it is charging, and the time left. Only
// offered on a PC that has a battery.
EdgeWidget {
    id: widget

    readonly property bool strip: shape === "strip"
    readonly property bool shown: visible && Window.window !== null && Window.window.visible
    readonly property real padX: strip ? 12 : 13
    readonly property real padY: strip ? 9 : 11

    function duration(minutes) {
        const hours = Math.floor(minutes / 60)
        return hours > 0 ? qsTr("%1 h %2 min").arg(hours).arg(minutes % 60) : qsTr("%1 min").arg(minutes)
    }

    readonly property string status: {
        switch (Battery.state) {
        case "charging":
            return Battery.minutesLeft >= 0 ? qsTr("Charging, full in %1").arg(duration(Battery.minutesLeft)) : qsTr("Charging")
        case "discharging":
            return Battery.minutesLeft >= 0 ? qsTr("%1 left").arg(duration(Battery.minutesLeft)) : qsTr("On battery")
        case "full":
            return qsTr("Fully charged")
        case "plugged":
            return qsTr("Plugged in, not charging")
        }
        return ""
    }

    readonly property bool charging: Battery.state === "charging"

    // The model's plain battery outline.
    readonly property string glyph: "M4 7h13a2 2 0 0 1 2 2v6a2 2 0 0 1 -2 2h-13a2 2 0 0 1 -2 -2v-6a2 2 0 0 1 2 -2zM22 10.5v3"

    title: qsTr("Battery")
    iconName: "battery"
    stripWidth: 170
    available: Battery.available
    implicitHeight: content.height + 2 * padY

    smallFace: Component {
        BatterySmall {
            owner: widget
        }
    }

    Uses {
        reading: Battery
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

            UI.Glyph {
                anchors.verticalCenter: parent.verticalCenter
                width: 13
                height: 13
                path: widget.glyph
                color: widget.batteryColour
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
            spacing: 10

            Label {
                anchors.verticalCenter: parent.verticalCenter
                text: qsTr("%1%").arg(Math.round(Battery.level))
                font.pixelSize: widget.strip ? 23 : 27
                font.weight: UI.Style.weightLight
            }

            BatteryShape {
                anchors.verticalCenter: parent.verticalCenter
                owner: widget
            }

            UI.Glyph {
                anchors.verticalCenter: parent.verticalCenter
                visible: widget.charging && !widget.strip
                width: 14
                height: 14
                fillPath: "M13 3L5 13.5h6L10 21l8-10.5h-6z"
                color: widget.batteryColour
            }
        }

        Label {
            width: parent.width
            visible: text.length > 0
            text: widget.status
            font.pixelSize: 12
            color: EdgeInk.sub
        }
    }
}
