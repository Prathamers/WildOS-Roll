import QtQuick
import WildOS.UI as UI

// A plain word that is a tab or a filter, underlined when it is the current one.
Item {
    id: tab

    property real em: 8
    property real size: 1.65
    property string text
    property bool current: false
    property bool selected: false
    property color line: "white"
    property real restOpacity: 0.62
    property real pad: 0.5
    signal clicked()

    implicitWidth: label.implicitWidth
    implicitHeight: label.implicitHeight + 2 * pad * size * em
    opacity: current || selected ? 1 : mouse.containsMouse ? 0.9 : restOpacity
    activeFocusOnTab: true
    Accessible.role: Accessible.PageTab
    Accessible.name: text
    Accessible.selected: current
    Accessible.onPressAction: clicked()
    Keys.onReturnPressed: clicked()
    Keys.onEnterPressed: clicked()
    Keys.onSpacePressed: clicked()

    Txt {
        id: label
        anchors.centerIn: parent
        em: tab.em
        size: tab.size
        text: tab.text
    }

    Rectangle {
        anchors.bottom: parent.bottom
        width: parent.width
        height: Math.max(1, 0.14 * tab.size * tab.em)
        color: tab.line
        visible: tab.current
    }

    Ring {
        em: tab.em
        targetRadius: 0.3 * tab.em
        gap: 0.35
        thickness: 0.18
        visible: tab.activeFocus || tab.selected
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: tab.clicked()
    }
}
