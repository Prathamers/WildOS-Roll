import QtQuick
import WildOS.UI as UI

// Text on the artwork: Albert Sans in white, sized in the window's own unit.
Text {
    property real em: 8
    property real size: 1.5

    color: "white"
    textFormat: Text.PlainText
    // The layout runs left to right in every language, and Arabic would otherwise pull away
    // from the label or picture it belongs to.
    horizontalAlignment: Text.AlignLeft
    font.family: UI.Style.fontFamily
    font.weight: UI.Style.weightRegular
    font.pixelSize: Math.max(1, em * size)
}
