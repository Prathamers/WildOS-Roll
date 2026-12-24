pragma ComponentBehavior: Bound

import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// An analogue face with the time and date beside it, over up to four other
// cities.
Column {
    id: face

    required property var owner

    spacing: 10

    Row {
        width: parent.width
        spacing: 12

        ClockFace {
            id: dial
            now: face.owner.now
            second: face.owner.second
            animate: face.owner.animate
        }

        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - dial.width - parent.spacing
            spacing: 2

            Row {
                spacing: 4

                Figure {
                    id: time
                    size: face.owner.twelveHour ? 25 : 30
                    text: UI.TimeFormat.withoutMarker(face.owner.now)
                }
                UI.Label {
                    opacity: face.owner.seconds ? 1 : 0
                    anchors.baseline: time.baseline
                    size: 13
                    font.features: { "tnum": 1 }
                    color: EdgeInk.faint
                    text: String(face.owner.second).padStart(2, "0")
                }
            }
            UI.Label {
                width: parent.width
                size: face.owner.subSize
                color: EdgeInk.sub
                text: EdgeLocale.date(face.owner.now, face.owner.shortDateFormat)
                    + (face.owner.twelveHour ? " " + face.owner.marker : "")
            }
        }
    }

    Column {
        visible: face.owner.cities.length > 0
        width: parent.width
        spacing: 5

        Repeater {
            model: face.owner.cities

            Item {
                id: city
                required property string modelData
                readonly property bool day: face.owner.dayIn(modelData)

                width: parent.width
                height: name.implicitHeight

                UI.Icon {
                    id: icon
                    anchors.verticalCenter: parent.verticalCenter
                    name: city.day ? "sun" : "moon"
                    size: 12
                    color: city.day ? face.owner.dayColour : face.owner.nightColour
                }
                UI.Label {
                    id: name
                    anchors.left: icon.right
                    anchors.leftMargin: 6
                    anchors.right: there.left
                    anchors.rightMargin: 8
                    size: 12.5
                    color: EdgeInk.sub
                    text: WorldClock.city(city.modelData)
                }
                UI.Label {
                    id: there
                    anchors.right: parent.right
                    size: 12.5
                    font.weight: UI.Style.weightMedium
                    font.features: { "tnum": 1 }
                    color: EdgeInk.ink
                    text: face.owner.timeIn(city.modelData)
                }
            }
        }
    }
}
