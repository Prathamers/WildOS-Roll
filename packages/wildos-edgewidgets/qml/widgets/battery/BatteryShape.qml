import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The model's battery: an outline with a nub, filled to the level.
Item {
    id: battery

    required property var owner

    implicitWidth: 48
    implicitHeight: 21

    Rectangle {
        id: shell

        width: 44
        height: 21
        radius: 5
        color: "transparent"
        border.width: 1.5
        border.color: EdgeInk.sub

        Rectangle {
            x: 3
            y: 3
            height: parent.height - 6
            width: (parent.width - 6) * Math.max(0, Math.min(1, Battery.level / 100))
            radius: 2
            color: Battery.level < 10 ? battery.owner.dangerColour : Battery.level < 20 ? battery.owner.cautionColour : battery.owner.batteryColour
            clip: true

            Behavior on width {
                enabled: battery.owner.animate
                NumberAnimation { duration: 800; easing: UI.Style.easeOut }
            }

            Rectangle {
                id: shimmer

                visible: shimmerMotion.running
                width: parent.width
                height: parent.height
                gradient: Gradient {
                    orientation: Gradient.Horizontal
                    GradientStop { position: 0; color: Qt.rgba(1, 1, 1, 0) }
                    GradientStop { position: 0.5; color: Qt.rgba(1, 1, 1, 0.55) }
                    GradientStop { position: 1; color: Qt.rgba(1, 1, 1, 0) }
                }

                NumberAnimation {
                    id: shimmerMotion
                    target: shimmer
                    property: "x"
                    running: battery.owner.charging && battery.owner.animate && battery.visible
                    loops: Animation.Infinite
                    from: -shimmer.width
                    to: shimmer.width
                    duration: 1800
                }
            }
        }
    }

    Rectangle {
        x: shell.width + 1
        y: 6
        width: 3
        height: 9
        topRightRadius: 2
        bottomRightRadius: 2
        color: EdgeInk.sub
    }
}
