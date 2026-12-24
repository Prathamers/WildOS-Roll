import QtQuick
import QtQuick.Layouts
import QtQuick.Templates as T
import WildOS.UI as UI

// One row in a detail page list: an icon, a name and a status line. The row
// in use is tinted like the design's highlighted notification. Rows can open
// to show buttons or a password field underneath, which WildOS.UI's ListRow
// does not do, so this one stays local on the shared tokens. It opens as
// UI.Expander does: the row takes its full height at once and the details
// slide down from under the head, so the list is not laid out again on
// every frame.
FocusScope {
    id: row

    property string title
    property string subtitle
    property bool active: false
    property bool expanded: false
    property Component icon
    default property alias details: detailsColumn.data

    signal clicked()
    signal rightClicked()

    // Stays true while the details slide away.
    property bool open: false
    readonly property real detailsHeight: detailsColumn.implicitHeight + 12

    implicitHeight: head.height + (open ? detailsHeight : 0)

    function play(animated) {
        opening.stop();
        closing.stop();
        if (expanded) {
            open = true;
            if (animated) {
                slide.y = -detailsHeight;
                detailsColumn.opacity = 0;
                opening.start();
            } else {
                slide.y = 0;
                detailsColumn.opacity = 1;
            }
        } else if (animated && open) {
            closing.start();
        } else {
            open = false;
        }
    }
    onExpandedChanged: play(visible)
    Component.onCompleted: play(false)

    ParallelAnimation {
        id: opening
        NumberAnimation { target: slide; property: "y"; to: 0; duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
        NumberAnimation { target: detailsColumn; property: "opacity"; to: 1; duration: UI.Style.motionNormal; easing: UI.Style.easeOut }
    }
    SequentialAnimation {
        id: closing
        ParallelAnimation {
            NumberAnimation { target: slide; property: "y"; to: -row.detailsHeight; duration: UI.Style.motionFast; easing.type: UI.Style.easeExit }
            NumberAnimation { target: detailsColumn; property: "opacity"; to: 0; duration: UI.Style.motionFast; easing.type: UI.Style.easeExit }
        }
        PropertyAction { target: row; property: "open"; value: false }
    }

    Rectangle {
        anchors.fill: parent
        radius: UI.Style.radiusMd
        // Fades in on hover and clears at once, so moving along a list
        // never lights two items. It comes before the colour so it sees
        // the change in hover first.
        Behavior on color {
            enabled: head.hovered
            ColorAnimation { duration: UI.Style.hoverDuration }
        }
        color: row.active ? UI.Style.accentSoft
            : head.down ? UI.Style.surfacePressed
            : head.hovered || row.expanded ? UI.Style.surfaceHover : UI.Style.surfaceHoverClear
        border.width: row.active ? 1 : 0
        border.color: UI.Style.accentBorder
    }

    T.AbstractButton {
        id: head
        width: parent.width
        height: Math.max(52, texts.implicitHeight + 16)
        padding: 0
        hoverEnabled: true
        focus: true
        focusPolicy: Qt.StrongFocus
        Accessible.role: Accessible.Button
        Accessible.name: row.title
        Accessible.description: row.subtitle
        onClicked: row.clicked()

        TapHandler {
            acceptedButtons: Qt.RightButton
            onTapped: row.rightClicked()
        }

        background: Item {
            UI.FocusRing {
                visible: head.visualFocus || (head.activeFocus && Nav.keyboard)
                targetRadius: UI.Style.radiusMd
            }
        }

        contentItem: Item {
            Loader {
                id: iconSlot
                x: 12
                anchors.verticalCenter: parent.verticalCenter
                width: 20
                height: 20
                sourceComponent: row.icon
            }

            ColumnLayout {
                id: texts
                anchors.left: iconSlot.right
                anchors.leftMargin: 12
                anchors.right: parent.right
                anchors.rightMargin: 12
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2

                UI.Label {
                    Layout.fillWidth: true
                    text: row.title
                    font.weight: UI.Style.weightSemiBold
                }

                UI.Label {
                    Layout.fillWidth: true
                    visible: text.length > 0
                    text: row.subtitle
                    size: 12
                    color: UI.Style.inkMuted
                }
            }
        }
    }

    // Clipped so the details come out from under the head.
    Item {
        y: head.height
        width: parent.width
        height: row.detailsHeight
        clip: true
        visible: row.open

        ColumnLayout {
            id: detailsColumn
            x: 44
            width: parent.width - 44 - 12
            spacing: 8
            transform: Translate {
                id: slide
            }
        }
    }
}
