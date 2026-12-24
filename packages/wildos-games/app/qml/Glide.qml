import QtQuick
import WildOS.UI as UI

// How the rows travel: away quickly, then settling.
NumberAnimation {
    duration: UI.Style.reducedMotion ? 0 : 500
    easing.type: Easing.BezierSpline
    easing.bezierCurve: [0.2, 0.8, 0.2, 1, 1, 1]
}
