import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The date, then the event going on or the next one.
Tile {
    id: face

    required property var owner
    readonly property var event: owner.timed.find(event => event.end > owner.now)
        || owner.agenda.events.find(event => event.allDay) || null
    readonly property color colour: event && event.colour.length > 0 ? event.colour : EdgeInk.accent

    Row {
        spacing: 7

        Figure {
            id: number
            size: 30
            text: face.owner.now.getDate()
        }
        UI.Label {
            anchors.baseline: number.baseline
            width: Math.min(implicitWidth, face.width - number.width - 7)
            size: 13
            font.weight: UI.Style.weightMedium
            color: face.owner.bare ? face.owner.legibleText(face.owner.accent) : EdgeInk.accent
            text: EdgeLocale.dayName(face.owner.now.getDay(), Locale.ShortFormat)
        }
    }

    Column {
        visible: face.event !== null
        width: parent.width

        Row {
            spacing: 6

            Rectangle {
                anchors.verticalCenter: parent.verticalCenter
                width: 7
                height: 7
                radius: 3.5
                color: face.colour
            }
            UI.Label {
                width: Math.min(implicitWidth, face.width - 13)
                size: 12.5
                font.weight: UI.Style.weightMedium
                font.features: { "tnum": 1 }
                color: face.owner.legibleText(face.colour)
                text: !face.event ? "" : face.event.allDay ? qsTr("All day")
                    : face.event.start <= face.owner.now ? qsTr("Now")
                    : Qt.locale(UI.RegionFormat.time).toString(face.event.start, UI.TimeFormat.shortFormat)
            }
        }
        UI.Label {
            width: parent.width
            size: 11.5
            color: EdgeInk.ink
            text: !face.event ? "" : face.event.title.length > 0 ? face.event.title : qsTr("Untitled event")
        }
    }

    UI.Label {
        visible: face.event === null
        width: parent.width
        size: 11.5
        wrapMode: Text.WordWrap
        maximumLineCount: 2
        color: EdgeInk.sub
        text: face.owner.countText
    }
}
