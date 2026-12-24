import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// The dial of moving liquid: its height and colour are the temperature, the
// ring round it the load.
Item {
    id: dial

    required property var owner
    // The temperature in the middle, where there is room for it.
    property bool numbered: true

    // 35 degrees reads as nearly empty and 90 as full, as on the
    // model; a little liquid always shows so the dial reads as one.
    readonly property real level: Graphics.temperature > 0 ? Math.min(1, Math.max(0.08, (Graphics.temperature - 35) / 55)) : 0.08
    readonly property real load: Graphics.usage > 0 ? Math.min(1, Graphics.usage / 100) : 0
    // The model fills the liquid down to each theme's deeper accent
    // (#3f6fe0 under #8fb4ff): as saturated, about 60% as light.
    // Qt.darker greyed it into navy.
    readonly property color deep: Qt.hsla(liquid.hslHue, Math.min(1, liquid.hslSaturation * 0.85),
        liquid.hslLightness * (EdgeInk.dark ? 0.62 : 0.72), 1)
    readonly property color ring: dial.owner.graphicsColour
    property color liquid: Graphics.temperature > 0 ? dial.owner.heat((Graphics.temperature - 30) / 60) : dial.owner.graphicsColour
    property real time: 0

    height: width

    onLevelChanged: canvas.requestPaint()
    onLoadChanged: canvas.requestPaint()
    onDeepChanged: canvas.requestPaint()
    onRingChanged: canvas.requestPaint()

    Behavior on liquid {
        enabled: dial.owner.animate
        ColorAnimation { duration: 800 }
    }

    Canvas {
        id: canvas

        anchors.fill: parent
        onPaint: {
            const ctx = getContext("2d")
            ctx.reset()
            const w = width
            const h = height
            const cx = w / 2
            const cy = h / 2
            const r = w / 2 - w * 0.05
            const inner = r - w * 0.07

            ctx.lineWidth = w * 0.045
            ctx.strokeStyle = EdgeInk.track
            ctx.beginPath()
            ctx.arc(cx, cy, r, 0, Math.PI * 2)
            ctx.stroke()

            if (dial.load > 0) {
                ctx.strokeStyle = dial.ring
                ctx.lineCap = "round"
                ctx.beginPath()
                ctx.arc(cx, cy, r, -Math.PI / 2, -Math.PI / 2 + Math.PI * 2 * dial.load)
                ctx.stroke()
            }

            ctx.save()
            ctx.beginPath()
            ctx.arc(cx, cy, inner, 0, Math.PI * 2)
            ctx.clip()
            const y0 = cy + inner * (1 - 2 * dial.level)
            // amplitude, speed, opacity and phase of the back and
            // the front wave.
            const waves = [[0.05, 1.6, 0.35, 0], [0.035, -2.3, 0.6, 2]]
            for (const [amp, speed, alpha, phase] of waves) {
                ctx.beginPath()
                ctx.moveTo(0, h)
                for (let px = 0; px <= w + 0.01; px += w / 40) {
                    ctx.lineTo(px, y0 + Math.sin(px / w * 7 + dial.time * speed + phase) * w * amp)
                }
                ctx.lineTo(w, h)
                ctx.closePath()
                const fill = ctx.createLinearGradient(0, y0, 0, h)
                fill.addColorStop(0, dial.liquid)
                fill.addColorStop(1, dial.deep)
                ctx.globalAlpha = alpha
                ctx.fillStyle = fill
                ctx.fill()
            }
            ctx.restore()
            ctx.globalAlpha = 1
        }
    }

    // About thirty frames a second is smooth for a slow swell and
    // half the work of drawing at the screen's rate.
    FrameAnimation {
        property real since: 0

        running: dial.owner.animate && dial.owner.shown && dial.visible
        onTriggered: {
            since += frameTime
            if (since >= 1 / 30) {
                since = 0
                dial.time = elapsedTime
                canvas.requestPaint()
            }
        }
    }

    Text {
        anchors.centerIn: parent
        visible: dial.numbered && Graphics.temperature > 0
        text: qsTr("%1°").arg(Math.round(Graphics.temperature))
        font.pixelSize: Math.round(dial.width * 0.26)
        font.family: UI.Style.fontFamily
        font.weight: UI.Style.weightLight
        font.features: ({ "tnum": 1 })
        color: EdgeInk.ink
    }
}
