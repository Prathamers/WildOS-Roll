import QtQuick
import WildOS.UI as UI

// The dimmed screen while a game starts.
Rectangle {
    id: screen

    property real em: 8
    property string message
    property bool shown: false

    color: Qt.rgba(5 / 255, 6 / 255, 9 / 255, 0.72)
    opacity: shown ? 1 : 0
    visible: opacity > 0
    Behavior on opacity { NumberAnimation { duration: UI.Style.reducedMotion ? 0 : 350 } }

    MouseArea {
        anchors.fill: parent
        hoverEnabled: true
        onWheel: wheel => wheel.accepted = true
    }

    Column {
        anchors.centerIn: parent
        spacing: 2.2 * screen.em

        Txt {
            anchors.horizontalCenter: parent.horizontalCenter
            em: screen.em
            size: 2.6
            font.weight: UI.Style.weightLight
            text: screen.message
            Accessible.role: Accessible.AlertMessage
        }

        Rectangle {
            id: track
            anchors.horizontalCenter: parent.horizontalCenter
            width: 30 * screen.em
            height: 0.35 * screen.em
            radius: 0.2 * screen.em
            color: Qt.rgba(1, 1, 1, 0.18)
            clip: true

            Rectangle {
                id: runner
                property real at: 0.9
                x: at * width
                width: 0.35 * track.width
                height: parent.height
                radius: parent.radius
                color: screen.runnerColour

                NumberAnimation on at {
                    running: screen.visible && !UI.Style.reducedMotion
                    loops: Animation.Infinite
                    from: -1.1
                    to: 3
                    duration: 1100
                    easing.type: Easing.InOutQuad
                }
            }
        }
    }

    property color runnerColour: "#8fb5ff"
}
