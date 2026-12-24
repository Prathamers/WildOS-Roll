pragma ComponentBehavior: Bound

import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The time and date in the model's large light numbers, and up to two
// other cities the person picks (none until they do), or four in a large
// one. The strip leaves the
// cities out, as the model does. The cities are picked from the time zone
// list Settings > Time and language > Date and time uses.
EdgeWidget {
    id: widget

    title: qsTr("Clock")
    iconName: "clock"
    stripWidth: 150
    implicitHeight: topPadding + bottomPadding + column.implicitHeight

    property date now: new Date()
    property int second: now.getSeconds()
    property var cities: []

    readonly property bool twelveHour: /a/i.test(UI.TimeFormat.shortFormat.replace(/'[^']*'/g, ""))
    readonly property string marker: twelveHour ? (now.getHours() < 12 ? Qt.locale(UI.RegionFormat.time).amText : Qt.locale(UI.RegionFormat.time).pmText) : ""

    // The regional long date without its year: "Tuesday 30 November",
    // "Tuesday, November 30", "Dienstag, 30. November".
    readonly property string dateFormat: UI.RegionFormat.weekdayAndDay
    // The same with short names: "Tue 30 Nov".
    readonly property string shortDateFormat: dateFormat.replace("dddd", "ddd").replace("MMMM", "MMM")

    function dayIn(zone: string): bool {
        now;
        const hour = Number(WorldClock.timeIn(zone, "H"));
        return hour >= 7 && hour < 19;
    }
    // A day ahead or behind is said the short way world clocks say it.
    function timeIn(zone: string): string {
        now;
        const time = WorldClock.timeIn(zone, UI.TimeFormat.shortFormat);
        const day = WorldClock.dayOffset(zone);
        return day > 0 ? qsTr("%1 +1").arg(time) : day < 0 ? qsTr("%1 -1").arg(time) : time;
    }

    AppsConfig {
        id: config
        widgetId: "clock"
        onChanged: widget.cities = config.list("Cities")
    }

    smallFace: Component {
        ClockSmall {
            owner: widget
        }
    }
    largeFace: Component {
        ClockLarge {
            owner: widget
        }
    }

    Component.onCompleted: {
        cities = config.list("Cities");
        tick();
    }

    // Ticks on the second in a card that can be seen, and on the minute
    // otherwise. The time is information, not decoration, so it keeps going
    // whatever `animate` says; coming back into view catches up at once in
    // case the PC slept. A second only moves the seconds and their line: the
    // rest is worked out again when the minute turns.
    readonly property bool seconds: showing && (small || !strip)

    function tick(): void {
        const time = new Date();
        if (Math.floor(time.getTime() / 60000) !== Math.floor(now.getTime() / 60000)) {
            now = time;
        }
        second = time.getSeconds();
        const unit = seconds ? 1000 : 60000;
        ticker.interval = unit - (time.getTime() % unit) + (seconds ? 5 : 50);
        ticker.restart();
    }

    Timer {
        id: ticker
        onTriggered: widget.tick()
    }
    onSecondsChanged: tick()

    HoverHandler {
        id: hover
        enabled: !widget.editing
    }

    Column {
        id: column
        visible: widget.regular
        width: parent.width
        spacing: widget.spacing

        Row {
            spacing: 6

            UI.Label {
                id: timeLabel
                color: EdgeInk.ink
                size: widget.strip ? 30 : 36
                font.weight: UI.Style.weightLight
                font.features: { "tnum": 1 }
                lineHeight: 1.08
                text: UI.TimeFormat.withoutMarker(widget.now)
            }

            UI.Label {
                visible: widget.marker.length > 0
                anchors.baseline: timeLabel.baseline
                size: 13
                color: EdgeInk.sub
                text: widget.marker
            }

            // Hidden, with their line below, while nothing moves them on.
            UI.Label {
                visible: !widget.strip
                opacity: widget.seconds ? 1 : 0
                anchors.baseline: timeLabel.baseline
                size: 15
                font.features: { "tnum": 1 }
                color: EdgeInk.faint
                text: String(widget.second).padStart(2, "0")
            }
        }

        EdgeBar {
            visible: !widget.strip
            width: parent.width
            height: 2
            value: widget.seconds ? widget.second / 59 : 0
            colour: EdgeInk.accent
        }

        UI.Label {
            width: parent.width
            size: widget.subSize
            color: EdgeInk.sub
            text: EdgeLocale.date(widget.now, widget.dateFormat)
        }

        // Two long names take a line each.
        Flow {
            visible: !widget.strip && widget.cities.length > 0
            width: parent.width
            spacing: widget.spacing + 4

            Repeater {
                model: widget.cities.slice(0, 2)

                Row {
                    id: city
                    required property string modelData
                    readonly property bool day: widget.dayIn(modelData)
                    spacing: 3

                    UI.Icon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: city.day ? "sun" : "moon"
                        size: 11
                        color: city.day ? widget.dayColour : widget.nightColour
                    }

                    UI.Label {
                        size: 12
                        color: EdgeInk.sub
                        text: WorldClock.city(city.modelData)
                    }

                    UI.Label {
                        color: EdgeInk.ink
                        size: 12
                        font.weight: UI.Style.weightMedium
                        font.features: { "tnum": 1 }
                        text: widget.timeIn(city.modelData)
                    }
                }
            }
        }
    }

    UI.IconButton {
        anchors.right: parent.right
        anchors.top: parent.top
        anchors.rightMargin: -7
        anchors.topMargin: -5
        width: 26
        height: 26
        visible: !widget.strip && !widget.small && !widget.editing && (hover.hovered || activeFocus || pickerLoader.active)
        iconName: "cog"
        iconColor: EdgeInk.icon
        iconSize: 14
        tip: qsTr("Choose other cities")
        onClicked: widget.openPicker()
    }

    function openPicker(): void {
        pickerLoader.active = true;
        pickerLoader.item.show();
        pickerLoader.item.raise();
        pickerLoader.item.requestActivate();
    }

    Loader {
        id: pickerLoader
        active: false
        sourceComponent: ClockCityPicker {
            chosen: widget.cities
            onPicked: list => config.setList("Cities", list)
            onClosing: Qt.callLater(() => pickerLoader.active = false)
        }
    }
}
