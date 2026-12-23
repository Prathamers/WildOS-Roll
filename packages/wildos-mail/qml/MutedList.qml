import QtQuick
import QtQuick.Layouts
import WildOS.Mail
import WildOS.UI as UI
import "Formats.js" as Formats

// Settings, Rules: the conversations muted on this PC, each with a button
// that unmutes it.
UI.Card {
    id: card

    padding: 0

    ColumnLayout {
        width: parent.width
        spacing: 0

        UI.Label {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 14
            text: qsTr("Muted conversations")
            size: 14
            font.weight: UI.Style.weightSemiBold
        }
        UI.Label {
            Layout.fillWidth: true
            Layout.leftMargin: 16
            Layout.rightMargin: 16
            Layout.topMargin: 4
            Layout.bottomMargin: 14
            text: MailEngine.mutedConversations.length > 0
                ? qsTr("New replies in these go to Archive, read and without a notification, until you reply or unmute them.")
                : qsTr("Nothing is muted. Right-click a message and choose Mute conversation to keep its replies out of your Inbox.")
            size: 13
            color: UI.Style.inkMuted
            wrapMode: Text.WordWrap
        }
        Repeater {
            model: MailEngine.mutedConversations
            delegate: Rectangle {
                id: line
                required property var modelData
                Layout.fillWidth: true
                implicitHeight: 52
                color: lineHover.hovered ? MailStyle.paneHover : "transparent"

                HoverHandler {
                    id: lineHover
                }
                Rectangle {
                    width: parent.width
                    height: 1
                    color: UI.Style.borderSubtle
                }
                RowLayout {
                    anchors.fill: parent
                    anchors.leftMargin: 16
                    anchors.rightMargin: 12
                    spacing: 12
                    MailIcon {
                        name: "bell-off"
                        size: 16
                        color: UI.Style.iconMuted
                    }
                    ColumnLayout {
                        Layout.fillWidth: true
                        spacing: 1
                        UI.Label {
                            Layout.fillWidth: true
                            text: line.modelData.subject
                            size: 13
                            elide: Text.ElideRight
                        }
                        UI.Label {
                            Layout.fillWidth: true
                            text: MailEngine.accounts.length > 1 ? line.modelData.account + ", " + Formats.mediumDate(line.modelData.since)
                                : Formats.mediumDate(line.modelData.since)
                            size: 12
                            color: UI.Style.inkMuted
                            elide: Text.ElideRight
                        }
                    }
                    UI.Button {
                        size: "small"
                        text: qsTr("Unmute")
                        Accessible.description: line.modelData.subject
                        onClicked: MailEngine.unmute(line.modelData.id)
                    }
                }
            }
        }
    }
}
