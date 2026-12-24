import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The time, the minute going by and the short date.
Tile {
    id: face

    required property var owner

    Row {
        spacing: 3

        Figure {
            id: time
            size: face.owner.twelveHour ? 22 : 28
            text: UI.TimeFormat.withoutMarker(face.owner.now)
        }
        UI.Label {
            visible: face.owner.twelveHour
            anchors.baseline: time.baseline
            size: 10.5
            color: EdgeInk.sub
            text: face.owner.marker
        }
    }

    EdgeBar {
        width: parent.width
        height: 2
        value: face.owner.seconds ? face.owner.second / 59 : 0
    }

    UI.Label {
        width: parent.width
        size: 11.5
        color: EdgeInk.sub
        text: EdgeLocale.date(face.owner.now, face.owner.shortDateFormat)
    }
}
