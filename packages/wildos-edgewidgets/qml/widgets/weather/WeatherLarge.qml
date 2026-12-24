pragma ComponentBehavior: Bound

import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The temperature over the sky, the next six hours where the provider has
// them, then a row for each day with its low, its high and a bar between
// them placed among the other days'.
Column {
    id: face

    required property var owner
    readonly property var forecast: owner.outlook
    readonly property real span: Math.max(1, owner.warmest - owner.coldest)

    spacing: 8

    Item {
        width: parent.width
        height: now.height

        WeatherSky {
            visible: face.owner.hasPlace && !face.owner.pictured
            anchors.right: parent.right
            condition: face.forecast.iconName
            animate: face.owner.animate && visible
        }

        Column {
            id: now
            width: parent.width

            Figure {
                visible: face.owner.hasPlace && face.forecast.ready
                size: 40
                text: face.owner.degrees
            }
            UI.Label {
                width: parent.width
                size: face.owner.subSize
                wrapMode: face.owner.hasPlace ? Text.NoWrap : Text.WordWrap
                color: EdgeInk.ink
                text: face.owner.hasPlace ? face.owner.line : qsTr("Type a place to see its weather.")
            }
        }
    }

    UI.Button {
        visible: !face.owner.hasPlace
        size: "small"
        enabled: !face.owner.editing
        text: qsTr("Choose a place")
        onClicked: face.owner.openPicker()
    }

    Row {
        id: hours
        visible: face.forecast.hours.length > 0
        width: parent.width
        topPadding: 4

        Repeater {
            model: face.forecast.hours

            Column {
                id: hour
                required property var modelData
                width: hours.width / 6

                UI.Label {
                    anchors.horizontalCenter: parent.horizontalCenter
                    width: Math.min(implicitWidth, parent.width)
                    size: 11
                    color: EdgeInk.sub
                    font.features: { "tnum": 1 }
                    text: hour.modelData.now ? qsTr("Now") : face.owner.hourText(hour.modelData.hour)
                }
                WeatherGlyph {
                    anchors.horizontalCenter: parent.horizontalCenter
                    condition: hour.modelData.iconName
                }
                UI.Label {
                    anchors.horizontalCenter: parent.horizontalCenter
                    size: 12
                    font.weight: UI.Style.weightMedium
                    font.features: { "tnum": 1 }
                    color: EdgeInk.ink
                    text: hour.modelData.temperature
                }
            }
        }
    }

    Column {
        visible: face.forecast.days.length > 0
        width: parent.width
        spacing: 5

        Repeater {
            model: face.forecast.days

            Item {
                id: day
                required property var modelData
                readonly property bool ranged: !isNaN(modelData.highest) && !isNaN(modelData.lowest)

                width: parent.width
                height: 18

                UI.Label {
                    id: name
                    anchors.verticalCenter: parent.verticalCenter
                    width: 30
                    size: 12.5
                    color: EdgeInk.ink
                    text: day.modelData.name
                }
                WeatherGlyph {
                    id: icon
                    anchors.left: name.right
                    anchors.leftMargin: 5
                    anchors.verticalCenter: parent.verticalCenter
                    condition: day.modelData.iconName
                }
                UI.Label {
                    id: low
                    anchors.left: icon.right
                    anchors.leftMargin: 5
                    anchors.verticalCenter: parent.verticalCenter
                    width: 26
                    horizontalAlignment: Text.AlignRight
                    size: 12.5
                    font.features: { "tnum": 1 }
                    color: EdgeInk.sub
                    text: day.ranged ? day.modelData.low : ""
                }
                Rectangle {
                    id: track
                    visible: day.ranged
                    anchors.left: low.right
                    anchors.leftMargin: 8
                    anchors.right: high.left
                    anchors.rightMargin: 6
                    anchors.verticalCenter: parent.verticalCenter
                    height: 4
                    radius: 2
                    color: Qt.alpha(EdgeInk.ink, 0.22)

                    Rectangle {
                        x: day.ranged ? Math.min(track.width - width, (day.modelData.lowest - face.owner.coldest) / face.span * track.width) : 0
                        width: day.ranged ? Math.max(4, (day.modelData.highest - day.modelData.lowest) / face.span * track.width) : 0
                        height: 4
                        radius: 2
                        gradient: Gradient {
                            orientation: Gradient.Horizontal
                            GradientStop { position: 0; color: face.owner.downColour }
                            GradientStop { position: 1; color: face.owner.cautionColour }
                        }
                    }
                }
                UI.Label {
                    id: high
                    anchors.right: parent.right
                    anchors.verticalCenter: parent.verticalCenter
                    width: 26
                    horizontalAlignment: Text.AlignRight
                    size: 12.5
                    font.weight: UI.Style.weightMedium
                    font.features: { "tnum": 1 }
                    color: EdgeInk.ink
                    text: day.modelData.high
                }
            }
        }
    }
}
