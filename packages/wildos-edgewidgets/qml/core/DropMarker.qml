import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// Where a dragged widget will land (the model's `.ph`): a card-wide slot 54
// high in a side stack, 70 wide in a strip, or a small widget's square.
Rectangle {
    property bool vertical: true
    property bool small: false

    width: vertical ? (small ? EdgeMetrics.half : EdgeMetrics.stackWidth - 2 * EdgeMetrics.padding) : small ? EdgeMetrics.stripTile : 70
    height: vertical ? (small ? EdgeMetrics.tile : 54) : EdgeMetrics.stripTile
    radius: 12
    color: Qt.alpha(UI.Style.accent, 0.14)

    DashedOutline {
        anchors.fill: parent
        radius: 12
        strokeWidth: 2
        color: UI.Style.accent
    }
}
