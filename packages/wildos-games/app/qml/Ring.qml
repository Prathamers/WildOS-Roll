import QtQuick

// The white outline of the card or button in focus, drawn just outside it.
Rectangle {
    property real em: 8
    property real gap: 0.28
    property real thickness: 0.22
    property real targetRadius: 0.8 * em

    anchors.fill: parent
    anchors.margins: -(gap + thickness) * em
    radius: targetRadius + (gap + thickness) * em
    color: "transparent"
    border.width: Math.max(1, thickness * em)
    border.color: "white"
}
