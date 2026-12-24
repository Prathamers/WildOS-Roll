import QtQuick

Item {
    property string shape: "card"
    property string size: "regular"
    property real largeHeight: 200
    property real stackWidth
    property real stripHeight
    property bool animate
    property bool showing
    property bool editing
    property bool bare
    property string title: "Widget"
    property string iconName: "close"
    property real stripWidth: 200
    property bool available: true
    property bool online: false

    implicitHeight: 100
}
