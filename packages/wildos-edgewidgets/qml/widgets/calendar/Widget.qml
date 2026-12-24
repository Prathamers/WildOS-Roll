pragma ComponentBehavior: Bound

import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// Today in Calendar (Wild OS Mail): the big date number and weekday, how
// many events there are, the working day as a line with the events on it,
// then each event's time and name and how long until the next one.
// The strip puts the date beside two events. A click on an event opens it
// in Calendar; anywhere else opens Calendar at today.
EdgeWidget {
    id: widget

    readonly property int most: strip ? 2 : 4

    title: qsTr("Calendar")
    iconName: "calendar"
    available: events.available
    stripWidth: 250
    implicitHeight: topPadding + bottomPadding + column.implicitHeight

    property date now: new Date()

    TodayEvents {
        id: events
        markFrom: widget.gridStart
        markDays: widget.large ? widget.weeks * 7 : 0
    }

    // The month the large card shows: whole weeks from the regional first day
    // of the week, as many as the month touches.
    readonly property int firstDay: Qt.locale(UI.RegionFormat.time).firstDayOfWeek
    readonly property int year: now.getFullYear()
    readonly property int month: now.getMonth()
    readonly property int lead: (new Date(year, month, 1).getDay() - firstDay + 7) % 7
    readonly property int weeks: Math.ceil((lead + new Date(year, month + 1, 0).getDate()) / 7)
    readonly property date gridStart: new Date(year, month, 1 - lead)
    readonly property alias agenda: events

    smallFace: Component {
        CalendarSmall {
            owner: widget
        }
    }
    largeFace: Component {
        CalendarLarge {
            owner: widget
        }
    }

    // The date turns over at midnight; the minute tick is what moves it.
    Timer {
        running: true
        interval: 60000 - (Date.now() % 60000) + 50
        onTriggered: {
            widget.now = new Date();
            interval = 60000 - (widget.now.getTime() % 60000) + 50;
            restart();
        }
    }
    onAnimateChanged: {
        if (animate) {
            now = new Date();
        }
    }

    readonly property int count: events.events.length
    readonly property var shown: events.events.slice(0, most)
    readonly property var timed: events.events.filter(event => !event.allDay)
    // The first event still to start gets the countdown.
    readonly property var next: timed.find(event => event.start > now) || null

    // The line under the date runs from 08:00 to 20:00.
    readonly property int dayStart: 8
    readonly property int dayEnd: 20
    function along(time: date): real {
        const midnight = new Date(now.getFullYear(), now.getMonth(), now.getDate());
        // By the clock, so an hour changing that night moves nothing.
        const hours = time < midnight ? 0 : time.getDate() !== now.getDate() ? 24 : time.getHours() + time.getMinutes() / 60;
        return Math.max(0, Math.min(1, (hours - dayStart) / (dayEnd - dayStart)));
    }
    function until(start: date): string {
        const minutes = Math.max(1, Math.ceil((start.getTime() - now.getTime()) / 60000));
        const hours = Math.floor(minutes / 60);
        return hours === 0 ? qsTr("in %1 min").arg(minutes)
            : minutes % 60 === 0 ? qsTr("in %1 h").arg(hours) : qsTr("in %1 h %2 min").arg(hours).arg(minutes % 60);
    }

    readonly property string countText: !events.ready ? qsTr("Looking at today")
        : count === 0 ? qsTr("Nothing planned today")
        : count === 1 ? qsTr("1 event today") : qsTr("%1 events today").arg(count)

    MouseArea {
        x: -widget.leftPadding
        y: -widget.topPadding
        width: widget.width
        height: widget.height
        enabled: !widget.editing
        cursorShape: Qt.PointingHandCursor
        onClicked: events.open()
    }

    // The card: date and weekday over the events.
    Column {
        id: column
        visible: widget.regular && !widget.strip
        width: parent.width
        spacing: widget.spacing

        Row {
            spacing: 10

            UI.Label {
                color: EdgeInk.ink
                anchors.verticalCenter: parent.verticalCenter
                size: 34
                font.weight: UI.Style.weightLight
                font.features: { "tnum": 1 }
                lineHeight: 0.9
                text: widget.now.getDate()
            }

            Column {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 0

                UI.Label {
                    color: widget.bare ? widget.legibleText(widget.accent) : EdgeInk.accent
                    size: 13
                    font.weight: UI.Style.weightMedium
                    text: EdgeLocale.dayName(widget.now.getDay(), Locale.LongFormat)
                }
                UI.Label {
                    size: widget.subSize
                    color: EdgeInk.sub
                    text: widget.countText
                }
            }
        }

        CalendarDayLine {
            width: parent.width
            owner: widget
        }

        Repeater {
            model: widget.regular && !widget.strip ? widget.shown : []
            delegate: eventLine
        }
    }

    // The strip: the card's date line on the left, two events beside it.
    Row {
        visible: widget.regular && widget.strip
        width: parent.width
        height: parent.height
        spacing: 14

        Row {
            id: stripDate
            anchors.verticalCenter: parent.verticalCenter
            spacing: 10

            UI.Label {
                id: stripNumber
                color: EdgeInk.ink
                anchors.verticalCenter: parent.verticalCenter
                size: 34
                font.weight: UI.Style.weightLight
                font.features: { "tnum": 1 }
                lineHeight: 0.9
                text: widget.now.getDate()
            }

            Column {
                anchors.verticalCenter: parent.verticalCenter
                // With events beside it the line gives way to them, as the
                // model's does; without any it takes the room.
                width: widget.count > 0 ? Math.round(widget.availableWidth * 0.34)
                    : widget.availableWidth - stripNumber.width - parent.spacing
                spacing: 0

                UI.Label {
                    color: widget.bare ? widget.legibleText(widget.accent) : EdgeInk.accent
                    width: parent.width
                    size: 13
                    font.weight: UI.Style.weightMedium
                    text: EdgeLocale.dayName(widget.now.getDay(), Locale.LongFormat)
                }
                UI.Label {
                    width: parent.width
                    size: widget.subSize
                    color: EdgeInk.sub
                    text: widget.countText
                }
            }
        }

        Column {
            visible: widget.count > 0
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - stripDate.width - parent.spacing
            spacing: widget.spacing + 2

            Repeater {
                model: widget.regular && widget.strip ? widget.shown : []
                delegate: eventLine
            }
        }
    }

    readonly property Component eventDelegate: eventLine

    Component {
        id: eventLine

        Item {
            id: line
            required property var modelData
            width: parent ? parent.width : 0
            // The model sets these rows at 1.5 line height.
            height: Math.max(when.implicitHeight, name.implicitHeight, Math.round(UI.Style.px(12.5) * 1.5))

            // The event's calendar's colour, as Calendar shows it.
            readonly property color colour: modelData.colour.length > 0 ? modelData.colour : EdgeInk.accent
            readonly property bool past: !modelData.allDay && modelData.end <= widget.now
            readonly property bool current: !modelData.allDay && !past && modelData.start <= widget.now

            opacity: past && !widget.strip ? 0.5 : 1

            Rectangle {
                visible: widget.strip
                width: 3
                height: parent.height
                radius: 2
                color: line.colour
            }
            Rectangle {
                visible: !widget.strip
                anchors.verticalCenter: parent.verticalCenter
                width: 7
                height: 7
                radius: 3.5
                color: line.colour
            }

            UI.Label {
                id: when
                x: widget.strip ? 11 : 15
                anchors.baseline: name.baseline
                size: 12.5
                color: EdgeInk.sub
                font.features: { "tnum": 1 }
                text: line.modelData.allDay ? qsTr("All day") : Qt.locale(UI.RegionFormat.time).toString(line.modelData.start, UI.TimeFormat.shortFormat)
            }

            UI.Label {
                id: name
                color: EdgeInk.ink
                anchors.left: when.right
                anchors.leftMargin: 8
                anchors.right: parent.right
                anchors.rightMargin: soon.visible ? soon.implicitWidth + 6 : 0
                size: 12.5
                text: line.modelData.title.length > 0 ? line.modelData.title : qsTr("Untitled event")
            }

            UI.Label {
                id: soon
                visible: !widget.strip && text.length > 0
                anchors.right: parent.right
                anchors.baseline: name.baseline
                size: 12.5
                font.weight: UI.Style.weightMedium
                font.features: { "tnum": 1 }
                color: widget.legibleText(line.colour)
                text: line.current ? qsTr("Now")
                    : widget.next !== null && widget.next.key === line.modelData.key && line.modelData.start > widget.now ? widget.until(line.modelData.start) : ""
            }

            MouseArea {
                anchors.fill: parent
                enabled: !widget.editing
                cursorShape: Qt.PointingHandCursor
                onClicked: events.open(line.modelData.key)
            }
        }
    }
}
