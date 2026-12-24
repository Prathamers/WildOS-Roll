import QtQuick
import WildOS.UI as UI
import org.wildos.edgewidgets

// An analogue clock. The second hand sweeps while `animate` is true and
// moves once a second otherwise.
Item {
    id: face

    property date now: new Date()
    property int second: 0
    property bool animate: false
    property real sweep: second

    readonly property real minutes: now.getMinutes() + second / 60
    readonly property real hours: now.getHours() % 12 + minutes / 60

    implicitWidth: 92
    implicitHeight: 92

    // The hand moves four pixels a second at its tip, so fifteen steps are
    // as smooth as sixty and a quarter of the work.
    Timer {
        running: face.animate && face.visible
        repeat: true
        interval: 66
        onTriggered: {
            const time = new Date();
            face.sweep = time.getSeconds() + time.getMilliseconds() / 1000;
        }
        onRunningChanged: {
            if (!running) {
                face.sweep = Qt.binding(() => face.second);
            }
        }
    }

    Canvas {
        id: marks

        readonly property color ink: EdgeInk.ink

        anchors.fill: parent
        onInkChanged: requestPaint()
        onPaint: {
            const ctx = getContext("2d");
            ctx.reset();
            ctx.lineCap = "round";
            for (let i = 0; i < 60; ++i) {
                const five = i % 5 === 0;
                const angle = i / 30 * Math.PI;
                const from = width / 2 - (five ? 9 : 6);
                const to = width / 2 - 3;
                ctx.strokeStyle = Qt.alpha(ink, five ? 0.8 : 0.22);
                ctx.lineWidth = five ? 1.5 : 1;
                ctx.beginPath();
                ctx.moveTo(width / 2 + Math.sin(angle) * from, height / 2 - Math.cos(angle) * from);
                ctx.lineTo(width / 2 + Math.sin(angle) * to, height / 2 - Math.cos(angle) * to);
                ctx.stroke();
            }
        }
    }

    component Hand: Rectangle {
        property real length
        property real tail: 0

        x: (face.width - width) / 2
        y: face.height / 2 - length
        height: length + tail
        radius: width / 2
        antialiasing: true
        color: EdgeInk.ink
        transformOrigin: Item.Center
        transform: Rotation {
            origin.x: width / 2
            origin.y: length
            angle: turn
        }
        property real turn
    }

    Hand { width: 3.5; length: 22; turn: face.hours * 30 }
    Hand { width: 2.5; length: 33; tail: 7; turn: face.minutes * 6 }
    Hand { width: 1.5; length: 37; tail: 7; color: EdgeInk.accent; turn: face.sweep * 6 }

    Rectangle {
        anchors.centerIn: parent
        width: 5
        height: 5
        radius: 2.5
        color: EdgeInk.accent
    }
}
