import QtQuick
import QtQuick.Layouts
import WildOS.Videos
import WildOS.UI as UI

// A chapter in the side panel's Chapters list: where it starts and its
// title. The one playing now is lit like the video playing in the folder
// list; clicking one jumps there.
Rectangle {
    id: row

    required property var modelData
    required property int index
    readonly property bool current: index === Player.chapter

    implicitHeight: 44
    radius: UI.Style.radiusSm
    color: current ? VideosStyle.rowSelected : mouse.containsMouse ? VideosStyle.rowHover : "transparent"
    activeFocusOnTab: true
    Accessible.role: Accessible.ListItem
    Accessible.name: VideosStyle.time(modelData.time) + " " + modelData.title
    Accessible.selected: current
    Accessible.onPressAction: row.jump()
    Keys.onReturnPressed: row.jump()
    Keys.onEnterPressed: row.jump()
    Keys.onSpacePressed: row.jump()

    function jump() {
        Player.seek(modelData.time);
    }

    // Windows' list selection mark, so the chapter playing stands out
    // without reading the weight of its title.
    Rectangle {
        visible: row.current
        anchors.left: parent.left
        anchors.verticalCenter: parent.verticalCenter
        width: 3
        height: 16
        radius: 1.5
        color: UI.Style.accent
    }

    UI.FocusRing {
        anchors.margins: 0
        targetRadius: row.radius - 4
        visible: row.activeFocus
    }

    RowLayout {
        anchors.fill: parent
        anchors.leftMargin: 14
        anchors.rightMargin: 12
        spacing: 12

        UI.Label {
            id: startLabel
            // Wide enough for "1:02:03" so the titles line up.
            Layout.preferredWidth: Math.max(implicitWidth, hourWidth.advanceWidth)
            text: VideosStyle.time(row.modelData.time)
            size: 12
            font.features: { "tnum": 1 }
            color: row.current ? UI.Style.accentText : UI.Style.inkMuted

            TextMetrics {
                id: hourWidth
                font: startLabel.font
                text: Player.duration >= 3600 ? "0:00:00" : "00:00"
            }
        }
        UI.Label {
            id: title
            Layout.fillWidth: true
            // The row's own tooltip has it: this never sees the pointer.
            tipWhenTruncated: false
            text: row.modelData.title
            size: 13
            font.weight: row.current ? UI.Style.weightSemiBold : UI.Style.weightRegular
            elide: Text.ElideRight
        }
    }

    MouseArea {
        id: mouse
        anchors.fill: parent
        hoverEnabled: true
        cursorShape: Qt.PointingHandCursor
        onClicked: row.jump()
    }

    // The whole title when the panel is too narrow for it.
    UI.Tooltip {
        visible: (mouse.containsMouse || row.activeFocus) && title.truncated
        text: row.modelData.title
    }
}
