import QtQuick
import WildOS.UI as UI

// One row of the panel's options: a radio for the two ways a desktop can
// work, or an icon for something to do, with a title and what it does.
Rectangle {
    id: row

    property string title
    property string description
    property string iconName
    property bool choice: false
    property bool checked: false
    property bool active: false
    property bool ring: false
    property bool interactive: true

    signal tapped()

    width: parent ? parent.width : 0
    height: words.implicitHeight + 16
    radius: UI.Style.radiusSm
    color: tap.pressed ? UI.Style.surfaceControlPressed : hover.hovered || active ? UI.Style.surfaceHover
        : choice ? UI.Style.surfaceRaised : UI.Style.surfaceHoverClear

    Behavior on color {
        ColorAnimation { duration: UI.Style.hoverDuration }
    }

    Accessible.role: choice ? Accessible.RadioButton : Accessible.Button
    Accessible.name: title
    Accessible.description: description
    Accessible.checkable: choice
    Accessible.checked: checked
    Accessible.focusable: true
    Accessible.focused: ring
    Accessible.onPressAction: tapped()

    HoverHandler {
        id: hover
        enabled: row.interactive
    }

    TapHandler {
        id: tap
        enabled: row.interactive
        onTapped: row.tapped()
    }

    // Drawn as UI.RadioButton draws it.
    Rectangle {
        visible: row.choice
        x: 10
        y: 9
        width: 16
        height: 16
        radius: 8
        color: row.checked ? UI.Style.accentDot : "transparent"
        border.width: row.checked ? 5 : 1.5
        border.color: row.checked ? UI.Style.accent : UI.Style.radioRing
    }

    UI.Icon {
        visible: !row.choice
        x: 10
        anchors.verticalCenter: parent.verticalCenter
        name: row.iconName
        size: 16
        color: UI.Style.iconInk
    }

    Column {
        id: words
        x: 36
        y: 8
        width: parent.width - x - 10
        spacing: 2

        UI.Label {
            width: parent.width
            text: row.title
            size: 13
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            font.weight: row.checked ? UI.Style.weightSemiBold : UI.Style.weightMedium
        }

        UI.Label {
            visible: row.choice && row.checked
            width: parent.width
            text: qsTr("In use on this desktop")
            size: 12
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            color: UI.Style.inkStatus
        }

        UI.Label {
            visible: text.length > 0
            width: parent.width
            text: row.description
            size: 12
            wrapMode: Text.Wrap
            elide: Text.ElideNone
            color: UI.Style.inkMuted
        }
    }

    UI.FocusRing {
        visible: row.ring
        targetRadius: row.radius
    }
}
