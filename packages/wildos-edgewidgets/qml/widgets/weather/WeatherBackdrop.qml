pragma ComponentBehavior: Bound

import QtQuick
import QtQuick.Effects
import QtQuick.Shapes
import WildOS.UI as UI
import org.wildos.edgewidgets

// The sky that fills the Weather card: a clear day, cloud, rain or a clear
// night, from the provider's condition icon, darker towards the bottom so
// the days read over it. It crossfades from one to the next and only moves
// while `animate` is true.
Item {
    id: backdrop

    property string condition: ""
    property bool animate: false
    // Off, the same skies in shades of the theme's accent.
    property bool lively: true
    // A small widget: a smaller sun and moon, nearer the corner.
    property bool small: false

    readonly property string scene: /showers|rain|storm|drizzle/.test(condition) ? "rain"
        : condition.length > 0 && !/clear|few-clouds/.test(condition) ? "cloud"
        : condition.indexOf("night") >= 0 ? "night" : "day"
    // Seconds of motion, moved on thirty times a second for falling rain and
    // ten for the rest, which drift a few pixels a second. Every step draws
    // the card again, so it takes no more of them than it needs.
    property real time: 0

    Timer {
        running: backdrop.animate
        repeat: true
        interval: backdrop.scene === "rain" ? 33 : 100
        onTriggered: backdrop.time += interval / 1000
    }

    function shade(colour: string, saturation: real): color {
        const c = Qt.color(colour);
        return lively ? c : Qt.hsla(Math.max(0, UI.Style.accent.hslHue), UI.Style.accent.hslSaturation * saturation, c.hslLightness, 1);
    }

    component Sky: Rectangle {
        property bool on: false

        anchors.fill: parent
        opacity: on ? 1 : 0
        visible: opacity > 0

        Behavior on opacity {
            NumberAnimation { duration: 800; easing.type: Easing.InOutQuad }
        }
    }

    // A soft cloud on its way across, `lead` seconds into the crossing.
    // Blurred once; only its place changes after that.
    component Cloud: Item {
        id: cloud

        property color colour: Qt.rgba(1, 1, 1, 0.4)
        property real time
        property real crossing: 40
        property real lead: 0

        x: -width + ((time + lead) % crossing) / crossing * (parent.width + width)
        height: 26

        Rectangle {
            id: shape
            anchors.fill: parent
            radius: 13
            color: cloud.colour
            visible: false
            layer.enabled: cloud.visible
        }
        MultiEffect {
            anchors.fill: parent
            source: shape
            blurEnabled: true
            blur: 1
            blurMax: 20
        }
    }

    Sky {
        on: backdrop.scene === "day"
        gradient: Gradient {
            GradientStop { position: 0; color: backdrop.shade("#2f7fe0", 0.8) }
            GradientStop { position: 0.7; color: backdrop.shade("#7cc0f4", 0.8) }
            GradientStop { position: 1; color: backdrop.shade("#f0c98a", 0.8) }
        }

        Shape {
            x: parent.width - (backdrop.small ? 43 : 60)
            y: backdrop.small ? 3 : 14
            width: 40
            height: 40
            scale: (backdrop.small ? 0.75 : 1) * (1.075 - 0.075 * Math.cos(backdrop.time * Math.PI / 5))
            preferredRendererType: Shape.CurveRenderer

            ShapePath {
                strokeWidth: -1
                fillGradient: RadialGradient {
                    centerX: 20
                    centerY: 20
                    focalX: 20
                    focalY: 20
                    centerRadius: 20
                    GradientStop { position: 0; color: backdrop.lively ? "#fff6c8" : "#ffffff" }
                    GradientStop { position: 0.45; color: backdrop.shade("#ffd65a", 1) }
                    GradientStop { position: 1; color: Qt.alpha(backdrop.shade("#ffd65a", 1), 0) }
                }
                PathRectangle { width: 40; height: 40 }
            }
        }
    }

    Sky {
        on: backdrop.scene === "cloud"
        gradient: Gradient {
            GradientStop { position: 0; color: backdrop.shade("#5b6f8c", 0.3) }
            GradientStop { position: 1; color: backdrop.shade("#93a3b8", 0.3) }
        }

        Cloud { y: 10; width: 90; time: backdrop.time; crossing: 38; lead: 26 }
        Cloud { y: 34; width: 120; time: backdrop.time; crossing: 54; lead: 20 }
        Cloud { y: 58; width: 70; time: backdrop.time; crossing: 44; lead: 33 }
    }

    Sky {
        on: backdrop.scene === "rain"
        gradient: Gradient {
            GradientStop { position: 0; color: backdrop.shade("#27324a", 0.4) }
            GradientStop { position: 1; color: backdrop.shade("#4b5a74", 0.4) }
        }

        Cloud { y: 4; width: 140; colour: Qt.rgba(190 / 255, 200 / 255, 220 / 255, 0.35); time: backdrop.time; crossing: 60; lead: 34 }

        Repeater {
            model: 34

            Rectangle {
                required property int index
                // Spread by steps that share no factor, so no pattern shows.
                readonly property real start: (index * 37 % 101) / 101
                readonly property real fall: ((backdrop.time * (1.5 + (index % 5) * 0.12) + start) % 1)

                x: (index * 61 % 113) / 113 * (parent.width + 40) - fall * 34
                y: -20 + fall * (parent.height + 20)
                width: 1
                height: 15
                rotation: 14
                antialiasing: true
                color: Qt.rgba(200 / 255, 220 / 255, 1, 0.45)
            }
        }
    }

    Sky {
        on: backdrop.scene === "night"
        gradient: Gradient {
            GradientStop { position: 0; color: backdrop.shade("#070b1f", 0.6) }
            GradientStop { position: 0.8; color: backdrop.shade("#1a2550", 0.6) }
            GradientStop { position: 1; color: backdrop.shade("#2c3a70", 0.6) }
        }

        Repeater {
            model: [[20, 18, 2.4], [70, 40, 2], [118, 14, 2.6], [150, 52, 2], [44, 62, 2], [96, 74, 2.4], [134, 88, 2], [182, 70, 2.2]]

            Rectangle {
                required property var modelData
                required property int index

                x: modelData[0]
                y: modelData[1]
                width: modelData[2]
                height: width
                radius: width / 2
                color: "#ffffff"
                opacity: 0.72 + 0.28 * Math.cos(backdrop.time * Math.PI / 3 + index)
            }
        }

        UI.BoxShadow {
            x: parent.width - (backdrop.small ? 26 : 48)
            y: backdrop.small ? 10 : 16
            width: backdrop.small ? 16 : 22
            height: width
            radius: width / 2
            surfaceColor: "#f1f3ff"
            color: Qt.rgba(200 / 255, 210 / 255, 1, 0.6)
            blurMax: 24
        }
    }

    Rectangle {
        anchors.fill: parent
        gradient: Gradient {
            GradientStop { position: 0; color: Qt.rgba(10 / 255, 12 / 255, 20 / 255, 0.1) }
            GradientStop { position: 0.3; color: Qt.rgba(10 / 255, 12 / 255, 20 / 255, 0.16) }
            GradientStop { position: 1; color: Qt.rgba(10 / 255, 12 / 255, 20 / 255, 0.62) }
        }
    }
}
