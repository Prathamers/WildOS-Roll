import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// A reading in large light numbers.
UI.Label {
    size: 25
    color: EdgeInk.ink
    font.weight: UI.Style.weightLight
    font.features: { "tnum": 1 }
}
