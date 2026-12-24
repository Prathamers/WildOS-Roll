import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// A small or large widget's heading: its icon in its own colour and its name.
// `glyph` is a path on the 24px grid, for a widget that draws its own icon.
Row {
    id: heading

    property string text
    property string iconName
    property string glyph
    property color colour: EdgeInk.accent

    spacing: 6

    UI.Icon {
        visible: heading.glyph.length === 0
        anchors.verticalCenter: parent.verticalCenter
        name: heading.iconName
        size: 13
        color: heading.colour
    }
    UI.Glyph {
        visible: heading.glyph.length > 0
        anchors.verticalCenter: parent.verticalCenter
        width: 13
        height: 13
        path: heading.glyph
        color: heading.colour
    }
    UI.Label {
        anchors.verticalCenter: parent.verticalCenter
        width: Math.min(implicitWidth, heading.width - 19)
        text: heading.text
        size: 11.5
        font.weight: UI.Style.weightMedium
        color: EdgeInk.sub
    }
}
