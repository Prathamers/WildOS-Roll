import QtQuick
import QtQuick.Layouts
import WildOS.Settings
import WildOS.UI as UI

// Clipboard, where Windows 11 has it: the history Windows key + V shows, on
// or off, and clearing it. Sharing the clipboard with linked devices and
// wiping copied passwords have their own pages, which this one leads to.
PageScroll {
    id: page

    // Said on the button for a moment, as nothing else here shows it.
    property bool cleared: false

    Timer {
        id: clearedTimer
        interval: 3000
        onTriggered: page.cleared = false
    }

    UI.Card {
        Layout.fillWidth: true

        Column {
            width: parent.width

            UI.SettingRow {
                iconName: "paste"
                title: qsTr("Clipboard history")
                description: qsTr("Keeps the last 25 things you copy until you restart. Turning it off clears them")
                status: ClipboardHistory.on ? qsTr("On") : qsTr("Off")

                UI.Toggle {
                    anchors.verticalCenter: parent.verticalCenter
                    checked: ClipboardHistory.on
                    Accessible.name: qsTr("Clipboard history")
                    onToggled: ClipboardHistory.on = checked
                }
            }

            UI.SettingRow {
                visible: ClipboardHistory.on
                iconName: "keyboard"
                title: qsTr("Open clipboard history")
                description: qsTr("Pick something to paste it again, pin it to keep it, or delete it")

                UI.ShortcutKeys {
                    anchors.verticalCenter: parent.verticalCenter
                    keys: ["Win", "V"]
                }
            }

            UI.SettingRow {
                visible: ClipboardHistory.on
                iconName: "delete"
                title: qsTr("Clear clipboard history")
                description: qsTr("Deletes everything you have copied. Pinned items stay")

                UI.Button {
                    anchors.verticalCenter: parent.verticalCenter
                    text: page.cleared ? qsTr("Cleared") : qsTr("Clear")
                    enabled: !page.cleared
                    Accessible.name: qsTr("Clear clipboard history")
                    onClicked: {
                        ClipboardHistory.clear();
                        page.cleared = true;
                        clearedTimer.restart();
                    }
                }
            }
        }
    }

    ColumnLayout {
        Layout.fillWidth: true
        spacing: 10

        SectionTitle {
            text: qsTr("Related settings")
        }

        UI.Card {
            Layout.fillWidth: true

            Column {
                width: parent.width

                UI.SettingRow {
                    visible: Pages.exists("phone")
                    iconName: "phone"
                    title: qsTr("Shared clipboard")
                    description: qsTr("Copy on one device and paste on another, in Linked devices")
                    chevron: true
                    onClicked: Navigator.open("phone")
                }

                UI.SettingRow {
                    iconName: "shield"
                    title: qsTr("Clipboard forgets passwords")
                    description: qsTr("Copied passwords are wiped after 60 seconds, in Advanced protection")
                    chevron: true
                    onClicked: Navigator.open("advancedprotection")
                }
            }
        }
    }
}
