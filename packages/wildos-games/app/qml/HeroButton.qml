import QtQuick
import QtQuick.Shapes
import WildOS.UI as UI

// The buttons under a game's title: Play in white, the rest as glass.
Item {
    id: button

    property real em: 8
    property string text
    property string glyph
    property bool solid: false
    property bool square: false
    property bool filled: false
    readonly property real size: 1.75 * em
    signal clicked()

    implicitWidth: square ? 4.2 * em : row.implicitWidth + (glyph.length > 0 ? 1.4 : 1.4) * size + (solid ? 1.7 : 1.4) * size
    implicitHeight: square ? 4.2 * em : label.implicitHeight + 1.24 * size
    activeFocusOnTab: true
    scale: solid && mouse.containsMouse && !UI.Style.reducedMotion ? 1.03 : 1
    Accessible.role: Accessible.Button
    Accessible.name: text
    Accessible.onPressAction: clicked()
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()
    Keys.onSpacePressed: clicked()

    Behavior on scale { NumberAnimation { duration: 150 } }

    Rectangle {
        anchors.fill: parent
        radius: button.square ? 0.8 * button.em : 0.45 * button.size
        color: button.solid ? "white" : Qt.rgba(1, 1, 1, mouse.containsMouse ? 0.24 : 0.16)
    }

    Row {
        id: row
        x: 1.4 * button.size
        anchors.verticalCenter: parent.verticalCenter
        spacing: 0.6 * button.size
        visible: !button.square

        Glyph {
            anchors.verticalCenter: parent.verticalCenter
            visible: button.glyph.length > 0
            name: button.glyph
            size: button.size
            color: button.solid ? "#0b0c10" : "white"
        }

        Txt {
            id: label
            anchors.verticalCenter: parent.verticalCenter
            em: button.em
            size: 1.75
            text: button.text
            color: button.solid ? "#0b0c10" : "white"
            font.weight: button.solid ? UI.Style.weightMedium : UI.Style.weightRegular
        }
    }

    Glyph {
        visible: button.square
        anchors.centerIn: parent
        name: button.glyph
        size: 2 * button.em
        filled: button.filled
        color: "white"
    }

    Ring {
        em: button.em
        gap: 0.14
        thickness: 0.18
        targetRadius: button.square ? 0.8 * button.em : 0.45 * button.size
        visible: button.activeFocus
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: button.clicked()
    }
}
