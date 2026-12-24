import QtQuick
import QtQuick.Effects

// Cuts the corners of the item it is the layer effect of.
MultiEffect {
    id: effect

    property real radius: 14

    autoPaddingEnabled: false
    maskEnabled: true
    maskThresholdMin: 0.5
    maskSpreadAtMin: 1
    maskSource: mask

    Item {
        id: mask
        width: effect.width
        height: effect.height
        visible: false
        layer.enabled: true

        Rectangle {
            anchors.fill: parent
            radius: effect.radius
        }
    }
}
