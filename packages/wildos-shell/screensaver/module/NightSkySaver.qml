import QtQuick

// Night sky: the Milky Way over a mountain lake, turning slowly.
SaverBase {
    id: saver

    readonly property real t: time * speed

    // The remainder that never goes negative. The shader's numbers have about
    // seven digits, which after a day of seconds is too few to move
    // smoothly, so each thing that grows is wrapped here first.
    function wrap(x: real, period: real): real {
        return x - period * Math.floor(x / period);
    }

    HeavyEffect {
        anchors.fill: parent
        small: saver.small
        property real time: saver.wrap(saver.t, 200 * Math.PI)
        property real turn: saver.wrap(3.86 + saver.t * 0.01, 2 * Math.PI)
        // One every 11 seconds, crossing in 0.9 of a second.
        property point meteor: Qt.point(saver.wrap(Math.floor((saver.t + 8.5) / 11), 512),
                                        saver.option("shootingStars", true) ? saver.wrap(saver.t + 8.5, 11) / 0.9 : 2)
        property real ripple: saver.wrap(saver.t * 0.8, 2 * Math.PI)
        property real lap: saver.wrap(saver.t * 0.5, 1024)
        property real grain: saver.wrap(saver.t, 1)
        property real lake: saver.option("lake", true) ? 1 : 0
        fragmentShader: "qrc:/qt/qml/WildOS/ScreenSavers/shaders/nightsky.frag.qsb"
    }
}
