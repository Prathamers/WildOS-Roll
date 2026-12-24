import QtQuick
import WildOS.UI as UI

// The search field in the top bar.
Rectangle {
    id: box

    property real em: 8
    property alias text: input.text
    property alias editing: input.activeFocus
    signal edited()
    signal dismissed()
    signal confirmed()

    function take() {
        input.forceActiveFocus(Qt.ShortcutFocusReason);
        input.selectAll();
    }

    width: 26 * em
    height: 3.8 * em
    radius: 0.7 * em
    color: Qt.rgba(1, 1, 1, input.activeFocus ? 0.16 : 0.10)

    Glyph {
        id: sign
        x: 1.1 * box.em
        anchors.verticalCenter: parent.verticalCenter
        name: "search"
        size: 1.7 * box.em
        opacity: 0.7
    }

    TextInput {
        id: input
        anchors.left: sign.right
        anchors.leftMargin: 0.8 * box.em
        anchors.right: parent.right
        anchors.rightMargin: 1.1 * box.em
        anchors.verticalCenter: parent.verticalCenter
        clip: true
        color: "white"
        selectionColor: UI.Style.accent
        selectByMouse: true
        activeFocusOnTab: true
        font.family: UI.Style.fontFamily
        font.weight: UI.Style.weightRegular
        font.pixelSize: 1.5 * box.em
        Accessible.role: Accessible.EditableText
        Accessible.name: qsTr("Search your games")
        onTextEdited: box.edited()
        Keys.onEscapePressed: box.dismissed()
        Keys.onDownPressed: box.confirmed()
        Keys.onReturnPressed: box.confirmed()
        Keys.onEnterPressed: box.confirmed()
        // The arrows are the field's own while typing, not the grid's.
        Keys.onUpPressed: event => event.accepted = true

        Txt {
            anchors.verticalCenter: parent.verticalCenter
            em: box.em
            size: 1.5
            visible: input.text.length === 0 && input.preeditText.length === 0
            opacity: 0.6
            text: qsTr("Search your games")
        }
    }

    TapHandler { onTapped: input.forceActiveFocus(Qt.MouseFocusReason) }
    HoverHandler { cursorShape: Qt.IBeamCursor }
}
