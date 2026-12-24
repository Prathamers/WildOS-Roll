import QtQuick
import QtQuick.Shapes

// The few signs the window uses, drawn on a 24 by 24 grid.
Item {
    id: glyph

    property string name
    property real size: 16
    property bool filled: solid[name] === true
    property color color: "white"
    readonly property var solid: ({ play: true, stop: true, more: true })
    readonly property var paths: ({
        play: "M6 3.5v17a1 1 0 0 0 1.5.86l14-8.5a1 1 0 0 0 0-1.72l-14-8.5A1 1 0 0 0 6 3.5z",
        stop: "M6 4h12a2 2 0 0 1 2 2v12a2 2 0 0 1-2 2H6a2 2 0 0 1-2-2V6a2 2 0 0 1 2-2z",
        more: "M7 12a2 2 0 1 1-4 0 2 2 0 0 1 4 0zM14 12a2 2 0 1 1-4 0 2 2 0 0 1 4 0zM21 12a2 2 0 1 1-4 0 2 2 0 0 1 4 0z",
        install: "M12 3v12M7 10.5l5 5 5-5M4 20.5h16",
        heart: "M12 20.5s-8-4.9-8-11A4.6 4.6 0 0 1 12 6.6 4.6 4.6 0 0 1 20 9.500c0 6.100-8 11-8 11z",
        search: "M18 11a7 7 0 1 1-14 0 7 7 0 0 1 14 0zM20.500 20.500l-4.500-4.500"
    })

    implicitWidth: size
    implicitHeight: size

    Shape {
        width: 24
        height: 24
        preferredRendererType: Shape.CurveRenderer
        transform: Scale { xScale: glyph.size / 24; yScale: glyph.size / 24 }

        ShapePath {
            strokeColor: glyph.solid[glyph.name] === true ? "transparent" : glyph.color
            strokeWidth: 1.8
            fillColor: glyph.filled || glyph.solid[glyph.name] === true ? glyph.color : "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin
            PathSvg { path: glyph.paths[glyph.name] ?? "" }
        }
    }
}
