import QtQuick

// Tide: open sea under a low moon.
SaverBase {
    id: saver

    // As in Night sky: what grows with time is wrapped before the shader
    // gets it, so it still moves smoothly after a day.
    function wrap(x: real, period: real): real {
        return x - period * Math.floor(x / period);
    }

    // How far wave i of the swell has come: its own pace, and the whole sea
    // coming towards the viewer.
    function wave(i: int): real {
        const pace = 1.5 * Math.pow(1.07, i) + 0.3 * Math.cos(i * 1232.399963) * Math.pow(1.18, i);
        return wrap(time * pace, 2 * Math.PI);
    }

    function waves(first: int): vector4d {
        return Qt.vector4d(wave(first), wave(first + 1), wave(first + 2), wave(first + 3));
    }

    // Each layer of the cloud's noise is 2.03 times as fine as the last, so
    // the same drift takes it that much further.
    function drift(layer: int): point {
        const far = time * Math.pow(2.03, layer);
        return Qt.point(wrap(far * 0.007, 1024), wrap(far * 0.004 * 2.3, 1024));
    }

    function drifts(first: int): vector4d {
        const a = drift(first), b = drift(first + 1);
        return Qt.vector4d(a.x, a.y, b.x, b.y);
    }

    HeavyEffect {
        anchors.fill: parent
        small: saver.small
        property real time: saver.wrap(saver.time, 200 * Math.PI)
        property real grain: saver.wrap(saver.time, 1)
        property real swell: ({ calm: 0.45, rough: 1.9 })[saver.option("sea", "normal")] || 1
        property real cloud: saver.option("cloud", true) ? 1 : 0
        property vector4d wavesA: saver.waves(0)
        property vector4d wavesB: saver.waves(4)
        property vector4d wavesC: saver.waves(8)
        property vector4d driftA: saver.drifts(0)
        property vector4d driftB: saver.drifts(2)
        property point driftC: saver.drift(4)
        fragmentShader: "qrc:/qt/qml/WildOS/ScreenSavers/shaders/tide.frag.qsb"
    }
}
