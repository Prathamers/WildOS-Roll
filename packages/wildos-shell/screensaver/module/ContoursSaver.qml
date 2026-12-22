import QtQuick

// Contours: map lines over ground that is slowly moving.
SaverBase {
    id: saver

    readonly property bool dark: option("colours", "light") === "dark"
    readonly property real amount: Math.max(0, Math.min(100, option("amount", 50)))

    // How far each wave has got. Wrapped here, where there are digits enough
    // for it to move smoothly after a day.
    function wave(pace: real): real {
        const x = time * speed * pace;
        return x - 2 * Math.PI * Math.floor(x / (2 * Math.PI));
    }

    ShaderEffect {
        anchors.fill: parent
        property size size: Qt.size(width, height)
        // The same map on every screen, as on one 1080 pixels high.
        property real unit: Math.max(1, Math.min(width, height)) / 1080
        property real interval: 0.21 * Math.pow(2, (50 - saver.amount) / 50)
        property vector4d waves: Qt.vector4d(saver.wave(0.05), saver.wave(-0.04), saver.wave(0.03), saver.wave(-0.06))
        property color ground: saver.dark ? "#0d1220" : "#eef1f6"
        property color ink: saver.dark ? "#a3b8f0" : "#344a80"
        fragmentShader: "qrc:/qt/qml/WildOS/ScreenSavers/shaders/contours.frag.qsb"
    }
}
