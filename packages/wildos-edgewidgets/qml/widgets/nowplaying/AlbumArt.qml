import QtQuick
import QtQuick.Effects
import QtQuick.Shapes
import WildOS.UI as UI
import org.wildos.edgewidgets

// The cover of what is playing, rounded. A click brings its player forward.
Item {
    id: artBox
    required property var owner
    property real radius: 9
    property bool shadow: true
    readonly property Image art: owner.art

    UI.BoxShadow {
        anchors.fill: parent
        visible: artBox.shadow
        radius: artBox.radius
        color: Qt.rgba(0, 0, 0, 0.4)
        verticalOffset: 6
        blurMax: 16
    }

    // A track without a cover gets the model's own art: a sweep of
    // the theme's accent round a point low and left of centre.
    Shape {
        anchors.fill: parent
        visible: artBox.art.status !== Image.Ready
        preferredRendererType: Shape.CurveRenderer

        ShapePath {
            strokeWidth: -1
            fillGradient: ConicalGradient {
                centerX: artBox.width * 0.4
                centerY: artBox.height * 0.6
                angle: 240
                GradientStop { position: 0; color: artBox.owner.accent }
                GradientStop { position: 0.33; color: "#7b5cff" }
                GradientStop { position: 0.67; color: artBox.owner.accentDeep }
                GradientStop { position: 1; color: artBox.owner.accent }
            }
            PathRectangle {
                width: artBox.width
                height: artBox.height
                radius: artBox.radius
            }
        }
    }

    // Rounded like the model's tile.
    MultiEffect {
        anchors.fill: parent
        source: artBox.art
        visible: artBox.art.status === Image.Ready
        maskEnabled: true
        maskSource: artMask
    }

    Rectangle {
        id: artMask
        width: artBox.width
        height: artBox.height
        radius: artBox.radius
        visible: false
        layer.enabled: true
    }

    MouseArea {
        anchors.fill: parent
        enabled: !artBox.owner.editing && artBox.owner.current !== null && artBox.owner.current.canRaise === true
        cursorShape: Qt.PointingHandCursor
        onClicked: artBox.owner.container.Raise()
    }
}
