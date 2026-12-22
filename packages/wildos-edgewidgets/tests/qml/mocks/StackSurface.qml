import QtQuick

// The layer shell's part in it, which there is none of off screen.
QtObject {
    enum Edge { Top, Bottom, Left, Right, Whole }
    property var window
    property int edge
    property bool above: false
    property bool keyboard: false
    property int exclusiveZone
    property int marginStart
    property int marginEnd
    property rect inputRect
    property bool exposed: true
}
