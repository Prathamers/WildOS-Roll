import QtQuick
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI

// Under a message's sender: a warning that it may not be from who it says,
// or one quiet line for someone never heard from before.
Item {
    id: notice

    property string warning
    property string note

    implicitHeight: warning.length > 0 ? card.height : quiet.implicitHeight

    Rectangle {
        id: card
        visible: notice.warning.length > 0
        width: parent.width
        height: row.implicitHeight + 16
        radius: UI.Style.radiusXs
        color: UI.Style.warningSoft
        border.width: 1
        border.color: Qt.alpha(UI.Style.warning, 0.3)

        RowLayout {
            id: row
            anchors.fill: parent
            anchors.leftMargin: 12
            anchors.rightMargin: 12
            spacing: 10

            MailIcon {
                name: "shield-alert"
                size: 15
                color: UI.Style.warning
            }
            UI.Label {
                Layout.fillWidth: true
                wrapMode: Text.WordWrap
                size: 12.5
                text: notice.warning
                textFormat: Text.PlainText
                Accessible.role: Accessible.AlertMessage
                Accessible.name: text
            }
        }
    }

    UI.Label {
        id: quiet
        visible: notice.warning.length === 0 && text.length > 0
        x: 12
        width: parent.width - 24
        wrapMode: Text.WordWrap
        size: 12
        color: UI.Style.inkMuted
        text: notice.note
        textFormat: Text.PlainText
    }
}
