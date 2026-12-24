import QtQuick
import QtQuick.Shapes
import org.wildos.edgewidgets

// The last minute of a reading as a line, its fill fading out away from
// it, with a bright point on the newest value. Drawn once a second one step
// wider than the graph, then slid left by that step over the second, so the
// motion costs the GPU a move and not a repaint each frame.
Item {
    id: graph

    property var values: []
    property real ceiling: 100
    property color colour: EdgeInk.accent
    // How strong the fill is beside the line; 0 for the line alone.
    property real fill: 0.42
    property bool point: true
    // Hangs from the top instead of standing on the bottom.
    property bool downward: false
    // Without motion the graph still takes each new reading, it just steps
    // instead of sliding.
    property bool moving: true

    readonly property real lineWidth: 1.6
    readonly property real step: width / Math.max(1, values.length - 2)
    readonly property real newest: values.length > 0 ? level(values[values.length - 1]) : 0

    function level(value: real): real {
        const share = Math.min(1, Math.max(0, value / ceiling));
        return downward ? 2 + share * (height - 5) : height - 2 - share * (height - 5);
    }

    function refresh(): void {
        canvas.requestPaint();
        if (moving && visible) {
            slide.restart();
        } else {
            settle();
        }
    }
    function settle(): void {
        slide.stop();
        canvas.x = -step;
        dot.level = newest;
    }

    onValuesChanged: refresh()
    onMovingChanged: {
        if (!moving) {
            settle();
        }
    }
    onColourChanged: canvas.requestPaint()
    onCeilingChanged: canvas.requestPaint()
    onWidthChanged: canvas.requestPaint()
    onHeightChanged: canvas.requestPaint()

    Item {
        anchors.fill: parent
        clip: true

        Canvas {
            id: canvas

            width: graph.width + graph.step
            height: graph.height
            onPaint: {
                const ctx = getContext("2d");
                ctx.reset();
                const values = graph.values;
                if (values.length < 2) {
                    return;
                }
                ctx.beginPath();
                for (let i = 0; i < values.length; ++i) {
                    if (i === 0) {
                        ctx.moveTo(0, graph.level(values[0]));
                    } else {
                        ctx.lineTo(i * graph.step, graph.level(values[i]));
                    }
                }
                ctx.strokeStyle = graph.colour;
                ctx.lineWidth = graph.lineWidth;
                ctx.lineJoin = "round";
                ctx.stroke();
                if (graph.fill > 0) {
                    const base = graph.downward ? 0 : height;
                    ctx.lineTo((values.length - 1) * graph.step, base);
                    ctx.lineTo(0, base);
                    ctx.closePath();
                    const fade = ctx.createLinearGradient(0, height - base, 0, base);
                    fade.addColorStop(0, Qt.alpha(graph.colour, graph.fill));
                    fade.addColorStop(1, Qt.alpha(graph.colour, 0));
                    ctx.fillStyle = fade;
                    ctx.fill();
                }
            }
        }
    }

    // The point stays at the right edge and rides the line as it slides by.
    Item {
        id: dot

        property real level: graph.newest

        visible: graph.point && graph.values.length > 1
        x: graph.width - 3
        y: level

        Shape {
            x: -8
            y: -8
            width: 16
            height: 16
            preferredRendererType: Shape.CurveRenderer

            ShapePath {
                strokeWidth: -1
                fillGradient: RadialGradient {
                    centerX: 8
                    centerY: 8
                    focalX: 8
                    focalY: 8
                    centerRadius: 8
                    GradientStop { position: 0.3; color: Qt.alpha(graph.colour, 0.75) }
                    GradientStop { position: 1; color: Qt.alpha(graph.colour, 0) }
                }
                PathRectangle { width: 16; height: 16 }
            }
        }

        Rectangle {
            x: -2.6
            y: -2.6
            width: 5.2
            height: 5.2
            radius: 2.6
            color: "#ffffff"
            // White alone would be lost on a light plate.
            border.width: EdgeInk.dark ? 0 : 1.2
            border.color: graph.colour
        }
    }

    ParallelAnimation {
        id: slide

        NumberAnimation {
            target: canvas
            property: "x"
            from: 0
            to: -graph.step
            duration: 1000
        }
        NumberAnimation {
            target: dot
            property: "level"
            from: graph.values.length > 1 ? graph.level(graph.values[graph.values.length - 2]) : graph.newest
            to: graph.newest
            duration: 1000
        }
    }
}
