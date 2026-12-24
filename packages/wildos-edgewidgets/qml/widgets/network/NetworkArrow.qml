import QtQuick
import QtQuick.Shapes
import org.wildos.edgewidgets

// The model's arrows, drawn on the 24px icon grid and scaled down as
// UI.Icon scales its own.
Item {
    id: arrow

    property bool down
    property color colour: EdgeInk.sub

    width: 11
    height: 11

    Shape {
        width: 24
        height: 24
        preferredRendererType: Shape.CurveRenderer
        transform: Scale {
            xScale: arrow.width / 24
            yScale: arrow.height / 24
        }

        ShapePath {
            strokeColor: arrow.colour
            strokeWidth: 2
            fillColor: "transparent"
            capStyle: ShapePath.RoundCap
            joinStyle: ShapePath.RoundJoin

            PathSvg {
                path: arrow.down ? "M12 5v14M6 13l6 6 6-6" : "M12 19V5M6 11l6-6 6 6"
            }
        }
    }
}
