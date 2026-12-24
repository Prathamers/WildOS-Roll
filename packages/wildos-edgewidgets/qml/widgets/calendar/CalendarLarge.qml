pragma ComponentBehavior: Bound

import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The date, the month with a dot under each day that has events, then the
// day's line and events as the regular card has them.
Column {
    id: face

    required property var owner

    spacing: 9

    Row {
        spacing: 10

        Figure {
            anchors.verticalCenter: parent.verticalCenter
            size: 34
            lineHeight: 0.9
            text: face.owner.now.getDate()
        }
        Column {
            anchors.verticalCenter: parent.verticalCenter

            UI.Label {
                size: 13
                font.weight: UI.Style.weightMedium
                color: face.owner.bare ? face.owner.legibleText(face.owner.accent) : EdgeInk.accent
                text: EdgeLocale.dayName(face.owner.now.getDay(), Locale.LongFormat)
            }
            UI.Label {
                size: face.owner.subSize
                color: EdgeInk.sub
                text: EdgeLocale.names.standaloneMonthName(face.owner.month, Locale.LongFormat) + " " + face.owner.year
            }
        }
    }

    Grid {
        id: month
        width: parent.width
        columns: 7
        rowSpacing: 2

        Repeater {
            model: 7

            UI.Label {
                required property int index
                width: month.width / 7
                horizontalAlignment: Text.AlignHCenter
                size: 10.5
                color: EdgeInk.faint
                text: EdgeLocale.dayName((face.owner.firstDay + index) % 7, Locale.NarrowFormat)
            }
        }
        Repeater {
            model: face.owner.weeks * 7

            Item {
                id: day
                required property int index
                readonly property date date: new Date(face.owner.year, face.owner.month, 1 - face.owner.lead + index)
                readonly property bool inMonth: date.getMonth() === face.owner.month
                readonly property bool today: inMonth && date.getDate() === face.owner.now.getDate()
                readonly property var marks: face.owner.agenda.marks[Qt.formatDate(date, "yyyy-MM-dd")] || []

                width: month.width / 7
                height: 20
                opacity: inMonth ? 1 : 0.35

                Rectangle {
                    visible: day.today
                    anchors.fill: parent
                    radius: 6
                    color: EdgeInk.accent
                }
                UI.Label {
                    anchors.centerIn: parent
                    size: 11.5
                    font.weight: day.today ? UI.Style.weightSemiBold : UI.Style.weightRegular
                    font.features: { "tnum": 1 }
                    color: !day.today ? EdgeInk.sub : face.owner.inkOnDark ? "#0f1530" : UI.Style.textOnAccent
                    text: day.date.getDate()
                }
                Rectangle {
                    visible: day.marks.length > 0 && !day.today
                    anchors.horizontalCenter: parent.horizontalCenter
                    anchors.bottom: parent.bottom
                    width: 3
                    height: 3
                    radius: 1.5
                    color: day.marks.length > 0 && day.marks[0].length > 0 ? day.marks[0] : EdgeInk.accent
                }
            }
        }
    }

    CalendarDayLine {
        width: parent.width
        owner: face.owner
    }

    UI.Label {
        visible: face.owner.count === 0
        width: parent.width
        size: face.owner.subSize
        color: EdgeInk.sub
        text: face.owner.countText
    }

    Column {
        visible: face.owner.count > 0
        width: parent.width
        spacing: 4

        Repeater {
            model: face.owner.shown
            delegate: face.owner.eventDelegate
        }
    }
}
