import QtQuick
import QtQuick.Window
import WildOS.UI as UI
import org.wildos.edgewidgets

// The graphics card as a round dial of moving liquid, Cooler's Liquid face
// in small: the liquid rises with the card's temperature and the ring
// around it fills with its load. Beside it, the load and video memory.
EdgeWidget {
    id: widget

    readonly property bool strip: shape === "strip"
    readonly property bool shown: visible && Window.window !== null && Window.window.visible
    readonly property real padX: strip ? 12 : 13
    readonly property real padY: strip ? 9 : 11
    readonly property real gib: 1024 * 1024 * 1024

    title: qsTr("Graphics")
    iconName: "graphics-card"
    stripWidth: 210
    available: Graphics.available
    implicitHeight: dial.height + 2 * padY

    Uses {
        reading: Graphics
        when: widget.shown
    }

    component Label: Text {
        font.family: UI.Style.fontFamily
        font.pixelSize: 13
        font.features: ({ "tnum": 1 })
        color: EdgeInk.ink
        elide: Text.ElideRight
    }

    Row {
        x: 0
        anchors.verticalCenter: parent.verticalCenter
        width: widget.width - 2 * widget.padX
        spacing: 12

        Item {
            id: dial

            // 35 degrees reads as nearly empty and 90 as full, as on the
            // model; a little liquid always shows so the dial reads as one.
            readonly property real level: Graphics.temperature > 0 ? Math.min(1, Math.max(0.08, (Graphics.temperature - 35) / 55)) : 0.08
            readonly property real load: Graphics.usage > 0 ? Math.min(1, Graphics.usage / 100) : 0
            // The model fills the liquid down to each theme's deeper accent
            // (#3f6fe0 under #8fb4ff): as saturated, about 60% as light.
            // Qt.darker greyed it into navy.
            readonly property color deep: Qt.hsla(liquid.hslHue, Math.min(1, liquid.hslSaturation * 0.85),
                liquid.hslLightness * (EdgeInk.dark ? 0.62 : 0.72), 1)
            readonly property color ring: widget.graphicsColour
            property color liquid: Graphics.temperature > 0 ? widget.heat((Graphics.temperature - 30) / 60) : widget.graphicsColour
            property real time: 0

            anchors.verticalCenter: parent.verticalCenter
            width: widget.strip ? 72 : 92
            height: width

            onLevelChanged: canvas.requestPaint()
            onLoadChanged: canvas.requestPaint()
            onDeepChanged: canvas.requestPaint()
            onRingChanged: canvas.requestPaint()

            Behavior on liquid {
                enabled: widget.animate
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

                running: widget.animate && widget.shown
                onTriggered: {
                    since += frameTime
                    if (since >= 1 / 30) {
                        since = 0
                        dial.time = elapsedTime
                        canvas.requestPaint()
                    }
                }
            }

            Label {
                anchors.centerIn: parent
                visible: Graphics.temperature > 0
                text: qsTr("%1°").arg(Math.round(Graphics.temperature))
                font.pixelSize: Math.round(dial.width * 0.26)
                font.weight: UI.Style.weightLight
            }
        }

        Column {
            anchors.verticalCenter: parent.verticalCenter
            width: parent.width - dial.width - parent.spacing
            spacing: 3

            Row {
                height: 15
                spacing: 6

                UI.Icon {
                    anchors.verticalCenter: parent.verticalCenter
                    name: widget.iconName
                    size: 13
                    color: widget.graphicsColour
                }

                Label {
                    anchors.verticalCenter: parent.verticalCenter
                    text: widget.title
                    font.pixelSize: 12
                    font.weight: UI.Style.weightMedium
                    color: EdgeInk.sub
                }
            }

            Label {
                width: parent.width
                visible: Graphics.usage >= 0
                text: qsTr("%1%").arg(Math.round(Graphics.usage))
                font.pixelSize: widget.strip ? 23 : 27
                font.weight: UI.Style.weightLight
            }

            Label {
                width: parent.width
                visible: text.length > 0
                text: Graphics.asleep ? qsTr("Asleep")
                    : Graphics.memoryTotal > 0 ? qsTr("%1 GB used").arg((Graphics.memoryUsed / widget.gib).toLocaleString(Qt.locale(UI.RegionFormat.numeric), "f", 1))
                    : ""
                font.pixelSize: 12
                color: EdgeInk.sub
            }

            EdgeBar {
                visible: !widget.strip && !Graphics.asleep && Graphics.memoryTotal > 0
                width: parent.width
                height: 4
                value: Graphics.memoryTotal > 0 ? Graphics.memoryUsed / Graphics.memoryTotal : 0
                colour: widget.graphicsColour
                animate: widget.animate
            }
        }
    }
}
