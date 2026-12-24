import QtQuick
import QtQuick.Layouts
import WildOS.UI as UI

UI.Dialog {
    id: dialog

    title: qsTr("About Games")
    size: "large"
    keepInHistory: false
    onOpened: closeButton.forceActiveFocus()

    Column {
        Layout.fillWidth: true
        spacing: 14

        Row {
            spacing: 16

            UI.ThemeIcon {
                width: 64
                height: 64
                name: "wildos-games"
            }

            Column {
                anchors.verticalCenter: parent.verticalCenter
                spacing: 2

                UI.Label {
                    text: qsTr("Games")
                    font.pixelSize: UI.Style.px(20)
                    font.weight: UI.Style.weightMedium
                }
                UI.Label {
                    text: qsTr("Version %1").arg(AppVersion)
                    color: UI.Style.inkMuted
                }
            }
        }

        UI.Label {
            width: parent.width
            wrapMode: Text.Wrap
            text: qsTr("Games is built on Omakade by Tyler South. Finding your games, fetching their artwork, starting them, play time, achievements and controllers are all Omakade's work.")
        }

        UI.Label {
            width: parent.width
            wrapMode: Text.Wrap
            color: UI.Style.inkMuted
            text: qsTr("Omakade is copyright © 2026 Tyler South. Games is free software under the GNU General Public License, version 3 or later, and comes with no warranty.")
        }
    }

    buttons: [
        UI.Button {
            text: qsTr("Omakade on GitHub")
            onClicked: Qt.openUrlExternally("https://github.com/btsouth/omakade")
        },
        UI.Button {
            text: qsTr("Licence")
            onClicked: Qt.openUrlExternally("https://www.gnu.org/licenses/gpl-3.0.html")
        },
        UI.Button {
            id: closeButton
            text: qsTr("Close")
            onClicked: dialog.close()
        }
    ]
}
