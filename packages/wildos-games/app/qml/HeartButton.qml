import QtQuick
import WildOS.UI as UI

// The heart in the corner of a card or cover: there under the pointer, and always on a favourite.
Item {
    id: heart

    property real em: 8
    property bool favourite: false
    property bool offered: false
    signal clicked()

    width: 3.4 * em
    height: width
    opacity: favourite || offered ? 1 : 0
    visible: opacity > 0
    Accessible.role: Accessible.Button
    Accessible.name: favourite ? qsTr("Remove from favourites") : qsTr("Add to favourites")
    Accessible.onPressAction: clicked()
    Behavior on opacity { NumberAnimation { duration: UI.Style.reducedMotion ? 0 : 120 } }

    Rectangle {
        anchors.fill: parent
        radius: width / 2
        color: Qt.rgba(7 / 255, 8 / 255, 11 / 255, mouse.containsMouse ? 0.85 : 0.6)
    }

    Glyph {
        anchors.centerIn: parent
        name: "heart"
        size: 1.8 * heart.em
        filled: heart.favourite
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        onClicked: heart.clicked()
    }
}
