import QtQuick
import WildOS.UI as UI
import "Palettes.js" as Palettes

// Sunset: a slow drive towards a setting sun, over a grid.
SaverBase {
    id: saver

    readonly property real t: time * speed
    readonly property color accent: UI.Style.systemAccent
    // A grey theme colour has no hue to take, so it keeps the classic set.
    readonly property bool themed: option("colour", "classic") === "theme" && accent.hslHue >= 0 && accent.hslSaturation >= 0.12

    function wrap(x: real, period: real): real {
        return x - period * Math.floor(x / period);
    }

    // The classic colours, or the same ones drawn in round the theme's hue.
    // The sun's glow lands on it, and the rest keep a third of their
    // distance from it, so the sun still runs from one colour to another:
    // towards yellow at its top, with the sky the other way, as a sunset's
    // colours go.
    function colour(classic: color): color {
        if (!themed) {
            return classic;
        }
        const x = Palettes.toHsl([classic.r * 255, classic.g * 255, classic.b * 255]);
        const away = wrap(x[0] - 333.3 / 360 + 0.5, 1) - 0.5;
        const turn = accent.hslHue > 60 / 360 && accent.hslHue < 240 / 360 ? -0.35 : 0.35;
        const c = Palettes.hsl(wrap(accent.hslHue + away * turn, 1), x[1], x[2]);
        return Qt.rgba(c[0] / 255, c[1] / 255, c[2] / 255, 1);
    }

    ShaderEffect {
        anchors.fill: parent
        property size size: Qt.size(width, height)
        property real unit: Math.max(1, Math.min(width, height)) / 1080
        property real road: saver.wrap(saver.t * 0.35, 1)
        property real slits: saver.wrap(saver.t * 0.08, 1)
        property real twinkle: saver.wrap(saver.t, 200 * Math.PI)
        property real hills: saver.option("hills", true) ? 1 : 0
        property color skyTop: saver.colour("#07051a")
        property color skyMiddle: saver.colour("#241048")
        property color skyLow: saver.colour("#7a2a6e")
        property color sunTop: saver.colour("#ffe07a")
        property color sunMiddle: saver.colour("#ff8f6b")
        property color sunLow: saver.colour("#ff4fa0")
        property color glow: saver.colour("#ff6fae")
        property color hill: saver.colour("#120a2c")
        property color ground: saver.colour("#0a0618")
        property color hazeNear: saver.colour("#ff5aaa")
        property color hazeFar: saver.colour("#7850ff")
        property color grid: saver.colour("#8fb5ff")
        property color horizon: saver.colour("#ff78be")
        fragmentShader: "qrc:/qt/qml/WildOS/ScreenSavers/shaders/sunset.frag.qsb"
    }
}
