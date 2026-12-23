import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import WildOS.Mail
import WildOS.UI as UI

// To, Cc or Bcc (MailMsCompose.dc): each address becomes a chip with the
// person's initials once a comma, Enter or Tab follows it. While an address
// is typed, suggestions open under it as in Outlook: People first, then
// anyone written to or heard from; Up and Down pick, Enter or Tab takes
// one, Escape closes them. A focus scope, so focusing the field puts the
// cursor in it.
FocusScope {
    id: field

    property string label
    property string placeholder
    property var people: []
    // Where Tab goes from here.
    property Item next: null
    readonly property string text: people.concat(input.text.trim().length > 0 ? [input.text.trim()] : []).join(", ")
    default property alias trailing: extras.data

    signal edited()

    property var suggestions: []
    property int current: 0

    function suggest() {
        const typed = input.text.trim();
        suggestions = typed.length > 0 && !/[,;]/.test(typed) ? MailEngine.suggestRecipients(typed, 8) : [];
        current = 0;
        if (suggestions.length > 0 && input.activeFocus) {
            suggestionPopup.open();
        } else {
            suggestionPopup.close();
        }
    }
    function choose(index) {
        const s = suggestions[index];
        if (!s) {
            return;
        }
        let added;
        if (s.kind === "group") {
            added = s.members;
        } else {
            // A comma in a name would split it in two at the next read.
            const name = s.name.replace(/[,;"]/g, " ").trim();
            added = [name.length > 0 && name !== s.address ? name + " <" + s.address + ">" : s.address];
        }
        people = people.concat(added.filter(a => people.indexOf(a) < 0));
        input.text = "";
        suggestions = [];
        suggestionPopup.close();
        edited();
    }

    function setText(value) {
        people = value.split(/\s*,\s*/).filter(s => s.length > 0);
        input.text = "";
    }
    function commit() {
        const parts = input.text.split(/[,;]/).map(s => s.trim()).filter(s => s.length > 0);
        if (parts.length > 0) {
            people = people.concat(parts);
            input.text = "";
            edited();
        }
    }
    function nameOf(address) {
        const m = address.match(/^\s*"?([^"<]*?)"?\s*<([^>]+)>\s*$/);
        return m && m[1].length > 0 ? m[1] : address;
    }
    function addressOf(address) {
        const m = address.match(/<([^>]+)>/);
        return m ? m[1] : address;
    }

    implicitHeight: Math.max(40, flow.implicitHeight + 12)

    MouseArea {
        anchors.fill: parent
        z: -1
        cursorShape: Qt.IBeamCursor
        onClicked: input.forceActiveFocus()
    }

    Rectangle {
        anchors.left: parent.left
        anchors.right: parent.right
        anchors.bottom: parent.bottom
        height: 1
        color: UI.Style.borderSubtle
    }

    UI.Label {
        id: caption
        x: 4
        anchors.verticalCenter: parent.verticalCenter
        width: field.label.length > 0 ? 56 : 0
        text: field.label
        size: 13
        color: UI.Style.inkMuted
    }

    Flow {
        id: flow
        anchors.left: caption.right
        anchors.leftMargin: field.label.length > 0 ? 10 : 0
        anchors.right: extras.left
        anchors.rightMargin: 10
        anchors.verticalCenter: parent.verticalCenter
        spacing: 6

        Repeater {
            model: field.people

            delegate: Rectangle {
                id: chip
                required property string modelData
                required property int index
                height: 26
                width: chipRow.implicitWidth + 9
                radius: 13
                color: UI.Style.accentChip

                Row {
                    id: chipRow
                    x: 3
                    anchors.verticalCenter: parent.verticalCenter
                    spacing: 7

                    SenderBadge {
                        anchors.verticalCenter: parent.verticalCenter
                        size: 20
                        initials: Apps.initialsOf(field.nameOf(chip.modelData))
                        colourIndex: Apps.colourOf(field.addressOf(chip.modelData))
                    }
                    UI.Label {
                        anchors.verticalCenter: parent.verticalCenter
                        text: field.nameOf(chip.modelData)
                        size: 13
                    }
                    MailIcon {
                        anchors.verticalCenter: parent.verticalCenter
                        name: "close"
                        size: 12
                        color: UI.Style.inkMuted

                        MouseArea {
                            anchors.fill: parent
                            anchors.margins: -4
                            cursorShape: Qt.PointingHandCursor
                            onClicked: {
                                const list = field.people.slice();
                                list.splice(chip.index, 1);
                                field.people = list;
                                field.edited();
                            }
                        }
                    }
                }

                UI.Tooltip {
                    visible: chipHover.hovered
                    text: field.addressOf(chip.modelData)
                }
                HoverHandler {
                    id: chipHover
                }
            }
        }

        TextInput {
            id: input
            focus: true
            // Only as wide as what is typed once there are people, so it
            // doesn't take a line of its own.
            width: Math.min(flow.width, Math.max(field.people.length > 0 ? 24 : 200, contentWidth + 16))
            height: 26
            verticalAlignment: TextInput.AlignVCenter
            color: UI.Style.ink
            selectionColor: UI.Style.textSelection
            selectedTextColor: UI.Style.ink
            font.family: UI.Style.fontFamily
            font.letterSpacing: UI.Style.tracking(UI.Style.px(13))
            font.pixelSize: UI.Style.px(13)
            clip: true
            onTextEdited: {
                if (/[,;]/.test(text)) {
                    field.commit();
                }
                field.suggest();
                field.edited();
            }
            onActiveFocusChanged: if (!activeFocus) suggestionPopup.close()
            // The text menu holds focus while it is open; what is typed so
            // far is not a whole address yet.
            onEditingFinished: if (!inputMenu.opened) field.commit()

            Text {
                visible: input.text.length === 0 && field.people.length === 0
                anchors.verticalCenter: parent.verticalCenter
                text: field.placeholder
                color: UI.Style.inkPlaceholder
                font: input.font
            }
            Keys.onReturnPressed: suggestionPopup.visible ? field.choose(field.current) : field.commit()
            Keys.onEnterPressed: suggestionPopup.visible ? field.choose(field.current) : field.commit()
            Keys.onUpPressed: function (event) {
                event.accepted = suggestionPopup.visible;
                if (suggestionPopup.visible) {
                    field.current = (field.current + field.suggestions.length - 1) % field.suggestions.length;
                }
            }
            Keys.onDownPressed: function (event) {
                event.accepted = suggestionPopup.visible;
                if (suggestionPopup.visible) {
                    field.current = (field.current + 1) % field.suggestions.length;
                }
            }
            Keys.onEscapePressed: function (event) {
                event.accepted = suggestionPopup.visible;
                suggestionPopup.close();
            }
            Keys.onTabPressed: function (event) {
                if (suggestionPopup.visible) {
                    field.choose(field.current);
                }
                field.commit();
                if (field.next) {
                    field.next.forceActiveFocus();
                    event.accepted = true;
                }
            }
            Keys.onPressed: function (event) {
                if (event.key === Qt.Key_Backspace && text.length === 0 && field.people.length > 0) {
                    field.people = field.people.slice(0, -1);
                    field.edited();
                    event.accepted = true;
                } else if (inputMenu.isMenuKey(event)) {
                    inputMenu.openAtCaret();
                    event.accepted = true;
                }
            }

            UI.TextMenu {
                id: inputMenu
                onFocusLeft: field.commit()
            }
        }
    }

    ComposePopup {
        id: suggestionPopup
        // Under the text being typed, as Outlook opens them.
        x: Math.min(flow.x + input.x - 6, field.width - width)
        y: field.height + 2
        width: Math.min(Math.max(330, field.width * 0.6), 420)
        closePolicy: T.Popup.CloseOnPressOutsideParent

        contentItem: ListView {
            id: suggestionList
            // Rows are a fixed height, so the panel is its full size the
            // moment it opens rather than growing as rows are made.
            implicitHeight: count * 44
            interactive: false
            clip: true
            model: field.suggestions
            currentIndex: field.current
            Accessible.role: Accessible.List
            Accessible.name: qsTr("Suggested people")

            delegate: Item {
                id: suggestion
                required property var modelData
                required property int index
                readonly property bool lit: field.current === index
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
                    id: badge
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
                    onEntered: field.current = suggestion.index
                    onClicked: field.choose(suggestion.index)
                }
            }
        }
    }

    Row {
        id: extras
        anchors.right: parent.right
        anchors.rightMargin: 4
        anchors.verticalCenter: parent.verticalCenter
        spacing: 12
    }
}
