import QtQuick
import QtQuick.Shapes

// The Wild OS mark in its three colours.
Item {
    id: mark

    Shape {
        width: 150
        height: 150
        preferredRendererType: Shape.CurveRenderer
        transform: [
            Translate { x: -18; y: 10.5 },
            Scale { xScale: mark.width / 150; yScale: mark.height / 150 }
        ]

        component Leaf: ShapePath {
            strokeColor: "transparent"
            fillGradient: LinearGradient {
                x1: 0
                y1: 17
                x2: 0
                y2: 113
                GradientStop { position: 0; color: "#b4caff" }
                GradientStop { position: 0.5; color: "#7d97ec" }
                GradientStop { position: 1; color: "#f0a3ae" }
            }
        }

        Leaf { PathSvg { path: "M37 17 L50.34 40 L64.75 64.84 L79.16 40 L92.5 17 L105.84 40 L134.26 89 L120.76 112.28 L92.5 63.55 L64.91 111.12 L23.66 40Z" } }
        Leaf { PathSvg { path: "M148.5 17 L162 40 L148.5 63 L135 40Z" } }
    }
}
