import QtQuick
import WildOS.Mail
import WildOS.UI as UI

// The people offered while an address or an @name is typed, a contact group
// as one row. The keyboard stays with the text; whoever owns the list moves
// `current`.
ListView {
    id: list

    property var suggestions: []
    property int current: 0

    signal picked(int index)

    // Rows are a fixed height, so the panel is its full size the
    // moment it opens rather than growing as rows are made.
    implicitHeight: count * 44
    interactive: false
    clip: true
    model: suggestions
    currentIndex: current
    Accessible.role: Accessible.List
    Accessible.name: qsTr("Suggested people")

    delegate: Item {
        id: suggestion
        required property var modelData
        required property int index
        readonly property bool lit: list.current === index
        width: ListView.view.width
        height: 44
        Accessible.role: Accessible.ListItem
        Accessible.name: modelData.name + ", " + modelData.detail
        Accessible.selected: lit

        Rectangle {
            anchors.fill: parent
            radius: UI.Style.radiusMenuRow
            color: suggestionMouse.pressed ? UI.Style.surfacePressed : suggestion.lit ? UI.Style.surfaceSelected : "transparent"
        }
        SenderBadge {
            visible: suggestion.modelData.kind !== "group"
            x: 8
            anchors.verticalCenter: parent.verticalCenter
            size: 30
            initials: Apps.initialsOf(suggestion.modelData.name)
            colourIndex: Apps.colourOf(suggestion.modelData.address)
        }
        Rectangle {
            visible: suggestion.modelData.kind === "group"
            x: 8
            anchors.verticalCenter: parent.verticalCenter
            width: 30
            height: 30
            radius: 15
            color: UI.Style.accentChip
            MailIcon {
                anchors.centerIn: parent
                name: "group"
                size: 16
                color: UI.Style.accentText
            }
        }
        Column {
            x: 8 + 30 + 10
            width: parent.width - x - 10
            anchors.verticalCenter: parent.verticalCenter
            spacing: 1
            UI.Label {
                width: parent.width
                text: suggestion.modelData.name
                size: 13
                font.weight: UI.Style.weightSemiBold
                elide: Text.ElideRight
            }
            UI.Label {
                width: parent.width
                text: suggestion.modelData.detail
                size: 12
                color: UI.Style.inkMuted
                elide: Text.ElideRight
            }
        }
        MouseArea {
            id: suggestionMouse
            anchors.fill: parent
            hoverEnabled: true
            onEntered: list.current = suggestion.index
            onClicked: list.picked(suggestion.index)
        }
    }
}
