import QtQuick
import QtQuick.Templates as T
import WildOS.Mail
import WildOS.UI as UI

// The formatting bar's emoji: the ones people put in mail most, eight to a
// row. Arrow keys move, Enter puts one in, Escape closes. Win+. still
// opens the full emoji panel anywhere.
ComposePopup {
    id: picker

    signal picked(string emoji)

    readonly property var emoji: [
        "😀", "😄", "😊", "🙂", "😉", "😍", "😘", "😂",
        "🤣", "😅", "😎", "🤔", "😮", "😢", "😭", "😴",
        "👍", "👎", "👏", "🙌", "🙏", "👋", "💪", "🤝",
        "❤️", "💙", "💚", "🎉", "🎂", "🎁", "⭐", "🔥",
        "✅", "❌", "⚠️", "📌", "📎", "📅", "☕", "🍀"
    ]

    // The pictures are drawn from the first time it opens, not as Mail does.
    property bool used: false

    focus: true
    onAboutToShow: used = true
    onOpened: grid.forceActiveFocus()

    contentItem: GridView {
        id: grid
        implicitWidth: cellWidth * 8
        implicitHeight: cellHeight * Math.ceil(picker.emoji.length / 8)
        cellWidth: 36
        cellHeight: 36
        interactive: false
        keyNavigationEnabled: true
        model: picker.used ? picker.emoji : []
        Accessible.role: Accessible.List
        Accessible.name: qsTr("Emoji")

        Keys.onReturnPressed: pick(currentIndex)
        Keys.onEnterPressed: pick(currentIndex)
        Keys.onSpacePressed: pick(currentIndex)

        function pick(i) {
            if (i >= 0) {
                picker.close();
                picker.picked(picker.emoji[i]);
            }
        }

        delegate: Item {
            id: cell
            required property string modelData
            required property int index
            width: grid.cellWidth
            height: grid.cellHeight
            Accessible.role: Accessible.ListItem
            Accessible.name: modelData

            Rectangle {
                anchors.fill: parent
                anchors.margins: 1
                radius: UI.Style.radiusMenuRow
                color: cellMouse.pressed ? UI.Style.surfacePressed
                    : cellMouse.containsMouse || (grid.activeFocus && grid.currentIndex === cell.index) ? UI.Style.surfaceSelected : "transparent"
            }
            Text {
                anchors.centerIn: parent
                text: cell.modelData
                font.pixelSize: 20
                font.family: "Noto Color Emoji"
            }
            MouseArea {
                id: cellMouse
                anchors.fill: parent
                hoverEnabled: true
                cursorShape: Qt.PointingHandCursor
                onClicked: grid.pick(cell.index)
            }
        }
    }
}
